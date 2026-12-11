# SA-MP Android Port — Developer Notes

Last updated: 2026-12-11

## 1. Project Goal & Constraints

- Standalone GTA: San Andreas Android port; launcher's `JOIN SERVER` must connect to an SA-MP/Open.MP server directly.
- No singleplayer flow in multiplayer mode: skip legal screens, logos, intro movies, frontend, and story scripts.
- Load the stock world, create the local CJ player at a safe fallback spawn, then apply the server's class spawn when RPC 128 arrives.
- Render remote players from server sync packets and send local player sync.
- Keep normal singleplayer startup and desktop builds unchanged.
- Android verification is through GitHub Actions and the user's device; this container has no Android runtime.
- Editing is authorized. Commit/push only when requested; version bumps and signed CI builds require explicit authorization.

## 2. Codebase Map & Key Findings

### Build / delivery

- Repo: `/root/gtasa-touch-controls` (GitHub `Morethy/gtasa-android-touch`).
- Branch: `samp-server-ci`.
- Working tree: `1.1.5`, `versionCode 28`, `PORT_VERSION "1.1.5-touch"` (diagnostic logging build).
- Delivered APK: `/sdcard/GTA-SA-Port-1.1.5-touch.apk`.
  - SHA-256: `bb084aa67e917956fed48620d10aab62eb2ac661b6e73096b0dffbdaa4c607d7`
  - CI run `48754400153`; signed APK verification passed in CI.
- Last 1.1.4 APK: `/sdcard/GTA-SA-Port-1.1.4-touch.apk`.
  - SHA-256: `94acc9a0f49a10f36d2e25d5daaa57100f528628a1a9155eb7409d6f82671cc5`
- CI: `.github/workflows/android.yml`; run `gh workflow run android.yml --ref samp-server-ci`.
  - `gh run download` needs `TMPDIR=/tmp/opencode/gh-tmp`.
- Secrets: `/tmp/opencode/gtasa-signing.env`, `/tmp/opencode/gtasa-release.keystore` (never commit).

### Startup / direct-join

- `port/android/app/src/main/cpp/main.c`: parses `launcher.conf` `mode=multiplayer`, exports `GTASA_PORT_MP`, `PORT_VERSION`.
- `port/linux/platform/osw_linux.cpp`
  - `PortMultiplayerMode()` reads `GTASA_PORT_MP` on every call.
  - `main()`: in MP mode `GS_START_UP` jumps straight to `GS_INIT_ONCE`; `GS_INIT_ONCE` skips the title fade and jumps to `GS_INIT_PLAYING_GAME`.
  - `GS_INIT_PLAYING_GAME`: `AudioEngine.StartLoadingTune(); InitialiseGame(); if (multiplayer) StartMultiplayerPlayer(); gGameState = GS_PLAYING_GAME;`
  - `StartMultiplayerPlayer()`: loads model 0 via `CStreaming::RequestSpecialModel`, calls `CPlayerPed::SetupPlayerPed(0)`, sets CJ state/HUD/camera, adds on-foot task, calls `CStreaming::LoadScene(spawn)`, then fades in.
  - `PortSampApplySpawn()`: validates the class spawn; zero/near-zero spawn returns 1 (fallback kept, sync starts), valid spawn teleports and loads scene.
- `src/Game/Core/Game.cpp`
  - `CGame::Initialise`: in MP, skips `CTheScripts::StartTestScript()` + `CTheScripts::Process()` and shows "Join server".
  - `CGame::ReInitGameObjectVariables`: same script skip.
- `src/Game/Audio/AudioEngineInit_overlay.cpp:247`: prints `Initialised SoundManager` early in process startup.
- `src/Game/win/GameState.h`: state values: `0 GS_START_UP`, `5 GS_INIT_ONCE`, `6 GS_INIT_FRONTEND`, `7 GS_FRONTEND`, `8 GS_INIT_PLAYING_GAME`, `9 GS_PLAYING_GAME`.

### Networking

- `port/network/samp_client.{h,cpp}`: blocking join probe used by the launcher test.
  - Sends `0.3.7-R2` join, waits for RPC 128/139.
  - Current bug: after sending join it gives up after only 5 seconds (`no join RPC`).
- `port/network/samp_session.{h,cpp}`:
  - Background join/session thread; handles open/auth/accept, sends client join, handles RPC 128/139, spawn, chat, remote player packet 207.
  - Gives up 20 seconds after join with `no init game`.
  - Packet 32/33 calls `finish("server closed the connection")`.
- `port/network/samp_protocol.h`, `samp_tables.*`: SA-MP RakNet transport, auth, protocol constants.
- Target reported by user: `195.18.10.190:5568`, name `poarthy`.

### Launcher / game activity

- `GateActivity.java`: `JOIN SERVER` validates host/port/name, saves settings, writes `mode=multiplayer`, test button calls `nativeTestServer`.
- `GameActivity.java`: auto-starts session when host is configured; renders status/chat.
- `LauncherSettings.java`: keys including `KEY_MULTIPLAYER = "multiplayer_session"`.

### Logging (1.1.5 diagnostic build)

- `port/debug_log.h`: header-only `PortLogInfo/Warn/Error/Hex`, monotonic timestamp + tid + tag; one `write(STDERR_FILENO)` per line plus `__android_log_print` tag `gtasa-port`.
- `main.c`: boot-stage logs (paths, env, launcher.conf values, chdir, entry/exit) and `nativeLog` JNI.
- `osw_linux.cpp`: crash handler logs signal name/code, fault/pc, `dladdr` module base + offset, x0–x30/sp/pc/pstate, `/proc/self/maps`, `_Unwind_Backtrace` frames; startup/state-machine/`StartMultiplayerPlayer`/spawn/remote-ped checkpoints.
- `samp_session.cpp` / `samp_client.cpp`: full handshake, packet/RPC/ACK/chat/spawn/timeout logging; unknown RPCs logged once.
- `multiplayer_jni.cpp` / `samp_jni.cpp`: JNI lifecycle, session start/stop, test result logging.
- Java: `GameActivity`/`GateActivity` log lifecycle, statuses, events and uncaught exceptions (`TAG GTASAPort`); forwarded to native `port.log` through `nativeLog`.
- `port.log` remains in the game folder (fallback: `/storage/emulated/0/GTA-SA/port.log`); logcat also has `gtasa-port`, `gtasa-launcher`.

## 3. Bugs, Root Causes & Dead Ends

### Confirmed: launcher test timeout is too short

- Launcher test error: `Could not join. no join RPC`.
- Python probe against the real server succeeds:
  - `SAMPRakNet=/tmp/opencode/openmp-src/lib/RakNet/SAMPRakNet.cpp python3 tools/samp_probe.py 195.18.10.190 5568`
  - Receives open/auth/accept, then ~438 reliable packets, then RPC 139 and prints `JOIN_OK 139`.
- Cause: `samp_client.cpp:147` aborts 5 seconds after sending the join. The server's init flood takes longer than that.
- Dead end: server/protocol incompatibility. The server accepts our SA-MP 0.3.7-R2 join and sends RPC 139.

### Confirmed: 1.1.4 crashes on startup

- `port.log` shows repeated:
  - `*** CRASH: signal 11 code 1 fault 0x52 pc 0x...d4c state 8 frame 0`
- `state 8` is `GS_INIT_PLAYING_GAME`; crash happens before the first state trace / first frame.
- Crash PC low 12 bits are consistently `0xd4c`; fault address is `0x52`.
- Symbolizing the extracted `libmain.so` (from the APK) leaves two instructions that read `[reg,#0x52]` at an address ending in `0xd4c`:
  - `CEntity::RegisterReference(CEntity**)` at `0x4cad4c`: `ldrb w8, [x0,#0x52]` (null `this`).
  - `CCarCtrl::SwitchBetweenPhysicsAndGhost(CVehicle*)` at `0x3d2d4c`: `ldrb w8, [x19,#0x52]` (null vehicle).
- `CEntity::RegisterReference` is the stronger candidate because it is called during entity setup; the crash is in the direct-join `GS_INIT_PLAYING_GAME` path.
- 1.1.3 did not have `PortMultiplayerMode()` or the direct jump to `GS_INIT_PLAYING_GAME` / `StartMultiplayerPlayer()`; its logs reached state 9 and loaded a save.
- Suspicious new call: `CStreaming::LoadScene(spawn)` inside `StartMultiplayerPlayer()` while still in state 8, before `gGameState = GS_PLAYING_GAME`. `CGame::Initialise` also normally creates the player inside `StartTestScript` before `Init3`; direct mode skips that and creates the player only after `InitialiseGame()` returns.
- No usable Android backtrace: `port/android/platform/android_compat.c` provides empty stubs for `backtrace()`/`backtrace_symbols_fd()`, and the crash handler logs `base 0x0`.

### Confirmed: game session reports “server closed”

- User sees the game leave after a few seconds with `server closed`.
- `samp_session.cpp:681` maps reliable packet IDs 32/33 to `server closed the connection`.
- Not yet proven whether the server itself disconnects this client, or whether the crash handler / activity restart produces the message; the 1.1.4 startup crash must be fixed first.
- The Python probe receives no 32/33 from the same server, so the server is not universally closing SA-MP joins.

### Dead ends / ruled out

- Server rejects all SA-MP clients: false; Python probe reaches RPC 139.
- Zero-spawn rejection blocks sync: already handled by `PortSampApplySpawn` returning 1 for zero/near-zero positions.
- `CStreaming::LoadScene` deleting remote players: false; it only deletes building/object/dummy RW objects.
- `CTheScripts::Process` running in MP is harmless; no active scripts.
- APK install/signature problems: ruled out; 1.1.4 installed and launched.

## 4. Changes Made

- Direct-join mode implemented and committed:
  - `8064ee2bb Launcher: join the server directly, 1.1.4`
  - `7368f594f Android: include World.h for the direct-join player`
- Startup bypasses menu/movies/frontend in MP.
- Local player creation, HUD/money/wanted reset, camera, on-foot task, fallback spawn, scene load, fade-in.
- Story script start/process skipped in MP.
- Launcher simplified to a `JOIN SERVER` flow; `mode=multiplayer` written to `launcher.conf`.
- `GameActivity` auto-starts the session when a host is configured.
- Session status/event strings added (`Joining`, `Connected. Authenticating...`, `Joined server as player N.`).
- Spawn validation: invalid/zero class spawn keeps the fallback but marks spawn handled so sync starts; valid spawn teleports and loads the scene.
- 1.1.4 built in CI; first run failed on missing `World.h`, fixed; second run succeeded; APK delivered and signature-verified.
- Local unit tests and fake-server harness pass.
- Diagnostic logging implemented and delivered as 1.1.5: shared logger, crash-handler symbolization/registers/unwind, startup and state checkpoints, packet-level network logs, JNI/Java lifecycle logs; version bumped to `1.1.5` / `versionCode 28`.
- First CI run of 1.1.5 failed: `osw_linux.cpp` is built as `gnu++98`, so the new `std::chrono`/lambda timing did not compile; replaced with `clock_gettime(CLOCK_MONOTONIC)` helpers. Second run (`48754400153`) succeeded.
- `port/network/CMakeLists.txt`, the Android CMake and the CI test build carry the `port/` include path for `debug_log.h`.

## 5. Current Status & Next Steps

### Status

- Direct-join client builds and installs, but 1.1.4 crashes in `GS_INIT_PLAYING_GAME` before joining.
- Launcher join test times out too early; real server's join init flood is longer than 5 seconds.
- Game-session “server closed” still unresolved; likely separate from the launcher timeout.
- 1.1.5 logging build is built, signed, downloaded and copied to `/sdcard/GTA-SA-Port-1.1.5-touch.apk`; awaiting a device run and the returned `port.log`.

### Log capture steps (1.1.5)

1. Install `GTA-SA-Port-1.1.5-touch.apk` from CI.
2. Clear the old log: `: > /sdcard/GTASA.z2p/port.log` (or delete `port.log` in the game folder).
3. Optional device-side logcat clear: `adb logcat -c` (if adb is available).
4. Launch the app, use `TEST SERVER`, then `JOIN SERVER`, and let it crash or show `server closed`.
5. Send the game folder's `port.log` (launcher has “Copy log”) and, if available, `adb logcat -d -s gtasa-port gtasa-launcher GTASAPort`.
6. Keep the whole `port.log`: the crash handler now writes registers, module offsets and `/proc/self/maps`.

### Immediate next actions

1. Install 1.1.5 and reproduce the crash/`server closed` on `195.18.10.190:5568`.
2. Collect `port.log` + logcat as described above.
3. Fix the startup crash using the crashing PC/module offset and the last checkpoint line.
4. Fix the join timeout.
   - Raise `samp_client` join wait from 5 s to at least 20–30 s (or until RPC 139), matching the session.
   - Better: keep ACKing and wait for RPC 139 without a short post-join cutoff.
5. Rebuild through CI, retest, and keep this file updated with every new finding and code change.
