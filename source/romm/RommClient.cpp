#include "romm/RommClient.hpp"

#include <cctype>

#include "core/ServerUrl.hpp"

namespace {

ApiError errorOf(const Http::Response& res) {
    if (!res.transportOk()) return ApiError::network(res.transportError);
    if (res.code == 401) return ApiError::unauthorized();
    return ApiError::http(res.code, Models::errorDetail(res.body));
}

Json parse(const Http::Response& res) {
    Json j = Json::parse(res.body, nullptr, false);
    if (j.is_discarded()) throw ApiException(ApiError::unexpected("The server sent an answer RommSwitch can't read."));
    return j;
}

}  // namespace

RommClient::RommClient(std::string server, std::string token) : server_(std::move(server)), token_(std::move(token)) {}

const std::vector<std::string>& RommClient::requestedScopes() {
    static const std::vector<std::string> scopes = {
        "me.read", "roms.read", "roms.user.read", "roms.user.write", "platforms.read", "assets.read", "collections.read",
    };
    return scopes;
}

std::string RommClient::url(const std::string& path, const Query& query) const {
    std::string u = server_ + path;
    char sep = '?';
    for (const auto& [k, v] : query) {
        u += sep;
        u += ServerUrl::encodeComponent(k) + "=" + ServerUrl::encodeComponent(v);
        sep = '&';
    }
    return u;
}

std::string RommClient::absolute(const std::string& link) const {
    return ServerUrl::sanitize(ServerUrl::resolve(server_, link));
}

std::vector<std::string> RommClient::headersFor(const std::string& u) const {
    if (token_.empty() || !ServerUrl::sameOrigin(u, server_)) return {};
    return {"Authorization: Bearer " + token_};
}

Http::Response RommClient::call(const std::string& method, const std::string& path, const Query& query,
                                const std::string& body, long timeoutSec) const {
    Http::Request req;
    req.method = method;
    req.url = url(path, query);
    req.headers = headersFor(req.url);
    req.body = body;
    req.timeoutSec = timeoutSec;
    Http::Response res = Http::send(req);
    if (!res.ok()) throw ApiException(errorOf(res));
    return res;
}

Json RommClient::getJson(const std::string& path, const Query& query) const { return parse(call("GET", path, query)); }

std::string RommClient::serverVersion() const {
    Json j = getJson("/api/heartbeat");
    auto sys = j.find("SYSTEM");
    if (sys != j.end() && sys->is_object()) {
        auto v = sys->find("VERSION");
        if (v != sys->end() && v->is_string()) return v->get<std::string>();
    }
    return "";
}

User RommClient::me() const { return Models::user(getJson("/api/users/me")); }

std::vector<Platform> RommClient::platforms() const {
    std::vector<Platform> out;
    Json j = getJson("/api/platforms");
    if (j.is_array()) {
        for (const auto& p : j) {
            if (p.is_object()) out.push_back(Models::platform(p));
        }
    }
    return out;
}

RomPage RommClient::roms(const RomQuery& q) const {
    Query query;
    for (int id : q.platformIds) query.emplace_back("platform_ids", std::to_string(id));
    if (!q.searchTerm.empty()) query.emplace_back("search_term", q.searchTerm);
    if (q.lastPlayed) query.emplace_back("last_played", "true");
    if (q.matched) query.emplace_back("matched", "true");
    for (const auto& d : q.releasedDays) query.emplace_back("released_days", d);
    if (q.releasedBeforeYear > 0) query.emplace_back("released_before_year", std::to_string(q.releasedBeforeYear));
    if (!q.orderBy.empty()) query.emplace_back("order_by", q.orderBy);
    if (!q.orderDir.empty()) query.emplace_back("order_dir", q.orderDir);
    query.emplace_back("limit", std::to_string(q.limit));
    query.emplace_back("offset", std::to_string(q.offset));
    // The gallery indexes are for the web UI's scrollbar; skipping them keeps pages cheap.
    query.emplace_back("with_char_index", "false");
    query.emplace_back("with_filter_values", "false");
    query.emplace_back("with_rom_id_index", "false");
    return Models::romPage(getJson("/api/roms", query));
}

std::vector<Rom> RommClient::recommendations(int limit) const {
    std::vector<Rom> out;
    Json j = getJson("/api/recommendations", {{"limit", std::to_string(limit)}});
    if (j.is_array()) {
        for (const auto& item : j) {
            auto rom = item.find("rom");
            if (rom != item.end() && rom->is_object()) out.push_back(Models::rom(*rom));
        }
    }
    return out;
}

Rom RommClient::rom(int id) const { return Models::rom(getJson("/api/roms/" + std::to_string(id))); }

void RommClient::markPlayed(int romId) const {
    call("PUT", "/api/roms/" + std::to_string(romId) + "/props", {{"update_last_played", "true"}}, "{}");
}

DeviceAuthInit RommClient::deviceAuthInit(const DeviceInfo& device) const {
    Json body = {
        {"client_device_identifier", device.identifier},
        {"name", device.name},
        {"client", CLIENT},
        {"platform", PLATFORM},
        {"client_version", device.appVersion},
        {"requested_scopes", requestedScopes()},
    };
    return Models::deviceAuthInit(parse(call("POST", "/api/auth/device/init", {}, body.dump())));
}

PollResult RommClient::deviceAuthPoll(const std::string& deviceCode) const {
    Http::Request req;
    req.method = "POST";
    req.url = url("/api/auth/device/token", {});
    req.body = Json{{"device_code", deviceCode}}.dump();
    Http::Response res = Http::send(req);

    PollResult result;
    std::string detail = res.transportOk() ? Models::errorDetail(res.body) : "";
    result.outcome = Pairing::classify(res.code, detail, res.transportOk());
    if (result.outcome == Pairing::Outcome::Approved) {
        Json j = Json::parse(res.body, nullptr, false);
        auto token = j.is_object() ? j.find("access_token") : j.end();
        if (j.is_object() && token != j.end() && token->is_string()) {
            result.token = token->get<std::string>();
        } else {
            result.outcome = Pairing::Outcome::Failed;
            result.error = ApiError::unexpected("The server approved the sign-in but sent no token.");
        }
    } else if (result.outcome == Pairing::Outcome::Failed) {
        result.error = errorOf(res);
    }
    return result;
}

std::string RommClient::romFileUrl(const RomFile& file) const {
    return url("/api/roms/" + std::to_string(file.id) + "/files/content/" + ServerUrl::encodeComponent(file.fileName), {});
}

std::string RommClient::romContentUrl(const Rom& rom) const {
    // `purpose=play` records a player load rather than a download in RomM's stats.
    return url("/api/roms/" + std::to_string(rom.id) + "/content/" + ServerUrl::encodeComponent(rom.fsName),
               {{"purpose", "play"}});
}

// Streaming

StreamingConfig RommClient::streamingConfig() const { return Models::streamingConfig(getJson("/api/streaming/config")); }

std::vector<int> RommClient::streamStates(int romId) const {
    return Models::nativeStates(getJson("/api/streaming/states/" + std::to_string(romId)));
}

ClaimResult RommClient::claimSession(int romId, int stateId) const {
    Json body = {{"rom_id", romId}};
    if (stateId > 0) body["state_id"] = stateId;
    Http::Request req;
    req.method = "POST";
    req.url = url("/api/streaming/sessions", {});
    req.headers = headersFor(req.url);
    req.body = body.dump();
    Http::Response res = Http::send(req);
    ClaimResult r;
    if (res.ok()) {
        Json j = Json::parse(res.body, nullptr, false);
        if (j.is_object()) {
            r.kind = ClaimResult::Kind::Started;
            r.session = Models::launchingSession(j);
            return r;
        }
        r.error = ApiError::unexpected("The server sent an answer RommSwitch can't read.");
        return r;
    }
    if (res.transportOk() && res.code == 409) {
        r.kind = ClaimResult::Kind::Busy;
        r.busy = Models::containerBusy(res.body);
        std::string m = r.busy.message;
        for (auto& c : m) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        r.ownSession = m.find("already have") != std::string::npos;
        return r;
    }
    r.kind = ClaimResult::Kind::Failed;
    r.error = errorOf(res);
    return r;
}

SessionStatus RommClient::sessionStatus(const LaunchingSession& s) const {
    return Models::sessionStatus(
        getJson("/api/streaming/sessions/" + ServerUrl::encodeComponent(s.platform) + "/status", {{"claimed_at", s.claimedAt}}));
}

SessionStatus RommClient::sessionHeartbeat(const LaunchingSession& s) const {
    return Models::sessionStatus(parse(call("POST", "/api/streaming/sessions/" + ServerUrl::encodeComponent(s.platform) + "/heartbeat",
                                            {{"container", s.container}, {"claimed_at", s.claimedAt}}, "{}")));
}

SaveAndExitResponse RommClient::saveAndExit(const LaunchingSession& s) const {
    // The server waits for the emulator to write its state, up to ~45 s.
    return Models::saveAndExit(parse(call("POST", "/api/streaming/sessions/" + ServerUrl::encodeComponent(s.platform) + "/save-and-exit",
                                          {{"container", s.container}, {"claimed_at", s.claimedAt}},
                                          R"({"slot":0,"wait":true})", 90)));
}

void RommClient::releaseSession(const std::string& platform, const LaunchingSession* s, bool save) const {
    Query q;
    if (s) {
        q.emplace_back("container", s->container);
        q.emplace_back("claimed_at", s->claimedAt);
    }
    q.emplace_back("save", save ? "true" : "false");
    call("DELETE", "/api/streaming/sessions/" + ServerUrl::encodeComponent(platform), q, "", 60);
}
