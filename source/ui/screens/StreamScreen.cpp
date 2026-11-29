// Playing a game streamed from RomM's emulator container: claim a session, wait for the
// room, then show the stream with a native Selkies client and forward the controller.
// Hold + and − together to open the menu (keep playing, emulator menu, save and quit, ...).

#include <SDL2/SDL.h>
#include <pthread.h>
#include <switch.h>

#include <algorithm>
#include <cmath>

#include "app/Log.hpp"
#include "app/System.hpp"
#include "core/Selkies.hpp"
#include "core/StreamSession.hpp"
#include "net/Http.hpp"
#include "stream/StreamClient.hpp"
#include "ui/App.hpp"
#include "ui/Widgets.hpp"
#include "ui/screens/Screens.hpp"

namespace {

constexpr int STREAM_W = 1280, STREAM_H = 720, STREAM_FPS = 60;
constexpr uint64_t MENU_HOLD_MS = 800;
constexpr uint64_t PAD_HEARTBEAT_MS = 200;
constexpr uint64_t KEY_TAP_MS = 80;

uint64_t nowMs() { return armTicksToNs(armGetSystemTick()) / 1000000; }

// Switch buttons by position onto the W3C standard layout: the bottom face button is
// "South" (Xbox A) whatever its label, as Steam and browsers map Nintendo pads.
struct PadMap {
    uint64_t mask;
    int button;
};
const PadMap PAD_MAP[] = {
    {HidNpadButton_B, Selkies::South},      {HidNpadButton_A, Selkies::East},
    {HidNpadButton_Y, Selkies::West},       {HidNpadButton_X, Selkies::North},
    {HidNpadButton_L, Selkies::LB},         {HidNpadButton_R, Selkies::RB},
    {HidNpadButton_ZL, Selkies::LT},        {HidNpadButton_ZR, Selkies::RT},
    {HidNpadButton_Minus, Selkies::Select}, {HidNpadButton_Plus, Selkies::Start},
    {HidNpadButton_StickL, Selkies::LStick}, {HidNpadButton_StickR, Selkies::RStick},
    {HidNpadButton_Up, Selkies::DUp},       {HidNpadButton_Down, Selkies::DDown},
    {HidNpadButton_Left, Selkies::DLeft},   {HidNpadButton_Right, Selkies::DRight},
};

enum class MenuItem { KeepPlaying, EmulatorMenu, Cheats, SaveQuit, QuitNoSave, Reload };

class StreamScreen : public Screen {
public:
    StreamScreen(Rom rom, int stateId, StreamContainer container)
        : rom_(std::move(rom)), stateId_(stateId), container_(std::move(container)) {}

    ~StreamScreen() override {
        client_.reset();
        // Leaving mid-game (the app closing): save and give the container back.
        if (session_) session_->requestStop(true);
        joinSession();
        if (texture_) SDL_DestroyTexture(texture_);
        System::keepAwake(false);
    }

    void onStart(App& app) override {
        Log::line("stream: %s (rom %d, %s, %s)", rom_.title().c_str(), rom_.id, rom_.platformSlug.c_str(),
                  container_.label.c_str());
        System::keepAwake(true);
        backend_ = std::make_unique<RommStreamingBackend>(app.client());
        startSession(app, false);
    }

    void update(App& app, const Input& in) override {
        StreamState st = session_ ? session_->state() : StreamState{};
        using P = StreamState::Phase;
        if (st.phase != loggedPhase_) {
            loggedPhase_ = st.phase;
            static const char* NAMES[] = {"claiming", "launching", "playing", "busy", "stopping", "ended", "failed"};
            Log::line("session: %s%s%s", NAMES[static_cast<int>(st.phase)], st.message.empty() ? "" : ": ",
                      st.message.c_str());
        }
        switch (st.phase) {
            case P::Claiming:
            case P::Launching:
                if (in.pressed(Button::B)) session_->requestStop(false);
                break;
            case P::Playing:
                updatePlaying(app, in, st);
                break;
            case P::Busy:
                if (st.ownSession && in.pressed(Button::A)) {
                    joinSession();
                    startSession(app, true);
                } else if (in.pressed(Button::B)) {
                    app.pop();
                }
                break;
            case P::Stopping:
                break;
            case P::Ended:
                client_.reset();
                if (!st.message.empty()) {
                    if (in.pressed(Button::A) || in.pressed(Button::B)) app.pop();
                } else {
                    app.toast(st.saved == 1 ? "Saved. Resume it from the game page." : "Stream ended");
                    app.pop();
                }
                break;
            case P::Failed:
                client_.reset();
                if (in.pressed(Button::A) || in.pressed(Button::B)) app.pop();
                break;
        }
    }

    void render(App&, Gfx& g) override {
        StreamState st = session_ ? session_->state() : StreamState{};
        using P = StreamState::Phase;
        if (st.phase == P::Playing && client_) {
            renderPlaying(g);
            return;
        }
        g.fillRect(0, 0, Gfx::W, Gfx::H, Theme::Background);
        Ui::background(g);
        Ui::header(g, rom_.title(), container_.label);
        switch (st.phase) {
            case P::Claiming:
                status(g, "Reserving a streaming container\xE2\x80\xA6", "");
                Ui::hints(g, {{Button::B, "Cancel"}});
                break;
            case P::Launching:
                status(g, "Starting " + (st.label.empty() ? container_.label : st.label) + "\xE2\x80\xA6",
                       st.launchPhase.empty() ? "" : "Server: " + st.launchPhase);
                Ui::hints(g, {{Button::B, "Cancel"}});
                break;
            case P::Playing:
                status(g, "Connecting to the stream\xE2\x80\xA6", "");
                break;
            case P::Busy:
                Ui::message(g, st.ownSession ? "You're already playing on this system" : "All streaming containers are busy",
                            st.ownSession ? "Your other session" + (st.busyRomName.empty() ? "" : " (" + st.busyRomName + ")") +
                                                " is still running. End it (with a save) and play this game instead?"
                                          : st.message + (st.busyRomName.empty() ? "" : " (" + st.busyRomName + ")"),
                            Theme::Warning);
                if (st.ownSession) Ui::hints(g, {{Button::A, "End it and play"}, {Button::B, "Back"}});
                else Ui::hints(g, {{Button::B, "Back"}});
                break;
            case P::Stopping:
                status(g, st.saving ? "Saving and closing the game\xE2\x80\xA6" : "Closing the game\xE2\x80\xA6", "");
                break;
            case P::Ended:
                Ui::message(g, "The stream ended", st.message);
                Ui::hints(g, {{Button::B, "Back"}});
                break;
            case P::Failed:
                Ui::message(g, "Couldn't stream this game", st.message, Theme::Error);
                Ui::hints(g, {{Button::B, "Back"}});
                break;
        }
    }

private:
    // Session thread

    static void* sessionEntry(void* self) {
        auto* s = static_cast<StreamScreen*>(self);
        s->session_->run(s->rom_.id, s->stateId_, s->endOther_, s->rom_.platformSlug);
        return nullptr;
    }

    void startSession(App& app, bool endOtherFirst) {
        endOther_ = endOtherFirst;
        session_ = std::make_unique<StreamSession>(*backend_, app.settings().server);
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 512 * 1024);
        sessionThreadStarted_ = pthread_create(&sessionThread_, &attr, &StreamScreen::sessionEntry, this) == 0;
        pthread_attr_destroy(&attr);
    }

    void joinSession() {
        if (sessionThreadStarted_) pthread_join(sessionThread_, nullptr);
        sessionThreadStarted_ = false;
    }

    // Playing

    void updatePlaying(App& app, const Input& in, const StreamState& st) {
        if (!client_) {
            Log::line("session: playing, connecting (%s decoding)", app.settings().hwDecode ? "hardware" : "software");
            client_ = std::make_unique<StreamClient>(st.url, STREAM_W, STREAM_H, STREAM_FPS, app.settings().hwDecode);
            padAnnounced_ = false;
            sentButtons_ = 0;
            std::fill(std::begin(sentAxes_), std::end(sentAxes_), 0.f);
            hintUntil_ = nowMs() + 5000;
        }
        uint64_t now = nowMs();
        if (pendingKeyUp_ && now >= pendingKeyUpAt_) {
            client_->send(Selkies::keyUp(pendingKeyUp_));
            pendingKeyUp_ = 0;
        }
        // The pad goes on the slot the server granted this connection (AUTH_SUCCESS).
        if (client_->status() == StreamClient::Status::Streaming && !padAnnounced_ && client_->padIndex() >= 0) {
            pad_ = client_->padIndex();
            client_->send(Selkies::padConnect(pad_, "Nintendo Switch Pro Controller"));
            padAnnounced_ = true;
        }

        if (menuOpen_) {
            updateMenu(app, in);
            return;
        }
        // Open the menu on a broken stream, so there's a way out.
        if (client_->status() == StreamClient::Status::Failed) {
            openMenu();
            return;
        }

        // Hold + and − to open the menu.
        bool combo = in.held(Button::Plus) && in.held(Button::Minus);
        if (combo) {
            if (comboSince_ == 0) comboSince_ = now;
            if (now - comboSince_ >= MENU_HOLD_MS) {
                comboSince_ = 0;
                openMenu();
                return;
            }
        } else {
            comboSince_ = 0;
        }
        forwardPad(in.raw(), in);
        if (now - lastPadHeartbeat_ >= PAD_HEARTBEAT_MS && padAnnounced_) {
            client_->send(Selkies::padHeartbeat(pad_));
            lastPadHeartbeat_ = now;
        }
    }

    void forwardPad(uint64_t buttons, const Input& in) {
        if (!padAnnounced_) return;
        uint64_t mine = 0;
        for (const auto& m : PAD_MAP) {
            if (buttons & m.mask) mine |= uint64_t(1) << m.button;
        }
        uint64_t changed = mine ^ sentButtons_;
        for (int b = 0; b < Selkies::PAD_BUTTONS; ++b) {
            if (changed & (uint64_t(1) << b)) client_->send(Selkies::padButton(pad_, b, (mine >> b) & 1 ? 1.f : 0.f));
        }
        sentButtons_ = mine;
        for (int a = 0; a < Selkies::PAD_AXES; ++a) {
            float v = in.stick(a);
            if (std::fabs(v) < 0.08f) v = 0.f;
            v = std::round(std::clamp(v, -1.f, 1.f) * 100.f) / 100.f;
            if (std::fabs(v - sentAxes_[a]) >= 0.02f || (v == 0.f && sentAxes_[a] != 0.f)) {
                client_->send(Selkies::padAxis(pad_, a, v));
                sentAxes_[a] = v;
            }
        }
    }

    // Lets go of everything the game holds, so nothing sticks while the menu is up.
    void releaseAll() {
        if (!client_ || !padAnnounced_) return;
        forwardPad(0, Input());
        for (int a = 0; a < Selkies::PAD_AXES; ++a) {
            if (sentAxes_[a] != 0.f) client_->send(Selkies::padAxis(pad_, a, 0.f));
            sentAxes_[a] = 0.f;
        }
    }

    // Menu

    std::vector<MenuItem> menuItems() const {
        std::vector<MenuItem> items = {MenuItem::KeepPlaying};
        if (Selkies::emulatorMenu(container_.emulator) != Selkies::MenuWay::None) items.push_back(MenuItem::EmulatorMenu);
        if (Selkies::hasDirectCheats(container_.emulator)) items.push_back(MenuItem::Cheats);
        items.push_back(MenuItem::SaveQuit);
        items.push_back(MenuItem::QuitNoSave);
        items.push_back(MenuItem::Reload);
        return items;
    }

    std::string label(MenuItem item) const {
        switch (item) {
            case MenuItem::KeepPlaying: return "Keep playing";
            case MenuItem::EmulatorMenu:
                return Selkies::hasDirectCheats(container_.emulator) ? "Emulator settings" : "Emulator menu & cheats";
            case MenuItem::Cheats: return "Cheats";
            case MenuItem::SaveQuit: return "Save and quit";
            case MenuItem::QuitNoSave: return "Quit without saving";
            case MenuItem::Reload: return "Reload the stream";
        }
        return "";
    }

    void openMenu() {
        releaseAll();
        menuOpen_ = true;
        menuFocus_ = 0;
    }

    void updateMenu(App& app, const Input& in) {
        auto items = menuItems();
        if (in.pressed(Button::Up) && menuFocus_ > 0) --menuFocus_;
        if (in.pressed(Button::Down) && menuFocus_ + 1 < static_cast<int>(items.size())) ++menuFocus_;
        if (in.pressed(Button::B) && client_->status() != StreamClient::Status::Failed) {
            menuOpen_ = false;
            return;
        }
        if (!in.pressed(Button::A)) return;
        MenuItem item = items[menuFocus_];
        menuOpen_ = false;
        switch (item) {
            case MenuItem::KeepPlaying:
                if (client_->status() == StreamClient::Status::Failed) client_.reset();  // reconnect
                break;
            case MenuItem::EmulatorMenu:
                if (Selkies::emulatorMenu(container_.emulator) == Selkies::MenuWay::BrokerToggle) {
                    toggleBrokerMenu(app);
                } else {
                    tapKey(Selkies::XK_Escape);
                }
                break;
            case MenuItem::Cheats:
                tapKey(Selkies::XK_F9);
                break;
            case MenuItem::SaveQuit:
                client_.reset();
                session_->requestStop(true);
                break;
            case MenuItem::QuitNoSave:
                client_.reset();
                session_->requestStop(false);
                break;
            case MenuItem::Reload:
                client_.reset();  // a new client connects next frame
                break;
        }
    }

    void tapKey(uint32_t keysym) {
        if (!client_) return;
        client_->send(Selkies::keyDown(keysym));
        pendingKeyUp_ = keysym;
        pendingKeyUpAt_ = nowMs() + KEY_TAP_MS;
    }

    // RetroArch's Quick Menu: romm-broker toggles it over stdin. Authorized by the room's own
    // token; the RomM token never goes to the broker.
    void toggleBrokerMenu(App& app) {
        StreamState st = session_->state();
        auto room = Selkies::parseRoom(st.url);
        if (!room) return;
        std::string url = room->menuUrl();
        app.async<bool>(
            shared_from_this(),
            [url] {
                Http::Request req;
                req.method = "POST";
                req.url = url;
                req.timeoutSec = 10;
                Http::Response res = Http::send(req);
                if (!res.ok()) throw ApiException(ApiError::network(res.transportError));
                return true;
            },
            nullptr, [&app](const ApiError&) { app.toast("Couldn't open RetroArch's menu"); });
    }

    // Drawing

    void status(Gfx& g, const std::string& title, const std::string& detail) {
        Ui::spinner(g, Gfx::W / 2, Gfx::H / 2 - 30);
        g.text(title, Gfx::W / 2, Gfx::H / 2 + 20, 26, Theme::TextPrimary, Align::Center, Gfx::W - 200);
        if (!detail.empty()) g.text(detail, Gfx::W / 2, Gfx::H / 2 + 60, 20, Theme::TextSecondary, Align::Center, Gfx::W - 200);
    }

    void renderPlaying(Gfx& g) {
        g.fillRect(0, 0, Gfx::W, Gfx::H, Theme::Black);
        VideoPicture pic;
        if (client_->video().take(pic)) upload(g, pic);
        if (texture_) {
            g.image(texture_, 0, 0, Gfx::W, Gfx::H, Fit::Contain);
        } else {
            status(g, client_->status() == StreamClient::Status::Failed ? "The stream stopped" : "Waiting for the picture\xE2\x80\xA6",
                   client_->status() == StreamClient::Status::Failed ? client_->error() : "");
        }
        uint64_t now = nowMs();
        if (now < hintUntil_ && !menuOpen_) {
            int w = 460;
            g.fillRoundRect((Gfx::W - w) / 2, 24, w, 48, 24, Theme::Black.withAlpha(170));
            g.text("Hold  +  and  \xE2\x88\x92  for the menu", Gfx::W / 2, 24 + (48 - g.lineHeight(20)) / 2, 20,
                   Theme::TextPrimary, Align::Center);
        }
        if (menuOpen_) renderMenu(g);
    }

    // NV12 -> I420, for a renderer without NV12 textures.
    static VideoPicture toI420(const VideoPicture& nv) {
        VideoPicture out;
        out.format = VideoPicture::Format::I420;
        out.width = nv.width;
        out.height = nv.height;
        out.planes[0] = nv.planes[0];
        out.pitches[0] = nv.pitches[0];
        int cw = (nv.width + 1) / 2, ch = (nv.height + 1) / 2;
        out.planes[1].resize(static_cast<size_t>(cw) * ch);
        out.planes[2].resize(static_cast<size_t>(cw) * ch);
        out.pitches[1] = out.pitches[2] = cw;
        for (int y = 0; y < ch; ++y) {
            const uint8_t* row = nv.planes[1].data() + static_cast<size_t>(y) * nv.pitches[1];
            for (int x = 0; x < cw; ++x) {
                out.planes[1][static_cast<size_t>(y) * cw + x] = row[2 * x];
                out.planes[2][static_cast<size_t>(y) * cw + x] = row[2 * x + 1];
            }
        }
        return out;
    }

    void upload(Gfx& g, const VideoPicture& in) {
        VideoPicture converted;
        const VideoPicture* src = &in;
        if (in.format == VideoPicture::Format::NV12 && nv12Unsupported_) {
            converted = toI420(in);
            src = &converted;
        }
        const VideoPicture& pic = *src;
        Uint32 format = pic.format == VideoPicture::Format::NV12 ? SDL_PIXELFORMAT_NV12 : SDL_PIXELFORMAT_IYUV;
        if (!texture_ || texW_ != pic.width || texH_ != pic.height || texFormat_ != format) {
            if (texture_) SDL_DestroyTexture(texture_);
            texture_ = SDL_CreateTexture(g.renderer(), format, SDL_TEXTUREACCESS_STREAMING, pic.width, pic.height);
            texW_ = pic.width;
            texH_ = pic.height;
            texFormat_ = format;
            if (texture_) SDL_SetTextureScaleMode(texture_, SDL_ScaleModeLinear);
        }
        if (!texture_) {
            Log::line("video: can't create a %s texture: %s", format == SDL_PIXELFORMAT_NV12 ? "NV12" : "IYUV", SDL_GetError());
            if (format == SDL_PIXELFORMAT_NV12) {
                nv12Unsupported_ = true;  // convert from the next picture on
                texFormat_ = 0;
            }
            return;
        }
        if (pic.format == VideoPicture::Format::NV12) {
            SDL_UpdateNVTexture(texture_, nullptr, pic.planes[0].data(), pic.pitches[0], pic.planes[1].data(), pic.pitches[1]);
        } else {
            SDL_UpdateYUVTexture(texture_, nullptr, pic.planes[0].data(), pic.pitches[0], pic.planes[1].data(), pic.pitches[1],
                                 pic.planes[2].data(), pic.pitches[2]);
        }
    }

    void renderMenu(Gfx& g) {
        Ui::dim(g, 150);
        auto items = menuItems();
        int h = 120 + static_cast<int>(items.size()) * 64;
        int x, y;
        Ui::panel(g, 560, h, x, y);
        g.text(rom_.title(), x + 36, y + 28, 26, Theme::TextPrimary, Align::Left, 490);
        std::string sub = container_.label;
        if (client_) {
            sub += "  \xC2\xB7  " + std::to_string(client_->video().fps()) + " fps  \xC2\xB7  " +
                   std::to_string(client_->kbps() / 1000) + " Mbps";
            if (client_->video().hardware()) sub += "  \xC2\xB7  HW";
        }
        g.text(sub, x + 36, y + 64, 17, Theme::TextSecondary, Align::Left, 490);
        int iy = y + 104;
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            bool f = i == menuFocus_;
            g.fillRoundRect(x + 24, iy, 512, 52, 14, f ? Theme::SurfaceHigh : Theme::Surface);
            if (f) g.strokeRoundRect(x + 21, iy - 3, 518, 58, 16, 3, Theme::BrandSoft);
            Color c = items[i] == MenuItem::QuitNoSave ? Theme::Error : Theme::TextPrimary;
            g.text(label(items[i]), x + 44, iy + (52 - g.lineHeight(21)) / 2, 21, c);
            iy += 64;
        }
        if (client_ && client_->status() == StreamClient::Status::Failed)
            g.text(client_->error(), Gfx::W / 2, y + h + 14, 18, Theme::Error, Align::Center, Gfx::W - 120);
        Ui::hints(g, {{Button::A, "Select"}, {Button::B, "Back to the game"}});
    }

    Rom rom_;
    int stateId_;
    StreamContainer container_;
    std::unique_ptr<RommStreamingBackend> backend_;
    std::unique_ptr<StreamSession> session_;
    pthread_t sessionThread_{};
    bool sessionThreadStarted_ = false;
    bool endOther_ = false;

    std::unique_ptr<StreamClient> client_;
    bool padAnnounced_ = false;
    int pad_ = 0;
    uint64_t sentButtons_ = 0;
    float sentAxes_[Selkies::PAD_AXES] = {0, 0, 0, 0};
    uint64_t lastPadHeartbeat_ = 0;
    uint64_t comboSince_ = 0;
    uint64_t hintUntil_ = 0;
    uint32_t pendingKeyUp_ = 0;
    uint64_t pendingKeyUpAt_ = 0;

    bool menuOpen_ = false;
    int menuFocus_ = 0;

    SDL_Texture* texture_ = nullptr;
    int texW_ = 0, texH_ = 0;
    Uint32 texFormat_ = 0;
    bool nv12Unsupported_ = false;
    StreamState::Phase loggedPhase_ = StreamState::Phase::Ended;
};

}  // namespace

namespace Screens {
std::shared_ptr<Screen> stream(const Rom& rom, int stateId, const StreamContainer& container) {
    return std::make_shared<StreamScreen>(rom, stateId, container);
}
}  // namespace Screens
