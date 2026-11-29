// QR sign-in: RomM's device authorization flow. The player scans the code with a phone
// that is signed in to RomM and approves this Switch; the Switch gets its own token.

#include <SDL2/SDL.h>
#include <unistd.h>

#include <atomic>
#include <mutex>

#include "core/Pairing.hpp"
#include "core/ServerUrl.hpp"
#include "qrcodegen/qrcodegen.hpp"
#include "ui/App.hpp"
#include "ui/Widgets.hpp"
#include "ui/screens/Screens.hpp"

namespace {

// State shared with the polling thread. The thread owns a reference, so it outlives the
// screen safely; `stop` ends it.
struct Shared {
    enum class Phase { Starting, Waiting, Approved, Denied, Failed };

    std::mutex mutex;
    Phase phase = Phase::Starting;
    std::string userCode, qrUrl, verifyUrl, warning, error, token;
    uint64_t expiresAt = 0;  // SDL ticks
    int generation = 0;      // bumped on each new code, so the QR is redrawn
    std::atomic<bool> stop{false};
};

void sleepMs(int64_t ms, const std::atomic<bool>& stop) {
    for (int64_t slept = 0; slept < ms && !stop; slept += 100) usleep(100 * 1000);
}

// Runs on a worker until approved, denied, failed or stopped. An expired code is replaced
// with a fresh one, so the screen can stay up indefinitely.
void pairLoop(std::shared_ptr<Shared> st, std::shared_ptr<const RommClient> client, DeviceInfo device) {
    while (!st->stop) {
        {
            std::lock_guard<std::mutex> lock(st->mutex);
            st->phase = Shared::Phase::Starting;
        }
        DeviceAuthInit init;
        try {
            init = client->deviceAuthInit(device);
        } catch (const ApiException& e) {
            std::lock_guard<std::mutex> lock(st->mutex);
            st->phase = Shared::Phase::Failed;
            st->error = Pairing::startFailureMessage(e.error);
            return;
        }
        uint64_t expiresAt = SDL_GetTicks() + static_cast<uint64_t>(init.expiresIn) * 1000;
        {
            std::lock_guard<std::mutex> lock(st->mutex);
            st->phase = Shared::Phase::Waiting;
            st->userCode = init.userCode;
            st->qrUrl = ServerUrl::resolve(client->server(), init.verificationPathComplete);
            st->verifyUrl = ServerUrl::resolve(client->server(), init.verificationPath);
            st->expiresAt = expiresAt;
            st->warning.clear();
            ++st->generation;
        }
        int64_t interval = std::max(1, init.interval) * 1000LL;
        while (!st->stop) {
            sleepMs(interval, st->stop);
            if (st->stop || SDL_GetTicks() >= expiresAt) break;
            PollResult r = client->deviceAuthPoll(init.deviceCode);
            std::lock_guard<std::mutex> lock(st->mutex);
            if (r.outcome == Pairing::Outcome::Approved) {
                st->phase = Shared::Phase::Approved;
                st->token = r.token;
                return;
            }
            if (r.outcome == Pairing::Outcome::Denied) {
                st->phase = Shared::Phase::Denied;
                return;
            }
            if (r.outcome == Pairing::Outcome::Expired) break;
            st->warning = r.outcome == Pairing::Outcome::Failed ? r.error.message() : "";
            interval = Pairing::nextIntervalMs(r.outcome, interval);
        }
    }
}

class PairingScreen : public Screen {
public:
    ~PairingScreen() override {
        shared_->stop = true;
        if (qr_) SDL_DestroyTexture(qr_);
    }

    void onStart(App& app) override { start(app); }

    void update(App& app, const Input& in) override {
        if (in.pressed(Button::Plus)) app.quit();
        if (in.pressed(Button::B) || in.pressed(Button::Minus)) {
            app.reset(Screens::setup());
            return;
        }
        Shared::Phase phase;
        std::string token;
        {
            std::lock_guard<std::mutex> lock(shared_->mutex);
            phase = shared_->phase;
            token = shared_->token;
        }
        if ((phase == Shared::Phase::Denied || phase == Shared::Phase::Failed) && in.pressed(Button::A)) start(app);
        if (phase == Shared::Phase::Approved && !finishing_) finish(app, token);
    }

    void render(App& app, Gfx& g) override {
        Ui::background(g);
        Ui::header(g, "RommSwitch", app.settings().server);
        std::unique_lock<std::mutex> lock(shared_->mutex);
        auto phase = shared_->phase;

        if (phase == Shared::Phase::Failed) {
            std::string error = shared_->error;
            lock.unlock();
            Ui::message(g, "Can't start sign-in", error, Theme::Error);
            Ui::hints(g, {{Button::A, "Try again"}, {Button::B, "Change server"}, {Button::Plus, "Exit"}});
            return;
        }
        if (phase == Shared::Phase::Denied) {
            lock.unlock();
            Ui::message(g, "Sign-in was declined", "Someone declined this Switch in RomM. Try again to get a new code.",
                        Theme::Error);
            Ui::hints(g, {{Button::A, "Try again"}, {Button::B, "Change server"}, {Button::Plus, "Exit"}});
            return;
        }
        if (phase == Shared::Phase::Starting || phase == Shared::Phase::Approved || finishing_) {
            lock.unlock();
            Ui::spinner(g, Gfx::W / 2, Gfx::H / 2);
            g.text(phase == Shared::Phase::Approved || finishing_ ? "Signing in\xE2\x80\xA6" : "Getting a sign-in code\xE2\x80\xA6",
                   Gfx::W / 2, Gfx::H / 2 + 44, 22, Theme::TextSecondary, Align::Center);
            Ui::hints(g, {{Button::B, "Change server"}, {Button::Plus, "Exit"}});
            return;
        }

        std::string code = shared_->userCode, qrUrl = shared_->qrUrl, verifyUrl = shared_->verifyUrl,
                    warning = shared_->warning;
        uint64_t expiresAt = shared_->expiresAt;
        int generation = shared_->generation;
        lock.unlock();

        if (generation != qrGeneration_) makeQr(g, qrUrl, generation);

        int x = Ui::MARGIN + 20;
        g.text("Sign in with your phone", x, 120, 32, Theme::TextPrimary);
        const char* steps[] = {
            "1. Scan the code with a phone that is signed in to RomM.",
            "2. Check that the code matches, then approve RommSwitch.",
        };
        int ly = 180;
        for (const char* s : steps) {
            for (const auto& l : g.wrapLines(s, 22, 620, 2)) {
                g.text(l, x, ly, 22, Theme::TextSecondary);
                ly += g.lineHeight(22);
            }
            ly += 10;
        }
        g.text("Code", x, ly + 20, 18, Theme::TextSecondary);
        g.text(code, x, ly + 46, 54, Theme::BrandSoft);
        g.text("No camera? Open this address and enter the code:", x, ly + 140, 19, Theme::TextSecondary);
        g.text(verifyUrl, x, ly + 168, 20, Theme::TextPrimary, Align::Left, 640);
        uint64_t now = SDL_GetTicks();
        int secondsLeft = expiresAt > now ? static_cast<int>((expiresAt - now) / 1000) : 0;
        char left[64];
        std::snprintf(left, sizeof left, "New code in %d:%02d", secondsLeft / 60, secondsLeft % 60);
        g.text(left, x, ly + 214, 18, Theme::TextSecondary);
        if (!warning.empty()) g.text(warning, x, ly + 250, 18, Theme::Warning, Align::Left, 660);

        // The QR code, on white with a quiet zone.
        const int box = 380;
        int qx = Gfx::W - Ui::MARGIN - box - 20, qy = 130;
        g.fillRoundRect(qx, qy, box, box, 18, Theme::White);
        if (qr_) {
            SDL_Rect dst{qx + 20, qy + 20, box - 40, box - 40};
            SDL_RenderCopy(g.renderer(), qr_, nullptr, &dst);
        }
        Ui::spinner(g, qx + box / 2, qy + box + 50, 12);
        g.text("Waiting for approval", qx + box / 2, qy + box + 76, 18, Theme::TextSecondary, Align::Center);

        Ui::hints(g, {{Button::B, "Change server"}, {Button::Plus, "Exit"}});
    }

private:
    void start(App& app) {
        shared_->stop = true;
        shared_ = std::make_shared<Shared>();
        qrGeneration_ = -1;
        finishing_ = false;
        auto st = shared_;
        auto client = app.client();
        if (!client) {
            app.reset(Screens::setup());
            return;
        }
        DeviceInfo device = app.deviceInfo();
        app.background([st, client, device] { pairLoop(st, client, device); });
    }

    void finish(App& app, const std::string& token) {
        finishing_ = true;
        app.signIn(token);
        app.async<User>(
            shared_from_this(), [client = app.client()] { return client->me(); },
            [&app](User user) {
                app.setUsername(user.username);
                app.toast("Signed in as " + user.username);
                app.reset(Screens::home());
            },
            [&app](const ApiError&) {
                // Signed in either way; the name can wait.
                app.reset(Screens::home());
            });
    }

    void makeQr(Gfx& g, const std::string& url, int generation) {
        qrGeneration_ = generation;
        if (qr_) SDL_DestroyTexture(qr_);
        qr_ = nullptr;
        if (url.empty()) return;
        auto code = qrcodegen::QrCode::encodeText(url.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
        int n = code.getSize();
        SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, n, n, 32, SDL_PIXELFORMAT_ABGR8888);
        if (!s) return;
        auto* px = static_cast<uint32_t*>(s->pixels);
        for (int y = 0; y < n; ++y) {
            for (int x = 0; x < n; ++x) {
                px[y * (s->pitch / 4) + x] = code.getModule(x, y) ? 0xFF000000u : 0xFFFFFFFFu;
            }
        }
        qr_ = SDL_CreateTextureFromSurface(g.renderer(), s);
        SDL_FreeSurface(s);
        // Sharp modules when scaled up.
        if (qr_) SDL_SetTextureScaleMode(qr_, SDL_ScaleModeNearest);
    }

    std::shared_ptr<Shared> shared_ = std::make_shared<Shared>();
    SDL_Texture* qr_ = nullptr;
    int qrGeneration_ = -1;
    bool finishing_ = false;
};

}  // namespace

namespace Screens {
std::shared_ptr<Screen> pairing() { return std::make_shared<PairingScreen>(); }
}  // namespace Screens
