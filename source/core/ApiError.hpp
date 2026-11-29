#pragma once

#include <stdexcept>
#include <string>

// A failed call, in the terms the screens explain to the player.
struct ApiError {
    enum class Kind { None, Network, Unauthorized, Http, Unexpected };

    Kind kind = Kind::None;
    long code = 0;
    std::string detail;

    static ApiError network(std::string why = "") { return {Kind::Network, 0, std::move(why)}; }
    static ApiError unauthorized() { return {Kind::Unauthorized, 401, ""}; }
    static ApiError http(long code, std::string detail) { return {Kind::Http, code, std::move(detail)}; }
    static ApiError unexpected(std::string detail) { return {Kind::Unexpected, 0, std::move(detail)}; }

    bool ok() const { return kind == Kind::None; }

    std::string message() const {
        switch (kind) {
            case Kind::None:
                return "";
            case Kind::Network:
                return "Can't reach the RomM server. Check the address and that the Switch is online.";
            case Kind::Unauthorized:
                return "This Switch is no longer signed in to RomM.";
            case Kind::Http:
                if (!detail.empty()) return detail;
                if (code == 403) return "Your RomM account isn't allowed to do this.";
                if (code == 404) return "Not found on the server.";
                return "The server answered with an error (" + std::to_string(code) + ").";
            case Kind::Unexpected:
                return detail.empty() ? "Something went wrong." : detail;
        }
        return "Something went wrong.";
    }
};

class ApiException : public std::runtime_error {
public:
    explicit ApiException(ApiError e) : std::runtime_error(e.message()), error(std::move(e)) {}
    ApiError error;
};
