#include "ui/App.hpp"

#include <switch.h>

#include "app/Log.hpp"
#include "app/System.hpp"
#include "core/ServerUrl.hpp"
#include "ui/Widgets.hpp"
#include "ui/screens/Screens.hpp"

App::App(SDL_Renderer* renderer, const void* fontData, size_t fontSize) {
    gfx_.init(renderer, fontData, fontSize);
    input_.init();
    settings_ = Settings::load();
    Log::open();
    Log::line("RommSwitch %s started (%s)", VERSION, System::isAppletMode() ? "applet mode" : "application mode");
    downloads_ = std::make_unique<Downloads>(Settings::folder() + "/downloads.json", settings_.romsDir);
    installs_ = std::make_unique<InstallRecords>(Settings::folder() + "/installs.json");
    // Applet mode (album) has far less memory: keep fewer covers around there.
    images_ = std::make_unique<ImageCache>(renderer, 2, System::isAppletMode() ? 60 : 160);
    nickname_ = System::deviceNickname();
    if (!settings_.server.empty() && !settings_.token.empty())
        client_ = std::make_shared<RommClient>(settings_.server, settings_.token);
    else if (!settings_.server.empty())
        client_ = std::make_shared<RommClient>(settings_.server, "");
    auto session = client_;
    images_->setHeaders([session](const std::string& url) {
        return session ? session->headersFor(url) : std::vector<std::string>{};
    });
}

App::~App() {
    // Stop network work first. Closing the screens cancels a download or unpack in progress,
    // so the worker pools can then be joined quickly.
    Http::abortAll();
    stack_.clear();
    graveyard_.clear();
    images_->shutdown();
    apiPool_.shutdown();
    downloadPool_.shutdown();
    images_.reset();
    gfx_.shutdown();
}

void App::run() {
    showStart();
    while (!quitting_ && appletMainLoop()) {
        uint64_t now = armTicksToNs(armGetSystemTick()) / 1000000;
        input_.update(now);
        mainQueue_.drain();
        images_->pump();

        startTop();
        if (!stack_.empty()) {
            auto top = stack_.back();
            top->update(*this, input_);
        }
        // A screen opened during update starts before its first frame is drawn.
        startTop();
        graveyard_.clear();

        gfx_.beginFrame();
        if (!stack_.empty()) {
            auto top = stack_.back();
            top->render(*this, gfx_);
        }
        renderToast();
        gfx_.endFrame();
    }
}

void App::startTop() {
    while (!stack_.empty() && !stack_.back()->started) {
        auto top = stack_.back();
        top->started = true;
        top->onStart(*this);
    }
}

void App::push(std::shared_ptr<Screen> screen) { stack_.push_back(std::move(screen)); }

void App::pop() {
    if (stack_.size() <= 1) return;
    graveyard_.push_back(stack_.back());
    stack_.pop_back();
    stack_.back()->onResume(*this);
}

void App::reset(std::shared_ptr<Screen> screen) {
    for (auto& s : stack_) graveyard_.push_back(s);
    stack_.clear();
    stack_.push_back(std::move(screen));
}

void App::showStart() {
    if (settings_.server.empty()) {
        reset(Screens::setup());
    } else if (settings_.token.empty()) {
        reset(Screens::pairing());
    } else {
        reset(Screens::home());
    }
}

void App::setServer(const std::string& server) {
    if (server != settings_.server) {
        // A new server means a new sign-in.
        settings_.token.clear();
        settings_.username.clear();
        library_.reset();
        images_->clear();
    }
    settings_.server = server;
    settings_.save();
    client_ = std::make_shared<RommClient>(server, settings_.token);
    auto session = client_;
    images_->setHeaders([session](const std::string& url) { return session->headersFor(url); });
}

void App::signIn(const std::string& token) {
    settings_.token = token;
    settings_.save();
    client_ = std::make_shared<RommClient>(settings_.server, token);
    auto session = client_;
    images_->setHeaders([session](const std::string& url) { return session->headersFor(url); });
}

void App::setUsername(const std::string& username) {
    settings_.username = username;
    settings_.save();
}

void App::signOut() {
    settings_.token.clear();
    settings_.username.clear();
    settings_.save();
    library_.reset();
    client_ = std::make_shared<RommClient>(settings_.server, "");
    auto session = client_;
    images_->setHeaders([session](const std::string& url) { return session->headersFor(url); });
}

void App::handleUnauthorized() {
    signOut();
    reset(Screens::pairing());
    toast("RomM signed this Switch out. Scan the code to sign in again.");
}

DeviceInfo App::deviceInfo() const {
    DeviceInfo info;
    info.identifier = settings_.deviceId;
    info.name = nickname_.empty() ? "Nintendo Switch" : nickname_;
    info.appVersion = VERSION;
    return info;
}

std::string App::coverUrl(const Rom& rom, bool large) const {
    std::string path = rom.coverPath(large);
    if (path.empty() || !client_) return "";
    return client_->absolute(path);
}

void App::toast(const std::string& text) {
    toast_ = text;
    toastUntil_ = SDL_GetTicks() + 3500;
}

void App::renderToast() {
    if (toast_.empty() || SDL_GetTicks() > toastUntil_) return;
    int w = std::min(gfx_.textWidth(toast_, 20) + 48, Gfx::W - 120);
    int x = (Gfx::W - w) / 2;
    int y = Gfx::H - 130;
    gfx_.fillRoundRect(x, y, w, 52, 26, Theme::SurfaceHigh);
    gfx_.strokeRoundRect(x, y, w, 52, 26, 1, Theme::Brand);
    gfx_.text(toast_, Gfx::W / 2, y + (52 - gfx_.lineHeight(20)) / 2, 20, Theme::TextPrimary, Align::Center, w - 48);
}
