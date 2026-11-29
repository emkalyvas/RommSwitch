// First run: the RomM server's address, checked with GET /api/heartbeat before moving on.

#include "app/System.hpp"
#include "core/ServerUrl.hpp"
#include "ui/App.hpp"
#include "ui/Widgets.hpp"
#include "ui/screens/Screens.hpp"

namespace {

class SetupScreen : public Screen {
public:
    void onStart(App& app) override { address_ = app.settings().server; }

    void update(App& app, const Input& in) override {
        if (checking_) return;
        if (in.pressed(Button::Plus)) app.quit();
        if (in.pressed(Button::Up)) focus_ = 0;
        if (in.pressed(Button::Down)) focus_ = 1;
        if (in.pressed(Button::Y)) edit();
        if (in.pressed(Button::A)) {
            if (focus_ == 0) {
                if (edit()) focus_ = 1;
            } else {
                check(app);
            }
        }
    }

    void render(App&, Gfx& g) override {
        Ui::background(g);
        Ui::header(g, "RommSwitch");
        int x = 200, w = Gfx::W - 400;
        g.text("Connect to your RomM server", x, 130, 32, Theme::TextPrimary);
        auto lines = g.wrapLines(
            "Enter the address you open RomM at in a browser, like games.example.com. RommSwitch downloads "
            "games from it and plays them in RetroArch on this Switch.",
            21, w, 3);
        int ly = 184;
        for (const auto& l : lines) {
            g.text(l, x, ly, 21, Theme::TextSecondary);
            ly += g.lineHeight(21);
        }

        // The address field.
        int fy = 300;
        g.text("Server address", x, fy - 34, 18, Theme::TextSecondary);
        g.fillRoundRect(x, fy, w, 64, 14, Theme::SurfaceHigh);
        if (focus_ == 0) g.strokeRoundRect(x - 4, fy - 4, w + 8, 72, 18, 3, Theme::BrandSoft);
        if (address_.empty()) {
            g.text("games.example.com", x + 24, fy + 18, 24, Theme::TextSecondary.withAlpha(120));
        } else {
            g.text(address_, x + 24, fy + 18, 24, Theme::TextPrimary, Align::Left, w - 48);
        }

        Ui::actionButton(g, checking_ ? "Checking\xE2\x80\xA6" : "Continue", x, 410, 260, 58, focus_ == 1, true,
                         !address_.empty());
        if (checking_) Ui::spinner(g, x + 310, 439, 16);
        if (!error_.empty()) {
            int ey = 500;
            for (const auto& l : g.wrapLines(error_, 20, w, 3)) {
                g.text(l, x, ey, 20, Theme::Error);
                ey += g.lineHeight(20);
            }
        }
        Ui::hints(g, {{Button::A, focus_ == 0 ? "Edit" : "Continue"}, {Button::Plus, "Exit"}});
    }

private:
    bool edit() {
        auto typed = System::keyboard("RomM server address", "games.example.com", address_, System::KeyboardKind::Url);
        if (!typed) return false;
        address_ = *typed;
        error_.clear();
        return true;
    }

    void check(App& app) {
        auto server = ServerUrl::normalize(address_);
        if (!server) {
            error_ = "That doesn't look like a web address. Try something like games.example.com.";
            return;
        }
        address_ = *server;
        checking_ = true;
        error_.clear();
        std::string s = *server;
        app.async<std::string>(
            shared_from_this(), [s] { return RommClient(s, "").serverVersion(); },
            [this, &app, s](std::string) {
                checking_ = false;
                app.setServer(s);
                app.reset(Screens::pairing());
            },
            [this, s](const ApiError& e) {
                checking_ = false;
                if (e.kind == ApiError::Kind::Http && e.code == 404) {
                    error_ = "Something answered at " + s + ", but it isn't RomM.";
                } else if (e.kind == ApiError::Kind::Network) {
                    error_ = "Can't reach " + s + ". Check the address and that the Switch is online." +
                             (e.detail.empty() ? "" : " (" + e.detail + ")");
                } else {
                    error_ = e.message();
                }
            });
    }

    std::string address_;
    std::string error_;
    int focus_ = 0;
    bool checking_ = false;
};

}  // namespace

namespace Screens {
std::shared_ptr<Screen> setup() { return std::make_shared<SetupScreen>(); }
}  // namespace Screens
