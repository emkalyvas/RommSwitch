// streamprobe: checks RommSwitch's stream mode against a real RomM server from a PC.
//
// It runs the same code the Switch app runs (RommClient, StreamSession, WsConnection,
// the WebSocket framing and the Selkies protocol), then decodes what arrives with FFmpeg
// and libopus in software, and reports what it saw. A screenshot of the last decoded frame
// is written as a PPM.
//
// Usage: streamprobe --server https://games.example.net [--rom ID] [--seconds 20] [--save]
//                    [--out DIR] [--token-file PATH]
//
// The first run signs in with RomM's QR/device flow (approve the code on your phone); the
// token is kept in the token file (default ~/.config/rommswitch-probe/token, mode 600).
// By default the session ends WITHOUT saving, so it never touches your save states.

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}
#include <opus/opus.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <thread>

#include "core/Selkies.hpp"
#include "core/ServerUrl.hpp"
#include "core/StreamSession.hpp"
#include "net/Http.hpp"
#include "romm/Library.hpp"
#include "romm/RommClient.hpp"
#include "stream/WsConnection.hpp"

namespace {

using Clock = std::chrono::steady_clock;
double secondsSince(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

void log(const std::string& s) {
    std::printf("[%s] %s\n", "probe", s.c_str());
    std::fflush(stdout);
}

struct Options {
    std::string server;
    int romId = 0;
    int seconds = 20;
    double tapAt = -1;  // seconds into the stream; default: half way
    bool save = false;
    std::string out = ".";
    std::string tokenFile;
};

std::string readFile(const std::string& path) {
    std::ifstream in(path);
    std::stringstream ss;
    ss << in.rdbuf();
    std::string s = ss.str();
    while (!s.empty() && (s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}

void writeSecret(const std::string& path, const std::string& value) {
    std::string dir = path.substr(0, path.find_last_of('/'));
    std::string cmd = "mkdir -p '" + dir + "'";
    if (std::system(cmd.c_str()) != 0) return;
    {
        std::ofstream out(path, std::ios::trunc);
        out << value << "\n";
    }
    chmod(path.c_str(), 0600);
}

// RomM's device flow, as PairingScreen runs it.
std::string pair(const std::string& server) {
    RommClient anon(server, "");
    DeviceInfo device{"rommswitch-streamprobe", "RommSwitch stream probe (PC)", "probe"};
    for (;;) {
        DeviceAuthInit init = anon.deviceAuthInit(device);
        log("SIGN-IN NEEDED: open " + ServerUrl::resolve(server, init.verificationPathComplete));
        log("               (or " + ServerUrl::resolve(server, init.verificationPath) + " and enter code " + init.userCode + ")");
        log("               and approve 'RommSwitch stream probe (PC)'. Waiting...");
        int64_t interval = std::max(1, init.interval) * 1000LL;
        auto start = Clock::now();
        while (secondsSince(start) < init.expiresIn) {
            std::this_thread::sleep_for(std::chrono::milliseconds(interval));
            PollResult r = anon.deviceAuthPoll(init.deviceCode);
            if (r.outcome == Pairing::Outcome::Approved) return r.token;
            if (r.outcome == Pairing::Outcome::Denied) throw std::runtime_error("Sign-in was declined.");
            if (r.outcome == Pairing::Outcome::Expired) break;
            interval = Pairing::nextIntervalMs(r.outcome, interval);
        }
        log("The code expired; getting a new one.");
    }
}

// Picks a game to stream: one on a RetroArch system when there is one (no BIOS needed),
// preferring what was played last.
Rom pickRom(const RommClient& client, const Library& lib) {
    std::vector<int> preferred, others;
    for (const auto& p : lib.platforms) {
        const StreamContainer* c = lib.streaming.containerFor(p.slug);
        if (!c) continue;
        (c->emulator == "retroarch" ? preferred : others).push_back(p.id);
    }
    for (const auto& ids : {preferred, others}) {
        if (ids.empty()) continue;
        RomQuery q;
        q.platformIds = ids;
        q.lastPlayed = true;
        q.orderBy = "last_played";
        q.orderDir = "desc";
        q.limit = 1;
        auto page = client.roms(q);
        if (!page.items.empty()) return page.items.front();
        q.lastPlayed = false;
        q.matched = true;
        q.orderBy = "name";
        q.orderDir = "asc";
        page = client.roms(q);
        if (!page.items.empty()) return page.items.front();
    }
    throw std::runtime_error("No streamable game found.");
}

struct VideoCheck {
    AVCodecContext* ctx = nullptr;
    int codec = 0;
    AVFrame* frame = av_frame_alloc();
    AVPacket* pkt = av_packet_alloc();
    int decoded = 0, errors = 0;
    int lastW = 0, lastH = 0;
    std::string outDir;

    void feed(const Selkies::VideoFrame& f) {
        if (!ctx || f.codec != codec) {
            if (!f.key) return;
            if (ctx) avcodec_free_context(&ctx);
            const AVCodec* c = avcodec_find_decoder(f.codec == 5 ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264);
            ctx = avcodec_alloc_context3(c);
            ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
            if (avcodec_open2(ctx, c, nullptr) < 0) {
                avcodec_free_context(&ctx);
                return;
            }
            codec = f.codec;
        }
        pkt->data = const_cast<uint8_t*>(f.data);
        pkt->size = static_cast<int>(f.len);
        if (avcodec_send_packet(ctx, pkt) < 0) {
            ++errors;
            return;
        }
        while (avcodec_receive_frame(ctx, frame) == 0) {
            ++decoded;
            lastW = frame->width;
            lastH = frame->height;
            keepRgb();
            av_frame_unref(frame);
        }
    }

    std::vector<uint8_t> lastRgb;

    void keepRgb() {
        SwsContext* sws = sws_getContext(frame->width, frame->height, static_cast<AVPixelFormat>(frame->format), frame->width,
                                         frame->height, AV_PIX_FMT_RGB24, SWS_BILINEAR, nullptr, nullptr, nullptr);
        if (!sws) return;
        std::vector<uint8_t> rgb(static_cast<size_t>(frame->width) * frame->height * 3);
        uint8_t* dst[1] = {rgb.data()};
        int dstStride[1] = {frame->width * 3};
        sws_scale(sws, frame->data, frame->linesize, 0, frame->height, dst, dstStride);
        sws_freeContext(sws);
        lastRgb = std::move(rgb);
    }

    void snapshot(const std::string& path) {
        if (lastRgb.empty()) return;
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << "P6\n" << lastW << " " << lastH << "\n255\n";
        out.write(reinterpret_cast<const char*>(lastRgb.data()), static_cast<std::streamsize>(lastRgb.size()));
    }

    // Mean absolute difference per channel against a saved snapshot.
    double differenceFrom(const std::string& path) {
        std::ifstream in(path, std::ios::binary);
        std::string magic;
        int w = 0, h = 0, maxv = 0;
        in >> magic >> w >> h >> maxv;
        in.get();
        std::vector<uint8_t> old(static_cast<size_t>(w) * h * 3);
        in.read(reinterpret_cast<char*>(old.data()), static_cast<std::streamsize>(old.size()));
        if (old.size() != lastRgb.size() || old.empty()) return 0;
        double sum = 0;
        for (size_t i = 0; i < old.size(); ++i) sum += std::abs(int(old[i]) - int(lastRgb[i]));
        return sum / old.size();
    }
};

}  // namespace

int main(int argc, char** argv) {
    Options o;
    const char* home = std::getenv("HOME");
    o.tokenFile = std::string(home ? home : ".") + "/.config/rommswitch-probe/token";
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (a == "--server") o.server = next();
        else if (a == "--rom") o.romId = std::atoi(next().c_str());
        else if (a == "--seconds") o.seconds = std::max(5, std::atoi(next().c_str()));
        else if (a == "--save") o.save = true;
        else if (a == "--tap-at") o.tapAt = std::atof(next().c_str());
        else if (a == "--out") o.out = next();
        else if (a == "--token-file") o.tokenFile = next();
    }
    auto server = ServerUrl::normalize(o.server);
    if (!server) {
        std::fprintf(stderr, "usage: streamprobe --server https://games.example.net [--rom ID] [--seconds N] [--save]\n");
        return 2;
    }
    Http::globalInit("RommSwitch-probe");
    int failures = 0;
    auto check = [&](bool ok, const std::string& what) {
        log(std::string(ok ? "PASS " : "FAIL ") + what);
        if (!ok) ++failures;
    };

    try {
        RommClient anon(*server, "");
        log("RomM " + anon.serverVersion() + " at " + *server);

        std::string token = readFile(o.tokenFile);
        if (token.empty()) {
            token = pair(*server);
            writeSecret(o.tokenFile, token);
            log("Signed in; token saved to " + o.tokenFile);
        }
        auto client = std::make_shared<RommClient>(*server, token);
        User me;
        try {
            me = client->me();
        } catch (const ApiException& e) {
            if (e.error.kind != ApiError::Kind::Unauthorized) throw;
            log("The saved token no longer works; signing in again.");
            token = pair(*server);
            writeSecret(o.tokenFile, token);
            client = std::make_shared<RommClient>(*server, token);
            me = client->me();
        }
        log("Signed in as " + me.username);

        Library lib = LibraryLoader::library(*client, true);
        check(lib.streaming.available(), "streaming is enabled with " + std::to_string(lib.streaming.containers.size()) + " container(s)");
        for (const auto& c : lib.streaming.containers) log("     " + c.platform + " -> " + c.label + " (" + c.emulator + ")");
        if (!lib.streaming.available()) return 1;

        Rom rom = o.romId ? client->rom(o.romId) : pickRom(*client, lib);
        const StreamContainer* container = lib.streaming.containerFor(rom.platformSlug);
        log("Game: " + rom.title() + " (id " + std::to_string(rom.id) + ", " + rom.platformSlug + ", " +
            (container ? container->label : "no container") + ")");
        if (!container) throw std::runtime_error("That game's system has no streaming container.");

        // The session, exactly as StreamScreen runs it.
        RommStreamingBackend backend(client);
        StreamSession session(backend, *server);
        auto claimedAt = Clock::now();
        std::thread sessionThread([&] { session.run(rom.id, 0, false, rom.platformSlug); });
        std::string lastPhase;
        StreamState st;
        for (;;) {
            st = session.state();
            std::string phase = st.phase == StreamState::Phase::Claiming    ? "claiming"
                                : st.phase == StreamState::Phase::Launching ? "launching " + st.launchPhase
                                : st.phase == StreamState::Phase::Playing   ? "playing"
                                                                            : "stopped";
            if (phase != lastPhase) {
                log("Session: " + phase);
                lastPhase = phase;
            }
            if (st.phase != StreamState::Phase::Claiming && st.phase != StreamState::Phase::Launching) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        if (st.phase == StreamState::Phase::Busy && st.ownSession) {
            log("You already have a session on this system" + (st.busyRomName.empty() ? "" : " (" + st.busyRomName + ")") +
                ". End it in RomM (or let RommSwitch end it), then run the probe again.");
        }
        check(st.phase == StreamState::Phase::Playing, "session reached the room" +
                                                          (st.phase == StreamState::Phase::Playing
                                                               ? " in " + std::to_string(static_cast<int>(secondsSince(claimedAt))) + " s"
                                                               : ": " + st.message));
        if (st.phase != StreamState::Phase::Playing) {
            sessionThread.join();
            return 1;
        }
        auto room = Selkies::parseRoom(st.url);
        check(room.has_value(), "room URL has a token (" + (room ? room->basePath : std::string("?")) + ")");

        // The Selkies connection, as StreamClient runs it.
        int videoFrames = 0, keyFrames = 0, audioPackets = 0, audioErrors = 0, quietPackets = 0;
        uint64_t bytes = 0;
        std::set<int> codecs;
        int width = 0, height = 0;
        bool gotMode = false, gotServerSettings = false, killed = false;
        std::string killReason, modeText;
        double firstVideoAt = -1, sumSquares = 0;
        long samples = 0;
        int lastFrameId = -1, lastAcked = -1;
        auto lastAck = Clock::now();
        std::map<std::string, int> textKinds;
        VideoCheck video;
        video.outDir = o.out;
        int err = 0;
        OpusDecoder* opus = opus_decoder_create(48000, 2, &err);
        std::vector<opus_int16> pcm(5760 * 2);

        if (room) try {
            WsConnection ws;
            auto connectAt = Clock::now();
            try {
                ws.connect(room->socketUrl(), room->origin, "RommSwitch-probe");
                check(true, "WebSocket upgrade at " + room->basePath + "stream/api/websockets");
            } catch (const ApiException& e) {
                check(false, "WebSocket upgrade: " + e.error.message());
            }
            ws.sendText(Selkies::settingsMessage(1280, 720, 60));
            bool padSent = false, tapped = false;
            int padIndex = -2;
            bool baselineTaken = false;
            const double tapAt = o.tapAt > 0 ? std::min(o.tapAt, o.seconds - 2.0) : o.seconds / 2.0;
            double baseline = 0;
            auto streamStart = Clock::now();
            while (secondsSince(streamStart) < o.seconds && !killed) {
                if (!ws.pump(5)) {
                    log("The stream connection closed.");
                    break;
                }
                while (auto m = ws.next()) {
                    if (m->opcode == WebSocket::Ping) {
                        ws.sendPong(m->payload);
                    } else if (m->opcode == WebSocket::Close) {
                        killed = true;
                        killReason = "server closed the WebSocket";
                    } else if (m->opcode == WebSocket::Text) {
                        std::string t(m->payload.begin(), m->payload.end());
                        std::string kind = t.substr(0, std::min(t.find_first_of(", "), size_t(24)));
                        if (t.rfind("{", 0) == 0) {
                            Json j = Json::parse(t, nullptr, false);
                            kind = j.is_object() && j.contains("type") && j["type"].is_string() ? "json:" + j["type"].get<std::string>() : "json";
                        }
                        textKinds[kind]++;
                        if (auto auth = Selkies::parseAuthSuccess(t)) {
                            padIndex = auth->padIndex();
                            log("     " + t);
                        } else if (t.rfind("MK_ACCESS", 0) == 0) {
                            log("     " + t);
                        } else if (t.rfind("MODE ", 0) == 0) {
                            gotMode = true;
                            modeText = t;
                        } else if (t.rfind("KILL", 0) == 0) {
                            killed = true;
                            killReason = t;
                        } else if (t == "PAGE_VISIBILITY") {
                            ws.sendText("PAGE_SHOWN");
                        } else if (!gotServerSettings && t.find("\"server_settings\"") != std::string::npos) {
                            gotServerSettings = true;
                            ws.sendText("START_VIDEO");
                            ws.sendText("START_AUDIO");
                        }
                    } else if (m->opcode == WebSocket::Binary) {
                        bytes += m->payload.size();
                        const uint8_t* d = m->payload.data();
                        size_t n = m->payload.size();
                        if (auto f = Selkies::parseVideo(d, n)) {
                            if (firstVideoAt < 0) firstVideoAt = secondsSince(connectAt);
                            ++videoFrames;
                            keyFrames += f->key;
                            codecs.insert(f->codec);
                            width = f->width;
                            height = f->height;
                            lastFrameId = f->frameId;
                            if (f->len) video.feed(*f);
                        } else if (auto a = Selkies::parseAudio(d, n)) {
                            ++audioPackets;
                            if (a->quiet || a->len == 0) {
                                ++quietPackets;
                            } else if (opus) {
                                int got = opus_decode(opus, a->data, static_cast<opus_int32>(a->len), pcm.data(), 5760, 0);
                                if (got < 0) {
                                    ++audioErrors;
                                } else {
                                    for (int i = 0; i < got * 2; ++i) sumSquares += double(pcm[i]) * pcm[i];
                                    samples += got * 2;
                                }
                            }
                        }
                    }
                }
                // Frame acks, as StreamClient sends them.
                auto now = Clock::now();
                if (lastFrameId >= 0 && std::chrono::duration_cast<std::chrono::milliseconds>(now - lastAck).count() >= 50 &&
                    (lastFrameId != lastAcked || secondsSince(lastAck) >= 1.0)) {
                    ws.sendText(Selkies::frameAck(static_cast<uint16_t>(lastFrameId), 0));
                    lastAcked = lastFrameId;
                    lastAck = now;
                }
                // The controller, as StreamScreen announces it, then one tap of Start.
                double t = secondsSince(streamStart);
                if (videoFrames > 0 && !padSent && padIndex >= 0) {
                    ws.sendText(Selkies::padConnect(padIndex, "RommSwitch probe"));
                    padSent = true;
                    log("Announced the gamepad on index " + std::to_string(padIndex) + ".");
                }
                // How much the picture changes by itself (title screens animate).
                if (padSent && !baselineTaken && t > tapAt - 1.5) {
                    video.snapshot(o.out + "/baseline.ppm");
                    baselineTaken = true;
                }
                if (padSent && baselineTaken && !tapped && t > tapAt) {
                    video.snapshot(o.out + "/before-tap.ppm");
                    baseline = video.differenceFrom(o.out + "/baseline.ppm");
                    ws.sendText(Selkies::padButton(padIndex, Selkies::Start, 1.f));
                    std::this_thread::sleep_for(std::chrono::milliseconds(250));
                    ws.sendText(Selkies::padButton(padIndex, Selkies::Start, 0.f));
                    tapped = true;
                    log("Sent a Start button press on pad " + std::to_string(padIndex) + ".");
                }
                if (padSent) {
                    static auto lastBeat = Clock::now();
                    if (secondsSince(lastBeat) >= 0.2) {
                        ws.sendText(Selkies::padHeartbeat(padIndex));
                        lastBeat = Clock::now();
                    }
                }
            }
            ws.close();
            double streamed = std::max(1.0, secondsSince(streamStart));

            check(gotMode && modeText == "MODE websockets", "server mode: " + (gotMode ? modeText : std::string("none")));
            check(gotServerSettings, "server sent its settings");
            check(padIndex >= 0, padIndex >= 0 ? "server granted gamepad index " + std::to_string(padIndex)
                                               : std::string("server granted no gamepad slot"));
            if (tapped) {
                video.snapshot(o.out + "/after-tap.ppm");
                double diff = video.differenceFrom(o.out + "/before-tap.ppm");
                check(diff > std::max(2.0, baseline * 3), "the picture changed after the Start press (difference " +
                                                              std::to_string(diff).substr(0, 5) + " vs " +
                                                              std::to_string(baseline).substr(0, 5) + " without input)");
            }
            check(!killed, killed ? "stream kept open (" + killReason + ")" : "stream kept open");
            check(videoFrames > 0, std::to_string(videoFrames) + " video frames, " + std::to_string(keyFrames) + " key frames, " +
                                       (firstVideoAt >= 0 ? "first after " + std::to_string(firstVideoAt).substr(0, 4) + " s" : "none"));
            std::string codecNames;
            for (int c : codecs) codecNames += (codecNames.empty() ? "" : ",") + std::string(c == 5 ? "H.265" : c == 1 ? "H.264" : "codec " + std::to_string(c));
            check(codecs.size() == 1 && *codecs.begin() == 1, "video codec: " + (codecNames.empty() ? "none" : codecNames) +
                                                                   " at " + std::to_string(width) + "x" + std::to_string(height));
            check(video.decoded > 0, "decoded " + std::to_string(video.decoded) + " pictures in software (" +
                                         std::to_string(video.errors) + " errors), " + std::to_string(video.lastW) + "x" +
                                         std::to_string(video.lastH) + "; " +
                                         std::to_string(static_cast<int>(video.decoded / streamed)) + " fps");
            log("     average bitrate " + std::to_string(static_cast<int>(bytes * 8 / streamed / 1000)) + " kbps");
            double rms = samples ? std::sqrt(sumSquares / samples) : 0;
            check(audioPackets > 0 && audioErrors == 0,
                  std::to_string(audioPackets) + " audio packets (" + std::to_string(quietPackets) + " quiet, " +
                      std::to_string(audioErrors) + " decode errors), level RMS " + std::to_string(static_cast<int>(rms)));
            std::string kinds;
            for (auto& [k, v] : textKinds) kinds += " " + k + "x" + std::to_string(v);
            log("     text messages:" + kinds);
            video.snapshot(o.out + "/last-frame.ppm");
            if (video.decoded > 0) log("     screenshots: " + o.out + "/{before-tap,after-tap,last-frame}.ppm");
        } catch (const std::exception& e) {
            // Still end the session below, so the container is given back.
            check(false, std::string("stream: ") + e.what());
        }
        if (opus) opus_decoder_destroy(opus);

        log(o.save ? "Ending the session with save-and-exit..." : "Ending the session without saving...");
        session.requestStop(o.save);
        sessionThread.join();
        st = session.state();
        check(st.phase == StreamState::Phase::Ended && st.message.empty(),
              "session ended cleanly" + std::string(st.saved == 1 ? " (saved)" : st.saved == 0 ? " (not saved)" : "") +
                  (st.message.empty() ? "" : ": " + st.message));
    } catch (const ApiException& e) {
        log("FAIL " + e.error.message() + (e.error.detail.empty() ? "" : " [" + e.error.detail + "]"));
        return 1;
    } catch (const std::exception& e) {
        log(std::string("FAIL ") + e.what());
        return 1;
    }
    log(failures == 0 ? "ALL CHECKS PASSED" : std::to_string(failures) + " CHECK(S) FAILED");
    Http::globalCleanup();
    return failures == 0 ? 0 : 1;
}
