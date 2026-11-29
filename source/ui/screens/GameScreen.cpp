// A game's page: cover, details, and Play. Play downloads the game to the SD card when it
// isn't there yet, marks it as played in RomM, then hands it to RetroArch.
// Switch games get Install / Uninstall instead: they are installed like a cartridge or
// eShop title and show up on the HOME Menu.
// In stream mode, Play (and Resume, from the newest save state) streams the game from
// RomM's emulator container instead; Switch games keep Install / Uninstall beside it.

#include <SDL2/SDL.h>

#include <algorithm>
#include <cmath>

#include "app/Storage.hpp"
#include "app/System.hpp"
#include "core/Cores.hpp"
#include "core/Dates.hpp"
#include "core/InstallPlan.hpp"
#include "install/Installer.hpp"
#include "install/SwitchInstall.hpp"
#include "ui/App.hpp"
#include "ui/Widgets.hpp"
#include "ui/screens/Screens.hpp"

namespace {

enum class Action { Play, Download, Delete, Install, Uninstall, Stream, StreamResume };

std::string join(const std::vector<std::string>& items, size_t max, const char* sep = ", ") {
    std::string out;
    for (size_t i = 0; i < items.size() && i < max; ++i) {
        if (i) out += sep;
        out += items[i];
    }
    return out;
}

class GameScreen : public Screen {
public:
    explicit GameScreen(Rom preview) : rom_(std::move(preview)) {}

    ~GameScreen() override {
        if (progress_) progress_->cancel = true;
        if (installProgress_) installProgress_->cancel = true;
    }

    void onStart(App& app) override {
        refreshLocal(app);
        findCore(app);
        refreshInstall(app);
        refreshStream(app);
        load(app);
    }

    void onResume(App& app) override {
        refreshLocal(app);
        refreshInstall(app);
        // Back from a stream: a save state made there shows up as Resume.
        if (stream_) load(app);
    }

    void update(App& app, const Input& in) override {
        if (confirm_.update(in)) return;
        if (downloading_) {
            if (in.pressed(Button::B)) progress_->cancel = true;
            return;
        }
        if (installing_) {
            if (in.pressed(Button::B)) installProgress_->cancel = true;
            return;
        }
        if (launching_) return;
        if (in.pressed(Button::B)) {
            app.pop();
            return;
        }
        // Summary scrolling with the right stick.
        summaryScroll_ = std::max(0.f, summaryScroll_ + in.rightY() * 9.f);

        auto actions = currentActions();
        focus_ = std::min(focus_, static_cast<int>(actions.size()) - 1);
        if (in.pressed(Button::Left) && focus_ > 0) --focus_;
        if (in.pressed(Button::Right) && focus_ + 1 < static_cast<int>(actions.size())) ++focus_;
        if (in.pressed(Button::A) && !loading_) run(app, actions[focus_]);
    }

    void render(App& app, Gfx& g) override {
        Ui::background(g);

        // Cover.
        const int cx = Ui::MARGIN, cy = 60, cw = 330, ch = 440;
        g.fillRoundRect(cx, cy, cw, ch, 14, Theme::SurfaceHigh);
        SDL_Texture* cover = app.images().get(app.coverUrl(rom_, true));
        if (!cover) cover = app.images().get(app.coverUrl(rom_, false));
        if (cover) g.image(cover, cx, cy, cw, ch, Fit::Contain);

        // Title and details.
        const int x = cx + cw + 48, w = Gfx::W - Ui::MARGIN - x;
        int y = 56;
        for (const auto& line : g.wrapLines(rom_.title(), 34, w, 2)) {
            g.text(line, x, y, 34, Theme::TextPrimary);
            y += g.lineHeight(34);
        }
        y += 6;
        std::vector<std::string> facts;
        std::string system = rom_.platformDisplayName;
        if (system.empty()) {
            if (auto lib = app.library())
                if (const Platform* p = lib->find(rom_.platformId)) system = p->title();
        }
        if (!system.empty()) facts.push_back(system);
        if (rom_.firstReleaseDateMs) facts.push_back(Dates::formatDate(*rom_.firstReleaseDateMs));
        if (rom_.fsSizeBytes > 0) facts.push_back(Dates::formatSize(rom_.fsSizeBytes));
        if (!rom_.regions.empty()) facts.push_back(join(rom_.regions, 3, "/"));
        g.text(join(facts, 4, "  \xC2\xB7  "), x, y, 20, Theme::BrandSoft, Align::Left, w);
        y += 32;
        if (!rom_.genres.empty()) {
            g.text(join(rom_.genres, 3), x, y, 19, Theme::TextSecondary, Align::Left, w);
            y += 28;
        }
        if (!rom_.companies.empty()) {
            g.text(join(rom_.companies, 2), x, y, 19, Theme::TextSecondary, Align::Left, w);
            y += 28;
        }

        // Actions.
        y = std::max(y + 16, 232);
        auto actions = currentActions();
        int bx = x;
        for (int i = 0; i < static_cast<int>(actions.size()); ++i) {
            std::string label;
            bool primary = false;
            switch (actions[i]) {
                case Action::Play:
                    label = local_ ? "Play" : "Download and play";
                    primary = true;
                    break;
                case Action::Download: label = "Download only"; break;
                case Action::Delete: label = "Delete from Switch"; break;
                case Action::Install:
                    label = installed_ ? "Reinstall" : "Install";
                    primary = true;
                    break;
                case Action::Uninstall: label = "Uninstall"; break;
                case Action::Stream:
                    label = "Play";
                    primary = true;
                    break;
                case Action::StreamResume: label = "Resume"; break;
            }
            int bw = std::max(200, g.textWidth(label, 22) + 64);
            bool enabled = !loading_ && (actions[i] != Action::Play || core_.has_value()) &&
                           (actions[i] != Action::Install || !installFiles_.empty());
            Ui::actionButton(g, label, bx, y, bw, 58, !confirm_.isOpen() && i == focus_, primary, enabled);
            bx += bw + 22;
        }
        y += 58 + 22;

        // Where it plays, or what is missing.
        if (stream_) {
            std::string line = "Streams from RomM with " + stream_->label;
            if (resumeStateId_ > 0) line += "  \xC2\xB7  Resume continues from your newest save state";
            g.text(line, x, y, 19, Theme::TextSecondary, Align::Left, w);
            if (switchGame_) {
                y += 28;
                y = renderInstallInfo(app, g, x, y, w);
            }
        } else if (switchGame_) {
            y = renderInstallInfo(app, g, x, y, w);
        } else if (core_) {
            g.text("Plays in RetroArch with " + core_->label, x, y, 19, Theme::TextSecondary, Align::Left, w);
        } else if (candidates_.empty()) {
            g.text("RetroArch can't play this system on the Switch.", x, y, 19, Theme::Warning, Align::Left, w);
        } else {
            for (const auto& l : g.wrapLines("RetroArch's " + candidates_.front().label + " core isn't installed. Get it in "
                                             "RetroArch: Main Menu > Online Updater > Core Downloader.",
                                             19, w, 2)) {
                g.text(l, x, y, 19, Theme::Warning);
                y += g.lineHeight(19);
            }
            y -= g.lineHeight(19);
        }
        y += 28;
        if (local_ && !switchGame_) {
            g.text("On this Switch: " + local_->launch, x, y, 17, Theme::TextSecondary, Align::Left, w);
            y += 26;
        }

        // Summary, scrollable.
        int sy = std::max(y + 14, 400);
        int sh = Gfx::H - 84 - sy;
        if (!rom_.summary.empty() && sh > 40) {
            int full = g.textBox(rom_.summary, x, sy, w, sh, 19, Theme::TextSecondary, static_cast<int>(summaryScroll_));
            summaryScroll_ = std::min(summaryScroll_, static_cast<float>(std::max(0, full - sh)));
            if (full > sh) {
                // A thin scroll indicator.
                int barH = std::max(24, sh * sh / full);
                int barY = sy + static_cast<int>((sh - barH) * (summaryScroll_ / std::max(1, full - sh)));
                g.fillRoundRect(Gfx::W - Ui::MARGIN + 14, barY, 4, barH, 2, Theme::SurfaceHigh);
            }
        } else if (loading_) {
            Ui::spinner(g, x + 30, sy + 30, 14);
        }
        if (!error_.empty()) g.text(error_, x, Gfx::H - 110, 19, Theme::Error, Align::Left, w);

        Ui::hints(g, {{Button::A, "Select"}, {Button::B, "Back"}});

        if (downloading_) renderDownload(g);
        if (installing_) renderInstall(g);
        if (launching_) {
            Ui::dim(g);
            Ui::spinner(g, Gfx::W / 2, Gfx::H / 2 - 20);
            g.text("Starting RetroArch\xE2\x80\xA6", Gfx::W / 2, Gfx::H / 2 + 30, 24, Theme::TextPrimary, Align::Center);
        }
        confirm_.render(g);
    }

    // Called on the UI thread when the download job ends.
    void downloadFinished(App& app, std::optional<LocalGame> game, const ApiError& error) {
        bool cancelled = progress_ && progress_->cancel;
        downloading_ = false;
        System::keepAwake(false);
        progress_.reset();
        if (game) {
            local_ = game;
            if (launchAfter_) {
                launch(app);
            } else {
                app.toast("Downloaded " + rom_.title());
            }
            return;
        }
        if (cancelled) return;
        if (error.kind == ApiError::Kind::Unauthorized) {
            app.signOut();
            app.reset(Screens::pairing());
            return;
        }
        error_ = error.message();
    }

private:
    std::vector<Action> currentActions() const {
        if (stream_) {
            std::vector<Action> a = {Action::Stream};
            if (resumeStateId_ > 0) a.push_back(Action::StreamResume);
            if (switchGame_) {
                a.push_back(Action::Install);
                if (installed_) a.push_back(Action::Uninstall);
            }
            return a;
        }
        if (switchGame_) {
            std::vector<Action> a = {Action::Install};
            if (installed_) a.push_back(Action::Uninstall);
            return a;
        }
        std::vector<Action> a = {Action::Play};
        a.push_back(local_ ? Action::Delete : Action::Download);
        return a;
    }

    void refreshLocal(App& app) { local_ = app.downloads().find(app.settings().server, rom_.id); }

    // Switch games: what to install, and whether it already is.
    void refreshInstall(App& app) {
        switchGame_ = Cores::isSwitchSystem(rom_.platformSlug, rom_.platformFsSlug);
        if (!switchGame_) return;
        installFiles_ = InstallPlan::filesToInstall(rom_);
        appId_ = app.installs().applicationFor(app.settings().server, rom_.id);
        if (appId_ == 0) appId_ = Installer::parseTitleId(rom_.titleId);
        installed_ = appId_ != 0 && Installer::isInstalled(appId_);
        freeSpace_ = Installer::freeSpace(target(app));
    }

    InstallTarget target(App& app) const {
        return app.settings().installToSystem ? InstallTarget::System : InstallTarget::SdCard;
    }

    int renderInstallInfo(App& app, Gfx& g, int x, int y, int w) {
        std::string where = app.settings().installToSystem ? "system memory" : "the SD card";
        std::string line = installed_ ? "Installed on this Switch" : "Installs to " + where;
        if (freeSpace_ >= 0) line += "  \xC2\xB7  " + Dates::formatSize(freeSpace_) + " free";
        if (!installFiles_.empty()) line += "  \xC2\xB7  " + InstallPlan::summary(installFiles_);
        g.text(line, x, y, 19, Theme::TextSecondary, Align::Left, w);
        y += 28;
        if (!loading_ && installFiles_.empty()) {
            g.text("RomM has no NSP, NSZ, XCI or XCZ file for this game.", x, y, 19, Theme::Warning, Align::Left, w);
        } else {
            g.text("Installed games need Atmosph\xC3\xA8re with sigpatches to start.", x, y, 17,
                   Theme::TextSecondary.withAlpha(180), Align::Left, w);
        }
        return y;
    }

    void findCore(App& app) {
        candidates_ = Cores::candidates(rom_.platformSlug, rom_.platformFsSlug);
        core_ = Cores::pickInstalled(rom_.platformSlug, rom_.platformFsSlug, app.settings().coresDir,
                                     [](const std::string& p) { return Storage::exists(p); });
    }

    // Stream mode: the container for this game's system, if the server has one.
    void refreshStream(App& app) {
        stream_.reset();
        auto lib = app.library();
        if (!lib || !lib->streamMode) return;
        if (const StreamContainer* c = lib->streaming.containerFor(rom_.platformSlug)) stream_ = *c;
    }

    // Resume = the newest of the user's states the stream can load as it is.
    void loadResume(App& app) {
        if (!stream_) return;
        int id = rom_.id;
        auto states = rom_.userStates;
        app.async<int>(
            shared_from_this(),
            [client = app.client(), id, states] {
                std::vector<int> native = client->streamStates(id);
                const RomState* best = nullptr;
                for (const auto& s : states) {
                    if (std::find(native.begin(), native.end(), s.id) == native.end()) continue;
                    if (!best || s.updatedAt > best->updatedAt) best = &s;
                }
                return best ? best->id : 0;
            },
            [this](int stateId) { resumeStateId_ = stateId; }, [this](const ApiError&) { resumeStateId_ = 0; });
    }

    void load(App& app) {
        loading_ = true;
        int id = rom_.id;
        app.async<Rom>(
            shared_from_this(), [client = app.client(), id] { return client->rom(id); },
            [this, &app](Rom full) {
                loading_ = false;
                rom_ = std::move(full);
                findCore(app);
                refreshInstall(app);
                refreshStream(app);
                loadResume(app);
            },
            [this](const ApiError& e) {
                loading_ = false;
                error_ = e.message();
            });
    }

    void run(App& app, Action action) {
        error_.clear();
        switch (action) {
            case Action::Stream:
                app.push(Screens::stream(rom_, 0, *stream_));
                break;
            case Action::StreamResume:
                app.push(Screens::stream(rom_, resumeStateId_, *stream_));
                break;
            case Action::Play:
                if (!core_) {
                    app.toast(candidates_.empty() ? "RetroArch can't play this system on the Switch."
                                                  : "Install RetroArch's " + candidates_.front().label + " core first.");
                    return;
                }
                if (!System::canChainLoad()) {
                    error_ = "Open RommSwitch from the Homebrew Menu to start games in RetroArch.";
                    return;
                }
                if (local_) {
                    launch(app);
                } else {
                    startDownload(app, true);
                }
                break;
            case Action::Download:
                startDownload(app, false);
                break;
            case Action::Install:
                startInstall(app);
                break;
            case Action::Uninstall:
                confirm_.open("Uninstall " + rom_.title() + "?",
                              "Removes the game, its updates and DLC from this Switch. It stays in your RomM library.",
                              "Uninstall", [this, &app] {
                                  std::string err = Installer::uninstall(appId_);
                                  if (!err.empty()) {
                                      error_ = err;
                                      return;
                                  }
                                  app.installs().remove(app.settings().server, rom_.id);
                                  focus_ = 0;
                                  refreshInstall(app);
                                  app.toast("Uninstalled " + rom_.title());
                              });
                break;
            case Action::Delete:
                confirm_.open("Delete from this Switch?",
                              rom_.title() + " stays in your RomM library. Saves in RetroArch's folders are kept.",
                              "Delete", [this, &app] {
                                  app.downloads().remove(app.settings().server, rom_.id);
                                  local_.reset();
                                  focus_ = 0;
                                  app.toast("Deleted " + rom_.title() + " from the SD card");
                              });
                break;
        }
    }

    void startDownload(App& app, bool thenLaunch) {
        launchAfter_ = thenLaunch;
        downloading_ = true;
        System::keepAwake(true);
        progress_ = std::make_shared<DownloadProgress>();
        speedSampleAt_ = SDL_GetTicks();
        speedSampleBytes_ = 0;
        speed_ = 0;
        auto progress = progress_;
        auto client = app.client();
        Rom rom = rom_;
        std::weak_ptr<Screen> weak = shared_from_this();
        App* a = &app;
        app.background([a, weak, progress, client, rom] {
            std::optional<LocalGame> game;
            ApiError error;
            try {
                game = a->downloads().download(*client, rom, *progress);
            } catch (const ApiException& e) {
                error = e.error;
            } catch (const std::exception& e) {
                error = ApiError::unexpected(e.what());
            }
            a->post([a, weak, game, error] {
                if (auto s = weak.lock()) static_cast<GameScreen*>(s.get())->downloadFinished(*a, game, error);
            });
        });
    }

    void startInstall(App& app) {
        if (installFiles_.empty()) return;
        installing_ = true;
        System::keepAwake(true);
        installProgress_ = std::make_shared<InstallProgress>();
        speedSampleAt_ = SDL_GetTicks();
        speedSampleBytes_ = 0;
        speed_ = 0;
        auto progress = installProgress_;
        auto client = app.client();
        Rom rom = rom_;
        InstallTarget where = target(app);
        std::weak_ptr<Screen> weak = shared_from_this();
        App* a = &app;
        app.background([a, weak, progress, client, rom, where] {
            std::vector<InstalledTitle> titles;
            ApiError error;
            try {
                titles = SwitchInstall::installRom(*client, rom, where, *progress);
            } catch (const ApiException& e) {
                error = e.error;
            } catch (const std::exception& e) {
                error = ApiError::unexpected(e.what());
            }
            a->post([a, weak, titles, error] {
                if (auto s = weak.lock()) static_cast<GameScreen*>(s.get())->installFinished(*a, titles, error);
            });
        });
    }

public:
    void installFinished(App& app, const std::vector<InstalledTitle>& titles, const ApiError& error) {
        bool cancelled = installProgress_ && installProgress_->cancel;
        installing_ = false;
        System::keepAwake(false);
        installProgress_.reset();
        if (!titles.empty()) {
            // The application the base game (or the first title) belongs to.
            uint64_t appId = titles.front().applicationId;
            for (const auto& t : titles) {
                if (t.type == 0x80) appId = t.applicationId;
            }
            app.installs().add(app.settings().server, rom_.id, appId);
        }
        refreshInstall(app);
        if (error.ok()) {
            app.toast("Installed " + rom_.title() + ". Find it on the HOME Menu.");
            return;
        }
        if (cancelled) {
            app.toast("Install cancelled");
            return;
        }
        if (error.kind == ApiError::Kind::Unauthorized) {
            app.signOut();
            app.reset(Screens::pairing());
            return;
        }
        error_ = error.message();
    }

private:
    void renderInstall(Gfx& g) {
        Ui::dim(g);
        int x, y;
        Ui::panel(g, 760, 290, x, y);
        int count = installProgress_->fileCount, index = installProgress_->fileIndex;
        std::string head = "Installing";
        if (count > 1) head += "  \xC2\xB7  file " + std::to_string(index) + " of " + std::to_string(count);
        g.text(head, x + 40, y + 30, 20, Theme::TextSecondary);
        g.text(rom_.title(), x + 40, y + 60, 28, Theme::TextPrimary, Align::Left, 680);
        g.text(installProgress_->step(), x + 40, y + 106, 20, Theme::BrandSoft, Align::Left, 680);
        int64_t done = installProgress_->done, total = installProgress_->total;
        float fraction = total > 0 ? static_cast<float>(done) / total : 0.f;
        Ui::progressBar(g, x + 40, y + 150, 680, 14, fraction);
        uint32_t now = SDL_GetTicks();
        if (now - speedSampleAt_ >= 1000) {
            speed_ = std::max(0.0, (done - speedSampleBytes_) * 1000.0 / (now - speedSampleAt_));
            speedSampleAt_ = now;
            speedSampleBytes_ = done;
        }
        std::string status = Dates::formatSize(done) + (total > 0 ? " of " + Dates::formatSize(total) : "");
        if (speed_ > 0) status += "  \xC2\xB7  " + Dates::formatSize(static_cast<int64_t>(speed_)) + "/s";
        g.text(status, x + 40, y + 180, 20, Theme::TextSecondary);
        if (total > 0)
            g.text(std::to_string(static_cast<int>(fraction * 100)) + "%", x + 720, y + 180, 20, Theme::TextPrimary,
                   Align::Right);
        int hy = y + 250;
        Ui::buttonGlyph(g, x + 54, hy, Button::B);
        g.text("Cancel", x + 76, hy - g.lineHeight(20) / 2, 20, Theme::TextPrimary);
        g.text("The Switch stays awake until it finishes.", x + 720, hy - g.lineHeight(17) / 2, 17,
               Theme::TextSecondary, Align::Right);
    }

    void launch(App& app) {
        launching_ = true;
        int id = rom_.id;
        // Mark it played first (best effort), so it leads Continue playing next time.
        app.async<bool>(
            shared_from_this(),
            [client = app.client(), id] {
                try {
                    client->markPlayed(id);
                } catch (...) {
                }
                return true;
            },
            [this, &app](bool) {
                std::string err = System::queueRetroArch(Cores::corePath(app.settings().coresDir, core_->id), local_->launch);
                if (!err.empty()) {
                    launching_ = false;
                    error_ = err;
                    return;
                }
                app.quit();
            },
            [this](const ApiError&) { launching_ = false; });
    }

    void renderDownload(Gfx& g) {
        Ui::dim(g);
        int x, y;
        Ui::panel(g, 720, 260, x, y);
        bool unpacking = progress_->phase == DownloadProgress::Unpacking;
        g.text(unpacking ? "Unpacking" : "Downloading", x + 40, y + 32, 20, Theme::TextSecondary);
        g.text(rom_.title(), x + 40, y + 62, 28, Theme::TextPrimary, Align::Left, 640);
        int64_t done = progress_->done, total = progress_->total;
        float fraction = total > 0 ? static_cast<float>(done) / total : 0.f;
        Ui::progressBar(g, x + 40, y + 130, 640, 14, fraction);

        // Speed, averaged over ~1 s windows.
        uint32_t now = SDL_GetTicks();
        if (now - speedSampleAt_ >= 1000) {
            speed_ = (done - speedSampleBytes_) * 1000.0 / (now - speedSampleAt_);
            speedSampleAt_ = now;
            speedSampleBytes_ = done;
        }
        std::string status = Dates::formatSize(done) + (total > 0 ? " of " + Dates::formatSize(total) : "");
        if (!unpacking && speed_ > 0) status += "  \xC2\xB7  " + Dates::formatSize(static_cast<int64_t>(speed_)) + "/s";
        g.text(status, x + 40, y + 160, 20, Theme::TextSecondary);
        if (total > 0) g.text(std::to_string(static_cast<int>(fraction * 100)) + "%", x + 680, y + 160, 20,
                              Theme::TextPrimary, Align::Right);
        int hy = y + 222;
        Ui::buttonGlyph(g, x + 54, hy, Button::B);
        g.text("Cancel", x + 76, hy - g.lineHeight(20) / 2, 20, Theme::TextPrimary);
    }

    Rom rom_;
    std::optional<LocalGame> local_;
    std::optional<Cores::Core> core_;
    std::vector<Cores::Core> candidates_;
    bool loading_ = false;
    std::string error_;
    int focus_ = 0;
    float summaryScroll_ = 0;
    Ui::Confirm confirm_;

    std::optional<StreamContainer> stream_;
    int resumeStateId_ = 0;

    bool switchGame_ = false;
    std::vector<RomFile> installFiles_;
    uint64_t appId_ = 0;
    bool installed_ = false;
    int64_t freeSpace_ = -1;
    bool installing_ = false;
    std::shared_ptr<InstallProgress> installProgress_;

    bool downloading_ = false;
    bool launchAfter_ = false;
    bool launching_ = false;
    std::shared_ptr<DownloadProgress> progress_;
    uint32_t speedSampleAt_ = 0;
    int64_t speedSampleBytes_ = 0;
    double speed_ = 0;
};

}  // namespace

namespace Screens {
std::shared_ptr<Screen> game(const Rom& preview) { return std::make_shared<GameScreen>(preview); }
}  // namespace Screens
