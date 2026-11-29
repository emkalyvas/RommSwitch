# RommSwitch

A Nintendo Switch homebrew client for a self-hosted [RomM](https://github.com/rommapp/romm) server.
Browse your library with the controller, sign in with a QR code, and play in one of two modes:

- **On this Switch** (default): games are downloaded and run in RetroArch.
- **Streamed from RomM**: the game runs in RomM's emulator container and the Switch shows the
  stream. Only available when streaming is set up on the server.

**Switch games can be installed** straight from RomM to the SD card or system memory in either mode.

## Features

- **Sign-in** with a QR code: RomM's device flow; the Switch gets its own device token.
- **Home rows**: Continue playing, Systems, Recommended for you, Released on this day, Recently added.
- **Search** across your library with the system keyboard.
- **Local play**: the game is downloaded to `sdmc:/roms/...` and RetroArch's core for its system is
  started with it. Multi-disc and folder games are unpacked.
- **Streaming**: a native client for RomM's emulator streaming (Selkies over WebSockets). The Switch's
  browser can't play the stream, so RommSwitch decodes it itself with the hardware video decoder.
- **Switch games** (NSP/NSZ/XCI/XCZ) are installed straight from RomM and launched from the HOME Menu.
- **"Last played"** is updated in RomM when you start a game, so Continue playing stays current.

## Requirements

- A Switch running homebrew (Atmosphère) with the **Homebrew Menu**. Launch RommSwitch as a
  title override (hold R while opening a game) rather than from the Album, for full memory.
- **RetroArch for Switch** with the cores for your systems in `sdmc:/retroarch/cores/`
  (RetroArch: Main Menu > Online Updater > Core Downloader). The game page says which core it needs.
- For installing Switch games: Atmosphère **with sigpatches**, as for any installer. Without them,
  installed games won't start.
- RomM 5.1 or newer (QR sign-in); built against 5.4.1.
- The Switch must trust the server's HTTPS certificate (Let's Encrypt works; self-signed doesn't).
  Plain `http://` addresses work too.

## Install

Copy `RommSwitch.nro` to `sdmc:/switch/RommSwitch/RommSwitch.nro` (or anywhere under `sdmc:/switch/`),
then open it from the Homebrew Menu.

## Using it

1. Enter the server address (e.g. `games.example.net`) on the system keyboard.
2. Scan the QR code with a phone signed in to RomM and approve RommSwitch. The Switch gets its own
   device token (named after the console's nickname).
3. Pick a system or game from the home rows. On the game page:
   - **Download and play** / **Play**: downloads (with progress, B cancels), marks it played in RomM,
     then RommSwitch closes and RetroArch opens the game. Quitting RetroArch returns to the Homebrew Menu.
   - **Download only** / **Delete from Switch**.
4. Controls: A select, B back, Y search, X refresh, − settings, + exit, L/R jump, right stick scrolls a
   game's summary.

### Play modes

Settings > **Play games** switches between **On this Switch (RetroArch)** and **Streamed from RomM**.
The home screen header says "Streaming" while stream mode is on. Stream mode needs streaming set up in
RomM: RomM 5.4 streaming, a `webstation` container with romm-broker, and the streaming permission for
your account. Without it, RommSwitch stays in local mode.

In stream mode:

- The home rows and systems show what the server can stream, plus Switch games for installing.
- A game's page has **Play**, and **Resume** when a save state the stream can load exists (the newest
  one). Switch games also keep **Install** / **Uninstall**.
- **Play** reserves a streaming container, waits for the emulator to start, then shows the stream
  at 1280×720, 60 fps. The controller is the stream's player 1.
  - Buttons are mapped **by position**, like Steam and browsers map Nintendo pads: the bottom face
    button (B) is the Xbox "A".
- **Hold + and − together** for the menu: **Keep playing**, **Emulator menu & cheats** (or **Emulator
  settings** and **Cheats** for DuckStation), **Save and quit**, **Quit without saving**, **Reload the stream**.
  - How the emulator menu opens depends on the emulator: RetroArch's Quick Menu via romm-broker,
    Escape for DuckStation, PCSX2 and PPSSPP, and nothing for other emulators.
- The session sends RomM a heartbeat every 30 s and uses save-and-exit on quit (with release as
  the fallback). If your other session on that system is still running, RommSwitch offers to end
  it and play.
- Closing RommSwitch from the HOME Menu mid-game saves and quits first.
- Settings > **Stream video decoding** switches between the hardware decoder (default) and FFmpeg's
  slower software decoder, for troubleshooting.
- Stream milestones and errors are logged to `sdmc:/switch/RommSwitch/rommswitch.log`.

### Switch games

A Switch game's page shows **Install** (or **Reinstall**) and **Uninstall** instead of Play:

- **Install** installs every NSP/NSZ/XCI/XCZ file of the RomM entry: base game, then updates, then DLC
  (by RomM's file category). The game then appears on the HOME Menu like any installed title.
- It streams from the server: nothing is copied to the SD card first. NSZ/XCZ are decompressed
  and re-encrypted on the fly. If the server can't serve partial downloads (HTTP Range), each file
  is downloaded to `sdmc:/switch/RommSwitch/tmp/` first, installed, then deleted.
- It checks free space and imports tickets. The console stays awake until the install finishes,
  B cancels, and a cancelled or failed install removes what it had written so far.
- **Uninstall** removes the application with its updates and DLC (`nsDeleteApplicationCompletely`).
- Settings > **Install Switch games to** chooses the SD card (default) or system memory.

Downloads go to `sdmc:/roms/<RomM folder name>/` (e.g. `sdmc:/roms/snes/Super Metroid (USA).sfc`).
Multi-file games (folders, multi-disc) arrive as a zip and are unpacked into their own folder; the
`.m3u`/`.cue`/`.gdi` is what RetroArch opens. RommSwitch never overwrites or deletes files it didn't
download itself. RetroArch's saves stay in RetroArch's folders.

## Files on the SD card

| Path | What |
| --- | --- |
| `sdmc:/switch/RommSwitch/settings.json` | Server, device token, username, device id; optional `cores_dir` and `roms_dir` overrides |
| `sdmc:/switch/RommSwitch/downloads.json` | Which games RommSwitch downloaded, and where |
| `sdmc:/switch/RommSwitch/installs.json` | Which Switch games RommSwitch installed, as which application id |

The token is stored as plain text: the Switch has no keystore for homebrew. It's a per-device token,
so **Sign out** in Settings forgets it, and RomM can revoke it (Profile > Devices).

## Building

No local toolchain needed. `build.sh` runs `make` in the official `devkitpro/devkita64` Docker image.
The first build also compiles FFmpeg (`scripts/build-ffmpeg.sh`, a few minutes, cached in `deps/`):

- It starts from devkitPro's switch-ffmpeg 7.1, with its NVDEC patches fetched at a pinned commit and
  checksummed.
- It adds the fixes in `patches/`. The portlibs build crashes on streams that use long-term reference
  frames.
- Only the H.264/H.265 decoders are built.

```bash
./build.sh          # -> RommSwitch.nro
./build.sh clean
./build.sh test     # host unit tests (g++ + libzstd), no Docker
```

With devkitPro installed locally (`switch-dev`, `switch-sdl2`, `switch-sdl2_ttf`, `switch-sdl2_image`,
`switch-curl`, `switch-zlib`, `switch-zstd`, `switch-libopus`, `switch-minizip`), run
`scripts/build-ffmpeg.sh` once, then plain `make` works too.

### Checking stream mode from a PC

`tools/streamprobe/run.sh` checks stream mode against a real server without a Switch. It builds and
runs in Docker, with no local packages needed:

```bash
tools/streamprobe/run.sh --server https://games.example.net [--rom ID] [--seconds 20] [--tap-at S] [--save]
```

It runs the app's own code: `RommClient`, `StreamSession`, `WsConnection`, and the WebSocket and Selkies
layers. In one pass it:

- reserves a session and connects to the stream;
- decodes the video and sound in software;
- presses Start on the pad slot the server grants, and checks that the picture changes;
- ends the session **without saving** (unless `--save`).

It writes `build-tests/probe-out/{before-tap,after-tap,last-frame}.ppm`. The first run signs in with
the QR/device flow; the token is kept in `~/.config/rommswitch-probe/token`. The device appears in RomM
as "RommSwitch stream probe (PC)" and can be revoked there.

Verified on 2026-11-29 against RomM 5.4.1 with the webstation image (Selkies 2.2.1), using a GBA game
on RA mGBA:

- the room came up 1 s after the claim;
- H.264 1280×720 at about 58 fps and about 2 Mbps, decoded with no errors;
- Opus audio, decoded with no errors;
- pressing Start on the title screen opened the game's menu;
- the session ended cleanly.

## How it works

| Piece | Where |
| --- | --- |
| Pure logic, unit-tested on the PC | `source/core/` (URLs, models, dates, core mapping, file rules, pairing) |
| HTTP (libcurl; TLS through the Switch's own ssl service and CA store) | `source/net/Http.*` |
| RomM API and the home rows | `source/romm/` |
| Settings, downloads + unzip (minizip), worker threads, libnx services | `source/app/` |
| Switch title installer (ncm placeholders, content meta DB, es tickets, ns records) | `source/install/` |
| PFS0/HFS0/XCI/CNMT parsing and the NCZ decoder (zstd), unit-tested | `source/core/SwitchFormats.*` |
| Stream session state machine, WebSocket framing, Selkies protocol | `source/core/StreamSession.*`, `WebSocket.*`, `Selkies.*` |
| Native stream client: WebSocket over curl's TLS, FFmpeg decoding (NVDEC via nvtegra, software fallback), Opus audio | `source/stream/` |
| SDL2 UI: renderer helpers, input, async cover cache, widgets, app shell | `source/ui/` |
| Screens: setup, pairing, home, system, search, game, settings | `source/ui/screens/` |
| Vendored: nlohmann/json 3.11.3, Nayuki QR Code generator 1.8.0 (both MIT) | `lib/` |

Playing a game: `GET /api/roms/{id}` → `GET /api/roms/{id}/content/{fs_name}?purpose=play` to the SD
card → `PUT /api/roms/{id}/props?update_last_played=true` → `envSetNextLoad(core.nro, "core.nro rom")`
→ exit, and the Homebrew Menu's loader starts RetroArch's core with the game.

Streaming a game: `POST /api/streaming/sessions` → poll `.../status` for the room URL
(`/streaming/?token=T`) → WebSocket `wss://host/streaming/stream/api/websockets?token=T` → send
`SETTINGS,{"encoder":"h264enc","manual_width":1280,...}` → on `server_settings`, `START_VIDEO` and
`START_AUDIO`. After that:

- Video arrives as `0x04` frames: a 12-byte big-endian header, then Annex-B H.264.
- Audio arrives as `0x01` messages: a flag byte, then Opus at 48 kHz stereo.
- The client sends `CLIENT_FRAME_ACK <id> <held ms>` every 50 ms, which paces the server.
- The controller is sent as `js,c` / `js,b` / `js,a` / `js,h` in the W3C standard layout.
- RomM gets a heartbeat every 30 s; quitting sends `save-and-exit`.

The protocol is that of Selkies 2.2.1, the version the webstation image ships.

Installing a Switch game, per file: Range-read the PFS0 (or the XCI's secure HFS0) header →
import `.tik`/`.cert` with `es` → for each `*.cnmt.nca`: write it to an ncm placeholder, register
it, mount it (`FsFileSystemType_ContentMeta`) and read the `.cnmt` → write and register every NCA it
lists (`.ncz` decoded and AES-CTR re-encrypted) → `ncmContentMetaDatabaseSet` + `Commit` → merge into
the application record (`ns` cmd 16), so the HOME Menu shows it.

The core for each RomM system is chosen in `source/core/Cores.cpp`: the first installed core from a
ranked list (e.g. SNES: Snes9x, bsnes, Snes9x 2010).

## License

RommSwitch is released under the [MIT License](LICENSE).

Bundled in `lib/`: [nlohmann/json](https://github.com/nlohmann/json) 3.11.3 (MIT) and Nayuki's
[QR Code generator](https://github.com/nayuki/QR-Code-generator) 1.8.0 (MIT), under their own licenses.
The `.nro` also links FFmpeg, built with `--enable-gpl`, because devkitPro's NVDEC support is GPL-only.
A built `.nro` is therefore distributed under the GPL (v2 or later); the RommSwitch sources remain MIT,
which is GPL-compatible. It also links devkitPro's portlibs (SDL2, curl, libopus, zstd, minizip and
others), each under its own license.
