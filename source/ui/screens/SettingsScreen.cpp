// Account, storage and about: sign out, change server, free up the SD card.

#include <dirent.h>

#include "app/Storage.hpp"
#include "app/System.hpp"
#include "core/Dates.hpp"
#include "ui/App.hpp"
#include "ui/Widgets.hpp"
#include "ui/screens/Screens.hpp"

namespace {

int countCores(const std::string& dir) {
    int n = 0;
    if (DIR* d = opendir(dir.c_str())) {
        while (dirent* e = readdir(d)) {
            static const std::string suffix = "_libretro_libnx.nro";
            std::string name = e->d_name;
            if (name.size() > suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0) ++n;
        }
        closedir(d);
    }
    return n;
}

class SettingsScreen : public Screen {
public:
    void onStart(App& app) override { refresh(app); }

    void update(App& app, const Input& in) override {
        if (confirm_.update(in)) return;
        if (in.pressed(Button::B) || in.pressed(Button::Minus)) {
            app.pop();
            return;
        }
        const int count = 6;
        if (in.pressed(Button::Up) && focus_ > 0) --focus_;
        if (in.pressed(Button::Down) && focus_ + 1 < count) ++focus_;
        if (!in.pressed(Button::A)) return;
        switch (focus_) {
            case 0: {
                auto lib = app.library();
                bool available = lib && lib->streaming.available();
                if (!app.settings().streamMode && lib && !available) {
                    app.toast("This RomM server has no streaming set up");
                    break;
                }
                app.settings().streamMode = !app.settings().streamMode;
                app.settings().save();
                app.toast(app.settings().streamMode ? "Games now stream from RomM" : "Games now play on this Switch");
                break;
            }
            case 1:
                app.settings().hwDecode = !app.settings().hwDecode;
                app.settings().save();
                break;
            case 2:
                if (downloadCount_ == 0) {
                    app.toast("No downloaded games to delete");
                    break;
                }
                confirm_.open("Delete all downloaded games?",
                              "Frees " + Dates::formatSize(downloadBytes_) +
                                  ". The games stay in your RomM library; RetroArch saves are kept.",
                              "Delete all", [this, &app] {
                                  app.downloads().removeAll(app.settings().server);
                                  refresh(app);
                                  app.toast("Deleted the downloaded games");
                              });
                break;
            case 3:
                app.settings().installToSystem = !app.settings().installToSystem;
                app.settings().save();
                break;
            case 4:
                confirm_.open("Sign out?", "You'll need to scan a code with your phone to sign in again.", "Sign out",
                              [&app] {
                                  app.signOut();
                                  app.reset(Screens::pairing());
                              });
                break;
            case 5:
                confirm_.open("Change server?", "This signs out of " + app.settings().server + ".", "Change server",
                              [&app] {
                                  app.signOut();
                                  app.reset(Screens::setup());
                              });
                break;
        }
    }

    void render(App& app, Gfx& g) override {
        Ui::background(g);
        Ui::header(g, "Settings");
        const auto& s = app.settings();
        int x = Ui::MARGIN + 20, w = Gfx::W - 2 * x;
        int y = 96;

        auto info = [&](const std::string& label, const std::string& value) {
            g.text(label, x, y, 20, Theme::TextSecondary);
            g.text(value, x + w, y, 20, Theme::TextPrimary, Align::Right, w - 300);
            y += 34;
        };
        info("Server", s.server);
        info("Signed in as", s.username.empty() ? "\xE2\x80\x94" : s.username);
        info("Games are saved to", s.romsDir);
        info("RetroArch cores", coreCount_ > 0 ? std::to_string(coreCount_) + " in " + s.coresDir
                                               : "None found in " + s.coresDir);
        y += 18;

        auto lib = app.library();
        bool streamingOff = lib && !lib->streaming.available();
        const std::string labels[] = {
            std::string("Play games: ") +
                (s.streamMode ? (streamingOff ? "Streamed from RomM (not set up on this server)" : "Streamed from RomM")
                              : "On this Switch (RetroArch)"),
            std::string("Stream video decoding: ") + (s.hwDecode ? "Hardware" : "Software (slower, for troubleshooting)"),
            "Delete downloaded games (" + std::to_string(downloadCount_) + ", " + Dates::formatSize(downloadBytes_) + ")",
            std::string("Install Switch games to: ") + (s.installToSystem ? "System memory" : "SD card"),
            "Sign out",
            "Change server",
        };
        for (int i = 0; i < 6; ++i) {
            bool f = i == focus_ && !confirm_.isOpen();
            g.fillRoundRect(x - 12, y, w + 24, 50, 14, f ? Theme::SurfaceHigh : Theme::Surface);
            if (f) g.strokeRoundRect(x - 15, y - 3, w + 30, 56, 16, 3, Theme::BrandSoft);
            g.text(labels[i], x + 8, y + (50 - g.lineHeight(21)) / 2, 21, Theme::TextPrimary);
            y += 58;
        }

        y += 10;
        std::string about = std::string("RommSwitch ") + App::VERSION + "  \xC2\xB7  a RomM client for Nintendo Switch";
        if (System::isAppletMode()) about += "  \xC2\xB7  running in applet mode (less memory)";
        g.text(about, x, y, 17, Theme::TextSecondary, Align::Left, w);

        Ui::hints(g, {{Button::A, "Select"}, {Button::B, "Back"}});
        confirm_.render(g);
    }

private:
    void refresh(App& app) {
        auto games = app.downloads().all(app.settings().server);
        downloadCount_ = static_cast<int>(games.size());
        downloadBytes_ = 0;
        for (const auto& game : games) downloadBytes_ += game.bytes;
        coreCount_ = countCores(app.settings().coresDir);
    }

    int focus_ = 0;
    int downloadCount_ = 0;
    int64_t downloadBytes_ = 0;
    int coreCount_ = 0;
    Ui::Confirm confirm_;
};

}  // namespace

namespace Screens {
std::shared_ptr<Screen> settings() { return std::make_shared<SettingsScreen>(); }
}  // namespace Screens
