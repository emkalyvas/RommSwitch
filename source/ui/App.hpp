#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "app/Downloads.hpp"
#include "app/Settings.hpp"
#include "app/Workers.hpp"
#include "install/SwitchInstall.hpp"
#include "romm/Library.hpp"
#include "romm/RommClient.hpp"
#include "ui/Gfx.hpp"
#include "ui/Images.hpp"
#include "ui/Input.hpp"

class App;

// One full-screen page. Screens live on App's stack; the top one gets input.
class Screen : public std::enable_shared_from_this<Screen> {
public:
    virtual ~Screen() = default;
    // First time on top.
    virtual void onStart(App&) {}
    // On top again after the screen above it closed.
    virtual void onResume(App&) {}
    virtual void update(App& app, const Input& in) = 0;
    virtual void render(App& app, Gfx& g) = 0;

    bool started = false;
};

// The app shell: main loop, screen stack, the signed-in session, background work.
class App {
public:
    static constexpr const char* VERSION = "1.0.0";

    App(SDL_Renderer* renderer, const void* fontData, size_t fontSize);
    ~App();

    void run();
    void quit() { quitting_ = true; }

    // Navigation.
    void push(std::shared_ptr<Screen> screen);
    void pop();
    // Replaces the whole stack: used when the session changes.
    void reset(std::shared_ptr<Screen> screen);
    // The first screen for the stored session: setup, pairing or home.
    void showStart();

    // Runs `work` on a worker thread, then `onOk` or `onError` on the UI thread, but only
    // while `owner` is still alive. A lost sign-in goes straight back to pairing instead.
    template <class T>
    void async(const std::shared_ptr<Screen>& owner, std::function<T()> work, std::function<void(T)> onOk,
               std::function<void(const ApiError&)> onError);
    // Long jobs (game downloads) on their own thread, so browsing stays responsive.
    void background(std::function<void()> job) { downloadPool_.submit(std::move(job)); }
    void post(std::function<void()> fn) { mainQueue_.post(std::move(fn)); }

    // Session.
    Settings& settings() { return settings_; }
    std::shared_ptr<const RommClient> client() const { return client_; }
    void setServer(const std::string& server);
    void signIn(const std::string& token);
    void setUsername(const std::string& username);
    void signOut();
    DeviceInfo deviceInfo() const;

    // The playable library, cached from the last home load.
    std::shared_ptr<const Library> library() const { return library_; }
    void setLibrary(Library library) { library_ = std::make_shared<const Library>(std::move(library)); }

    Downloads& downloads() { return *downloads_; }
    InstallRecords& installs() { return *installs_; }
    ImageCache& images() { return *images_; }
    Gfx& gfx() { return gfx_; }

    std::string coverUrl(const Rom& rom, bool large = false) const;
    // A short message over the bottom of the screen.
    void toast(const std::string& text);

private:
    void handleUnauthorized();
    void startTop();
    void renderToast();

    Gfx gfx_;
    Input input_;
    Settings settings_;
    std::shared_ptr<const RommClient> client_;
    std::shared_ptr<const Library> library_;
    std::unique_ptr<Downloads> downloads_;
    std::unique_ptr<InstallRecords> installs_;
    std::unique_ptr<ImageCache> images_;
    WorkerPool apiPool_{3};
    WorkerPool downloadPool_{1};
    MainQueue mainQueue_;
    std::vector<std::shared_ptr<Screen>> stack_;
    std::vector<std::shared_ptr<Screen>> graveyard_;  // popped this frame, freed after it
    std::string nickname_;
    std::string toast_;
    uint64_t toastUntil_ = 0;
    bool quitting_ = false;
};

template <class T>
void App::async(const std::shared_ptr<Screen>& owner, std::function<T()> work, std::function<void(T)> onOk,
                std::function<void(const ApiError&)> onError) {
    std::weak_ptr<Screen> weak = owner;
    auto session = client_;
    apiPool_.submit([this, weak, session, work = std::move(work), onOk = std::move(onOk),
                     onError = std::move(onError)]() {
        auto value = std::make_shared<std::optional<T>>();
        ApiError error;
        try {
            value->emplace(work());
        } catch (const ApiException& e) {
            error = e.error;
        } catch (const std::exception& e) {
            error = ApiError::unexpected(e.what());
        }
        mainQueue_.post([this, weak, session, value, error, onOk, onError]() {
            if (error.kind == ApiError::Kind::Unauthorized && session && session == client_) {
                handleUnauthorized();
                return;
            }
            auto alive = weak.lock();
            if (!alive) return;
            if (value->has_value()) {
                if (onOk) onOk(std::move(**value));
            } else if (onError) {
                onError(error);
            }
        });
    });
}
