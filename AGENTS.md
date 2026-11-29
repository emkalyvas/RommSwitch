# AGENTS.md: guide for AI agents working on RommSwitch

RommSwitch is a Nintendo Switch homebrew client for a self-hosted RomM server. It is a C++17
libnx app that uses SDL2 for its UI. It talks to the RomM 5.4.1 API: the contract is the server's own
`/openapi.json` (public on any RomM server). Re-fetch it and diff before changing models for a newer RomM.

**How games are played** (Settings > Play games):
- **Local mode** downloads the ROM and chain-loads a RetroArch core (`envSetNextLoad`).
- **Stream mode** plays RomM's emulator streaming with a native Selkies 2.2.1 client
  (`source/stream/`). The Switch's browser applet has no WebCodecs, so it can't play the stream.
  - The protocol notes are in `core/Selkies.hpp`.
  - The session lifecycle (claim, launch, heartbeat, save-and-exit) is in `core/StreamSession`.
- **Switch games** are installed in either mode (`source/install/`), like Awoo, Tinleaf or DBI do.

## Layout
- `source/core/` holds pure logic (no libnx, no SDL), covered by host tests in `tests/`. Put decisions,
  parsing and rules here.
- `source/net/` is the libcurl wrapper. `source/romm/` is `RommClient` (endpoints), plus `Library`
  (home rows, filtered to playable systems).
- `source/app/` holds Settings, Downloads (download, unzip, manifest), Storage, `System` (libnx: swkbd,
  nickname, time, chain-load) and Workers (a pthread pool and the main-thread queue).
- `source/install/` is the title installer:
  - `NxServices` has hand-written IPC for es ImportTicket and ns application records (cmds 16, 17, 27).
  - `Installer` installs NCAs with ncm and records the content meta.
  - `Source` reads over HTTP Range requests or from a file.
  - `SwitchInstall` installs every file of a RomM entry and keeps `InstallRecords`.
- `source/stream/` is the stream client:
  - `WsConnection` runs a WebSocket over curl's CONNECT_ONLY TLS.
  - `StreamClient` runs the connection thread, frame acks and message dispatch.
  - `VideoDecoder` uses FFmpeg: nvtegra hardware decoding, with software as the fallback.
  - `AudioPlayer` decodes Opus into an SDL audio queue.
- `source/ui/` has `App` (screen stack, `async<T>()`, session), `Gfx` (text/shape/image drawing with
  caches), `Input`, `Images` (async covers) and `Widgets`.
- `source/ui/screens/` has one file per screen, created through the factories in `Screens.hpp`.

## Rules
1. **Threads:**
   - Network and disk work runs off the UI thread: use `App::async<T>(owner, work, onOk, onError)`,
     or `App::background` for long jobs.
   - Callbacks only run while the owning screen is alive.
   - A 401 automatically signs out and returns to pairing.
   - Never touch SDL textures from a worker; workers produce surfaces or data.
2. **Security:**
   - The bearer token goes only to the server's own origin (`RommClient::headersFor`).
   - The token is never logged.
3. **SD card:**
   - Never overwrite or delete files RommSwitch didn't download (`Downloads::targetBase`, manifest).
   - Zip entries go through `LocalFiles::safeEntryPath`.
4. **UI:**
   - 1280×720 logical.
   - Focus is always visible.
   - A focused card grows without moving its neighbours.
   - Every screen shows button hints.
   - Errors are phrased for a person holding a Switch.
5. **Installer:**
   - Never let an exception cross curl's C callbacks; catch it in the sink and re-throw afterwards.
   - Roll back uncommitted placeholders and registered contents on failure.
   - Parsing and NCZ logic stay pure in `core/SwitchFormats`, with tests.
   - It writes to system storage, so test changes on hardware with a small title first.
6. **FFmpeg:**
   - It comes from `scripts/build-ffmpeg.sh` (devkitPro 7.1 + `patches/`, pinned and checksummed),
     never from portlibs. The portlibs nvtegra H.264 hwaccel dereferences NULL on long-term references.
   - A crash on the Switch writes `sdmc:/atmosphere/crash_reports/*.log`. Resolve its `RommSwitch + 0x…`
     offsets with `aarch64-none-elf-addr2line -e RommSwitch.elf` from the *same* build.
7. **Streaming:**
   - A claimed session must always be ended with save-and-exit or a release. `StreamScreen`'s
     destructor saves.
   - Never send the RomM bearer token to the broker; its menu URL is authorized by the room token.
   - Only the stream's network thread touches its curl handle.
8. **Per-frame work:** the UI draws immediately each frame. Don't stat files or measure uncached text
   per card per frame; use `Downloads::has` and the `Gfx` caches.

## Verify
```bash
./build.sh test   # host unit tests: must pass
./build.sh        # RommSwitch.nro: no warnings
tools/streamprobe/run.sh --server <url> --seconds 45 --tap-at 35   # stream mode against a real server
```
- The stream probe starts a **real session** on the user's server; ask before running it. It ends the
  session without saving.
- If the probe dies, release the session it left: `DELETE /api/streaming/sessions/<platform>?save=false`
  with the token in `~/.config/rommswitch-probe/token`.
- Lessons the probe taught:
  - The WebSocket must force HTTP/1.1 (curl with HTTP/2 negotiates h2 and crashes on the raw upgrade).
  - Gamepad messages must use the slot from `AUTH_SUCCESS`; other indices are dropped.
- Test on hardware: copy the NRO to `sdmc:/switch/RommSwitch/` and launch it from hbmenu, as a title
  override.
- Use `nxlink` for logs: build with `DEFINES=-DDEBUG_NXLINK` and run `nxlink -s RommSwitch.nro`.
