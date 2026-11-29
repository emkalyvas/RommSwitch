// RommSwitch: a RomM client for Nintendo Switch homebrew.
//
// Browse a self-hosted RomM library with the controller, sign in with a QR code, download
// games to the SD card and play them in RetroArch.

#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>
#include <switch.h>

#include <cstdio>

#include "net/Http.hpp"
#include "ui/App.hpp"

namespace {

// Bigger TCP receive buffers than libnx's default: game downloads run several times faster.
void initSockets() {
    SocketInitConfig cfg = *socketGetDefaultInitConfig();
    cfg.tcp_rx_buf_size = 0x40000;
    cfg.tcp_rx_buf_max_size = 0x100000;
    cfg.tcp_tx_buf_size = 0x10000;
    cfg.tcp_tx_buf_max_size = 0x40000;
    cfg.sb_efficiency = 8;
    if (R_FAILED(socketInitialize(&cfg))) socketInitializeDefault();
}

}  // namespace

int main(int, char**) {
    initSockets();
#ifdef DEBUG_NXLINK
    nxlinkStdio();
#endif
    plInitialize(PlServiceType_User);
    timeInitialize();
    Http::globalInit(std::string("RommSwitch/") + App::VERSION);

    int status = 0;
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        std::printf("SDL_Init: %s\n", SDL_GetError());
        status = 1;
    } else {
        IMG_Init(IMG_INIT_PNG | IMG_INIT_JPG | IMG_INIT_WEBP);
        TTF_Init();
        SDL_Window* window = SDL_CreateWindow("RommSwitch", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, Gfx::W,
                                              Gfx::H, SDL_WINDOW_SHOWN);
        SDL_Renderer* renderer =
            window ? SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC) : nullptr;
        PlFontData font = {};
        if (!renderer || R_FAILED(plGetSharedFontByType(&font, PlSharedFontType_Standard))) {
            std::printf("Renderer or font unavailable: %s\n", SDL_GetError());
            status = 1;
        } else {
            SDL_RenderSetLogicalSize(renderer, Gfx::W, Gfx::H);
            {
                App app(renderer, font.address, font.size);
                app.run();
            }
        }
        if (renderer) SDL_DestroyRenderer(renderer);
        if (window) SDL_DestroyWindow(window);
        TTF_Quit();
        IMG_Quit();
        SDL_Quit();
    }

    Http::globalCleanup();
    timeExit();
    plExit();
    socketExit();
    return status;
}
