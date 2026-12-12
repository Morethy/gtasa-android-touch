# SA-MP Android Port — Developer Notes

Last updated: 2026-12-12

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
- Branch: `samp-server-ci`; 1.1.14 build commit `5978e8e22`; 1.1.13 build head `367fa92ef`; both pushed to origin.
- Working tree: `1.1.14`, `versionCode 37`, `PORT_VERSION "1.1.14-touch"`; commit `5978e8e22` adds remote-player and remote-vehicle streaming on top of the 1.1.13 death-flow, SAMP asset, and collision-pool fixes. Built by CI `48931970183` and staged for installation. The 1.1.12 APK crashed before gameplay, so no 1.1.12 death-flow or SAMP test result exists.
- Latest APK: `/sdcard/Download/GTA-SA-Port-1.1.14-touch.apk` (also downloaded from CI artifact `gtasa-android-apk`).
  - SHA-256: `7278532ab115983daa3d291db7897bf3c1e0d29257916695e0c2b7d70704fdcd`; 12,349,373 bytes.
  - CI run `48931970183` succeeded (1m57s); protocol test `48931948676` succeeded; V2 signer `CN=GTA SA Port Touch, O=Morethy, C=US`, certificate SHA-256 `ceef78e52d8532c6be6d0d782af3780978faef6f9119f0aedffea49c45c41587`.
  - Verified the APK contains `1.1.14-touch`, `libSDL2.so`, `libmain.so`, `libsampnet.so`, `classes.dex`, and the manifest; `libmain.so` contains `SAMP\SAMP.IDE`, `SAMP\SAMP.IMG`, `SAMP\SAMPCOL.IMG`, and `SAMP\SAMP.IPL`.
  - Not device-tested yet. Device test must check remote players/vehicles in a populated area; the holding room streams no RPC 32/164 packets.
- Previous 1.1.13 APK: `/sdcard/Download/GTA-SA-Port-1.1.13-touch.apk`, SHA-256 `b96495b2f8e446e270b25f9dcecb89abb0530caf07b4a3f8230e0419a10b48b6`, 12,332,993 bytes, CI `48920100172`; built the death-flow, optional SAMP asset, and collision-pool fixes.
  - The extracted user-supplied `SAMP` folder was copied to `/sdcard/GTASA.z2p/SAMP` (50 MB); it remains outside the APK.
  - Automated install from the proot-distro shell (`pm install -r`; uid 0 inside proot is not Android root) failed under MIUI XSpace: `SecurityException: You either need MANAGE_USERS or CREATE_USERS permission to: query users`. Install from the Android UI or the Termux host, not from proot.
- Previous 1.1.12 APK: `/sdcard/Download/GTA-SA-Port-1.1.12-touch.apk`, SHA-256 `abe6dbb256cb792c98b6d652f13b6a5c73c57e4c12f2de7e4efb3eae6af4c0fa`, CI `48918249493`; crashed in `CColModel::CColModel` during initial collision load.
- Last device-delivered APK: `/sdcard/GTA-SA-Port-1.1.11-touch.apk`.
  - SHA-256: `5273a23e2601b7e948af86800a79a920380d9b426ca95d18c6d25421fac69219`
  - CI run `48910876378`; 12,332,989 bytes; V2 signer `CN=GTA SA Port Touch, O=Morethy, C=US`; protocol test `48909549030` passed; local protocol unit test `UNIT_OK`.
  - Verified the APK contains `1.1.11-touch`, `libmain.so`, `libsampnet.so`, and the manifest.
- Previous 1.1.10 APK: `/sdcard/GTA-SA-Port-1.1.10-touch.apk`, SHA-256 `13599e871f627d9e8971180e24405b838fb9daa4583a62890110b76f7eeada6e`, CI `48802645697`.
- Previous 1.1.9 APK: `/sdcard/GTA-SA-Port-1.1.9-touch.apk`, SHA-256 `d823b198380f714fc5075f23f3a6614c645cc27438764d936c4ea4ba5468f622`, CI `48785757250`.
- Previous 1.1.8 APK: `/sdcard/GTA-SA-Port-1.1.8-touch.apk`, SHA-256 `b7d397d85f75659fca28177297e86de7d944a3c72ef0239f06641755cdb1cab6`, CI `48780477196`.
- Superseded 1.1.6 build (CI `48760088562`): the first RPC 130 implementation could overwrite the denial status with `cannot send ack` after `finish()` closed the socket. 1.1.7 returns from the session loop as soon as the denial closes it.
- Previous 1.1.5 diagnostic APK: `/sdcard/GTA-SA-Port-1.1.5-touch.apk`.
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
  - `PortSampApplySpawn()`: validates the class spawn; zero/near-zero spawn returns 1 (fallback kept, sync starts), valid spawn revives a dead ped through `CGameLogic::RestorePlayerStuffDuringResurrection` when needed, then teleports and loads the scene.
- `src/Game/Core/Game.cpp`
  - `CGame::Initialise`: in MP, skips `CTheScripts::StartTestScript()` + `CTheScripts::Process()` and shows "Join server".
  - `CGame::ReInitGameObjectVariables`: same script skip.
- `src/Game/Audio/AudioEngineInit_overlay.cpp:247`: prints `Initialised SoundManager` early in process startup.
- `src/Game/win/GameState.h`: state values: `0 GS_START_UP`, `5 GS_INIT_ONCE`, `6 GS_INIT_FRONTEND`, `7 GS_FRONTEND`, `8 GS_INIT_PLAYING_GAME`, `9 GS_PLAYING_GAME`.

### Networking

- `port/network/samp_client.{h,cpp}`: blocking join probe used by the launcher test.
  - Sends `0.3.7-R2` join, waits for RPC 128/139, and now decodes RPC 130 denial reasons.
  - The separate 5 s post-join cutoff was removed; the caller's full 30 s timeout applies.
- `port/network/samp_session.{h,cpp}`:
  - Background join/session thread; handles open/auth/accept, sends client join, handles RPC 128/139, spawn, chat, remote player packet 207.
  - Gives up 20 seconds after join with `no init game`.
  - RPC 130 is decoded as the server's connection-denial reason before packet 32/33 closes the socket.
  - Packet 32/33 calls `finish("server closed the connection")`.
  - `notify_death(reason, killer)` queues the SA-MP `RPC_Death` (53, body `u8 reason + u16 killer`); `set_player_state()` with `state.valid=false` stops on-foot sync. The notification is sent once per death and reset by a new spawn or an alive state.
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

### Confirmed: startup crash is a null player in the camera update

- 1.1.5 `port.log` fully symbolized the 1.1.4 crash:
  - `*** CRASH: signal 11 (SEGV_MAPERR) code 1 fault 0x52 pc 0x762710eb5c state 8 frame 0`
  - module base `0x7626c42000`; PC offset `0x4ccb5c` = `CEntity::RegisterReference(CEntity**)`
  - caller `CCamera::UpdateTargetEntity()+0x1a8`, then `CCamera::Process`, `CGame::Initialise`, `InitialiseGame`, `gtasa_main`
  - `x0=0`, fault `0x52`, instruction `ldrb w8, [x0,#0x52]` = null `this`
- Root cause: MP mode skips `CTheScripts::StartTestScript()`, so no player exists when `CGame::Initialise` calls `TheCamera.Process()`. `UpdateTargetEntity` registers `FindPlayerPed()` with `REGREF`, and that null reach is the crash.
- `StartMultiplayerPlayer()` never ran in 1.1.4/1.1.5 because `InitialiseGame()` crashed before returning.
- Fix applied: `CGame::Initialise` and `CGame::ReInitGameObjectVariables` now run `TheCamera.Process()` only when `!PortMultiplayerMode()`. The player is created by `StartMultiplayerPlayer()` after `InitialiseGame()` and the camera processes on subsequent game frames.

### Confirmed: class skin 4 crashed on a null ped model

- 1.1.8 device run: registration/login dialogs were answered, then RPC 68 arrived with `skin=4`.
- The world-state log showed `skin=4`; the next frame crashed with `signal 11 (SEGV_MAPERR) fault 0xe`.
- Backtrace: `CBaseModelInfo::GetTexDictionary()` (`BaseModelInfo.h:168`) inlined in `CStreaming::RequestModel` (`streaming.cpp:808`), called by `EnsurePedModelLoaded` (`osw_linux.cpp:2075`), called by `ApplyLocalSkin` (`osw_linux.cpp:2104`).
- Root cause: SA-MP skin 4 is the special model `bbthin`, not ped ID 4. `peds.ide` has no ID 4, so `CModelInfo::GetModelInfo(4)` is null and `RequestModel(4)` dereferences it.
- `RequestSpecialModel(index, ...)` also assumes `GetModelInfo(index)` is non-null, so it cannot be called directly with ID 4.
- Fix in 1.1.9: map special SA-MP skins (`truth`, `maccer`, `bbthin`, etc.) to `MODEL_SPECIAL01` and load them with `RequestSpecialChar`; guard every normal ped request with `CModelInfo::GetModelInfo` plus `GetModelType() == MI_TYPE_PED`; fall back to `MODEL_MALE01` when a model is missing.
- The special models and TXDs exist in `gta3.img` (`bbthin.dff`/`bbthin.txd` and the other special skins), so the special-slot path has assets to load.

### Confirmed: RPC 130 is a server connection denial

- 1.1.5 session log order after the ClientJoin:
  - `rx packet id=0x06 size=5` (`ID_INTERNAL_PING`)
  - `rx packet id=0x29 size=1` (41, `ID_RECEIVED_STATIC_DATA`)
  - `rx packet id=0x17 size=1` (23, `ID_DETECT_LOST_CONNECTIONS`)
  - `rx rpc #1 id=130 bits=8 bytes=4` -> previously `unhandled RPC id=130`
  - `rx packet id=0x20 size=1` (32, `ID_DISCONNECTION_NOTIFICATION`)
  - `server closed the connection (packet id=32)`
- open.mp sends RPC 130 only when `OnPeerConnect` returns a non-success result: one byte is the `NewConnectionResult` reason (`1` version mismatch, `2` bad name, `3` bad mod, `4` no player slot).
- Therefore packet 32 is the server completing a deliberate denial, not an independent transport timeout or activity restart.
- 1.1.7 decodes and logs the reason in both `samp_session` and the launcher `samp_client`, and logs the join token/challenge (`protocol=4057`).
- To identify the exact reason, run `TEST SERVER` or `JOIN SERVER` with 1.1.7 and read the new `server denied connection: reason=N (...)` line.

### Confirmed: game session reports “server closed”

- User sees the game leave after a few seconds with `server closed`.
- The 1.1.5 log proves the server deliberately denied the join with RPC 130 (reason byte still to be decoded), then sent packet 32.
- This is separate from the startup crash: the session thread received the denial while `InitialiseGame()` was crashing on the null player.
- The Python probe reaches RPC 139 against the same server, so the server is not universally closing SA-MP joins; compare the 1.1.7 denial reason with the probe.

### Confirmed: 1.1.9 spawn is the server's intro holding position

- The 1.1.9 device log is `/sdcard/GTASA.z2p/port.log` (9,647 lines, 2026-12-11). It reaches `spawned:147`, and skin 4 maps to model 290 without crashing.
- Sequence after login: RPC 68 class spawn `1958.33 1343.12 15.36`, then RPC 156 interior `10`, RPC 15 `controllable 0`, and world position `1437.29 -1069.03 84.70`; at `53400.678` the server moves the player to `1437.29 -1069.03 -64.93`.
- No stock geometry exists at that position; `CWorld::RemoveFallenPeds` recovered the player to `1439.75 -1042.29 23.83` while interior 10 persisted, so the map and radar stayed culled.
- The server sent `Start the game by completing newbie quests. Use the command: /quest` (and later `Baraye shoru kardane marahe quest : /quest`). The log contains no chat sent by the user, so `/quest` was never tried.
- 645 RPC 44 `CreateObject` calls arrived in this session: 10 pre-login at `53376.418`, more during `53378-53379`, heavy bursts at `53395-53398`, and the last two at `53401.202`/`53403.699`. The client logs only `unhandled RPC id=44` once and ignores every object.
- A second 1.1.9 run in the same log (14,172 lines) sent `/quest` as player 305 at `57366.208`; the server echoed the chat but sent no `controllable 1`, no new position/interior, and no dialog. Client sync stayed at the class spawn `1958.33 1343.12 15.37` (`sync #100` at `57374.815`) instead of the server's holding position `1437.29 -1069.03`.
- Cause: duplicate RPC 68/128 requeued the class spawn after RPC 12, and `PortMultiplayerFrame` applied a pending spawn after world updates, so the class spawn overrode the server's holding position. The server did not send the later `-64.93` position in this run.
- Fix in 1.1.10: `Session::queue_spawn_locked` ignores an identical spawn replayed within 3 seconds after it was applied, and `PortMultiplayerFrame` now applies a pending spawn before world updates so a newer server world position wins. Host protocol unit test: `UNIT_OK`.
- The packet log does not record RPC 44 payloads, so object positions are not available from this log. A host probe did capture 196 pre-login objects (model IDs in the stock range, spread across the map); none were within 600 units of the spawn holding position. Post-login object payloads still need capture.
- RPC 105/134 in the host probe were login/HUD textdraws (`ALPHA`, `MOBILE`, `LD_BEAT` icons, and clock textdraw 168, e.g. `11/12/2026_17:26:34`, updated every second). All captured textdraws had `selectable=0`; there is no evidence of a clickable textdraw UI.

### Confirmed: the missing SAMP assets explain the void holding room

- User-provided `/sdcard/Download/AGSAL Installer.exe` is a 509,158,990-byte NSIS-3 Unicode installer. It contains `TheGame.ag` (505,831,343 bytes), a 7z archive with the full game plus the `AGSAL` launcher and a `SAMP` folder. Local Linux `7z` extraction was sufficient; the installer was not uploaded.
- `Launcher.exe` is a packed 2021 PE32 Win32 launcher for the ArSaCiA server; `samp.dll` is stock SA-MP 0.3.7. The launcher is not an Android death-flow reference, but its `SAMP` asset set is the useful reference.
- Extracted files: `/tmp/opencode/agsal/TheGame.ag`, and `/tmp/opencode/agsal/samp/SAMP/{SAMP.ide,SAMP.img,SAMPCOL.img,SAMP.ipl,samaps.txd,blanktex.txd,custom.img,CUSTOM.ide}`.
- `SAMP.ide` defines 1,447 SA-MP models, including IDs `19624` (`Case1`), `19940` (`MKShelf3`), the reserved object ranges `11682-12799` and `18631-19999`, animated objects `19901/19902`, and replacement cop ped skins `300-311`. The custom object IDs and ranges are absent from the stock IDE files; `300-311` intentionally replace the stock cop IDs. `NUM_MODEL_INFOS` is 20,000, so the highest SAMP ID fits.
- `SAMP.img` is a 1,673-entry VER2 archive with the matching DFF/TXD files; `SAMPCOL.img` contains one `AllSAMPCOLs.col`; `SAMP.ipl` adds two object instances and cull zones.
- The port had no SAMP asset support: `/sdcard/GTASA.z2p` has no `SAMP` folder, `CStreaming::InitImageList` adds only `gta3.img`/`gta_int.img` (and desktop modloader), and `CFileLoader::LoadLevel` reads only stock data files. Models `19624`/`19940` therefore had no model info, DFF or COL, which explains the void holding room and `HasColModel()` rejection.
- Fix: optional multiplayer-only loading of `SAMP/SAMP.IMG` and `SAMP/SAMPCOL.IMG` in `CStreaming::InitImageList`; `SAMP/SAMP.IDE` is loaded before `CStreaming::Init`, after the stock IDEs; `SAMP/SAMP.IPL` is loaded after the stock IPLs. `LoadCdDirectory` registers `AllSAMPCOLs.col`, so `CColStore::LoadAllCollision` can load the custom collisions. Assets remain user-supplied and are not bundled in the APK.
- The stock IDE load has 14,045 `objs` entries and 276 peds, so the old `NUM_ATOMIC_MODEL_INFOS` 14,000 was already undersized; SAMP.ide adds 1,433 atomic objects and 12 peds. The port now uses `NUM_ATOMIC_MODEL_INFOS 16000` and `NUM_PED_MODEL_INFOS 300` to avoid overrunning the non-bounds-checked `CStore` arrays.

### Confirmed: death keeps on-foot sync alive and never sends RPC 53

- SA-MP reference `/tmp/opencode/samp-research/src/samp/net/localplayer.cpp` handles death in `CLocalPlayer::Process` around lines 103-128:
  - when `ACTION_DEATH` or `IsDead()` and not already wasted: spectate off, reset actions, controllable on, extinguish fire, `SetHealth(0)`, `SetDead()`, `SendWastedNotification()`, `m_bIsActive=false`, `m_bIsWasted=true`, then return without sending on-foot sync.
  - `SendWastedNotification()` (line 683) sends `RPC_Death` 53; open.mp defines the body as `uint8 Reason` and `uint16 KillerID` (`Shared/NetCode/core.hpp`).
- Our client did the opposite: `PortLocalPlayerSnapshot` always returned the ped, `multiplayer_jni.cpp` always set `state.valid=true`, and the session kept sending sync every 100 ms with `health=0`. No RPC 53 was sent.
- This exactly matches the 04:37 log: health falls `100 -> 93 -> 41 -> 0`, sync continues `state_valid=1`, then the server sends the RPC 61 anti-cheat dialog and packet 32 closes the session. The server sees a live, controllable player moving after health reached 0, so `FlyHack (onfoot)` is the expected anti-cheat response even if the camera is just the death view.
- The port skips `CGameLogic::Update` in multiplayer, so `CPlayerInfo::KillPlayer()` is never called and `PlayerState` stays `PLAYERSTATE_PLAYING`; only the ped engine state goes to `PED_DIE`/`PED_DEAD`. SA-MP's `CGame::Process` does call `CGameLogic::Update`, but its local-player death handler sets wasted/active flags before that.
- The engine death camera is not itself the anti-cheat trigger; real SA-MP also shows a wasted/death view. The missing protocol transition and the continued sync are the defect.
- Fix committed as `bb2c2618a`: exported `PortLocalPlayerIsDead`/`PortLocalPlayerDeathReason`, JNI sets `valid=false` and queues `notify_death`, the session sends RPC 53 once and skips sync, and `PortSampApplySpawn` revives the dead ped with `RestorePlayerStuffDuringResurrection` when the server respawns. It resets `PlayerState`, `CGameLogic::GameState`, and controls. Host protocol unit test: `UNIT_OK`.

### Confirmed: dialog response order and new-account path

- `SampDialogView` maps visible `button2` to `response=0` and visible `button1` to `response=1`; input text is only sent for `response=1`. In SA-MP terms, `response=1` is button1 (Login/Next), `response=0` is button2 (Cancel/Skip). The 1.1.9 log's `RPC 62 response=1 text=11` is the positive Login button.
- Host probe against `svr.alphasamp.ir:7777` decoded the live registration flow: `Register` (password) -> `Referral system` (Skip) -> `Gender` -> `Verify Number` (phone) -> SMS code. New accounts cannot be completed without an SMS-capable phone; the user's existing verified account is needed to capture post-login RPC 44 payloads.

### Dead ends / ruled out

- Server rejects all SA-MP clients: false; Python probe reaches RPC 139.
- Zero-spawn rejection blocks sync: already handled by `PortSampApplySpawn` returning 1 for zero/near-zero positions.
- `CStreaming::LoadScene` deleting remote players: false; it only deletes building/object/dummy RW objects.
- `CTheScripts::Process` running in MP is harmless; no active scripts.
- Pre-login RPC 44 objects are the spawn room: false in the host probe; its 196 pre-login objects are map-wide and none are near the holding position. Post-login objects are still unverified.
- `CPopulation::ManageAllPopulation` spawning the police: false; it manages only existing population entities/dummies and does not create peds. The source of the police/offline world remains unproven.
- Clickable textdraw UI blocks the intro: false for the captured textdraws; all were `selectable=0`.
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
- 1.1.7 built: CI run `48763352226` succeeded; protocol test `48763325224` succeeded; APK delivered and signature-verified locally.
- 1.1.8 built and delivered: CI `48780477196` succeeded, protocol test `48780448673` succeeded. APK `/sdcard/GTA-SA-Port-1.1.8-touch.apk`, SHA-256 `b7d397d85f75659fca28177297e86de7d944a3c72ef0239f06641755cdb1cab6`, 12,316,605 bytes, V2 signer `CN=GTA SA Port Touch, O=Morethy, C=US` (`ceef78e5...c41587`).
  - `samp_protocol`: RakNet Huffman table/tree plus `read_compressed_str`/`write_compressed_str`, `read_dynstr8`/`write_dynstr8`; round-trip tests pass.
  - `samp_session`: handles RPC 61 dialog (incl. compressed body), queues RPC 62 responses, retries RequestClass, and decodes RPC 12/14/15/18/19/20/29/66/68/72/94/103/128/129/133/137/138/152/153/156.
  - `samp_game_bridge`/JNI: `SampWorldState` plus skin, position, heading, health, armour, interior, time, weather, controllable, money, wanted; remote peds take their server skin.
  - `osw_linux`: `ApplyLocalSkin` clears the CJ skin texture for non-zero skins; `CEntryExitManager::DisableAllEntryExits(true)` in MP; spawn weapons applied.
  - `Game.cpp`: MP skips scripts, population, car generators, entry exits, garages, gang wars, wanted decay, conversations and random traffic.
  - Java: `SampChatView` (outlined, 10 lines, 10 s fade), hidden `EditText` chat input, `SampDialogView` overlay, dialog polling and RPC 62 submission; `adjustResize` for the keyboard.
  - Live host probe against `svr.alphasamp.ir:7777` decoded the real RPC 61 login dialog: `id=2 style=1 title={ed974c}Register buttons=Next/Cancel body=372 bytes` (body is the Persian registration prompt). The client queued and sent RPC 62 (`response=0`), and the server closed the session, as expected for a cancelled registration. This confirms the Huffman decoder, dialog layout and RPC 62 path against a real server.
  - Version `1.1.8` / `versionCode 31`; host tests pass; built and signature-verified.
- 1.1.9 built and delivered: commit `afaa3c4ba`; CI `48785757250` succeeded. APK `/sdcard/GTA-SA-Port-1.1.9-touch.apk`, SHA-256 `d823b198380f714fc5075f23f3a6614c645cc27438764d936c4ea4ba5468f622`, 12,316,605 bytes, V2 signer `CN=GTA SA Port Touch, O=Morethy, C=US` (`ceef78e5...c41587`). It maps SA-MP special skin IDs to the engine's ten `MODEL_SPECIAL01` slots via `CStreaming::RequestSpecialChar`, validates `CModelInfo::GetModelInfo`/`MI_TYPE_PED` before requesting a ped model, and falls back to `MODEL_MALE01` instead of dereferencing a null model info. Local protocol unit test: `UNIT_OK`.
- 1.1.11 built and delivered: commits `37aa48c3e`, `e97373901`, `40ddc1521`; CI `48910876378` succeeded. APK `/sdcard/GTA-SA-Port-1.1.11-touch.apk`, SHA-256 `5273a23e2601b7e948af86800a79a920380d9b426ca95d18c6d25421fac69219`, 12,332,989 bytes, V2 signer `CN=GTA SA Port Touch, O=Morethy, C=US`.
- Death-flow fix committed `bb2c2618a` (`Android: send the SA-MP death notification and stop sync while dead`):
  - `port/linux/platform/osw_linux.cpp`: `PortLocalPlayerIsDead` and `PortLocalPlayerDeathReason`; dead-player revival through `CGameLogic::RestorePlayerStuffDuringResurrection` on a server spawn; `PlayerState`/`GameState`/controls reset.
  - `port/android/app/src/main/cpp/multiplayer_jni.cpp`: dead snapshot sets `state.valid=false` and queues RPC 53 instead of sending health-0 sync.
  - `port/network/samp_session.{h,cpp}`: one-shot death queue, RPC 53 body `u8 reason + u16 killer`, sync suppression while dead, reset on alive spawn. Host protocol unit test `UNIT_OK`.
  - First Android build `48909580356` failed: `osw_linux.cpp` instantiated `CPool<CObject, CCutsceneObject>` via `CPools::GetObjectPool().IsValidPtr()` while `CCutsceneObject` was only forward-declared. Including `Objects/CutsceneObject.h` fixed it; CI `48910187483` then succeeded.
  - The first 1.1.11 APK still logged `1.1.10-touch`; `main.c`'s `PORT_VERSION` was bumped and the final build `48910876378` was re-downloaded and verified.
- 1.1.7 changes:
  - `src/Game/Core/Game.cpp`: skip `TheCamera.Process()` in MP in `CGame::Initialise` and `CGame::ReInitGameObjectVariables`, fixing the null-player crash.
  - `samp_session.cpp`: handle RPC 130, log the denial reason and join token/challenge; return from the session loop immediately after `finish()` closes the socket, so the denial status is not replaced by `cannot send ack`.
  - `samp_client.cpp`: remove the separate 5 s post-join cutoff (use the full 30 s timeout), handle RPC 130, log the join token/challenge.
  - Version `1.1.7` / `versionCode 30`.

## 5. Current Status & Next Steps

### Status

- 1.1.5 diagnostic logging is delivered and the returned `port.log` proved two things: the startup crash is a null-player camera update, and the server denies the join with RPC 130 before packet 32.
- 1.1.7 is delivered; the device log showed session 0 joined and spawned (skin 170), and session 1 received the alphasamp login dialog (RPC 61) but was kicked because the client could not answer it.
- 1.1.8 reached the alphasamp registration/login flow on the device, then crashed after RPC 68 spawn with class skin `4` (`bbthin`); the crash was a null `CModelInfo::GetModelInfo(4)` in `CStreaming::RequestModel`.
- 1.1.9 fixes that path: SA-MP special skins are loaded into `MODEL_SPECIAL01` through `CStreaming::RequestSpecialChar`, and all ped-model requests now check for a valid `MI_TYPE_PED` model info and fall back to `MODEL_MALE01`.
- 1.1.9 was run on the device (`/sdcard/GTASA.z2p/port.log`, 9,647 lines): spawn reaches `spawned:147`, skin 4 logs `local skin: model 290 applied for skin 4`, and the later server skin 79 logs `local skin: model 79 applied for skin 79`. No crash.
- A second 1.1.9 run with `/quest` (same log, 14,172 lines) reaches `spawned:305`; `/quest` is sent and echoed, but controls stay 0 and the client remains at the class spawn because a duplicate spawn overrides the server's holding position.
- 1.1.10 was device-tested: the spawn-order fix preserves the holding position at `1437,-1069`, but the holding room is void because 645 RPC 44 objects are ignored; 1.1.11 adds object support.
- In the first 1.1.9 run the remaining symptom was the server's intro state: interior 10, `controllable 0`, and position `1437.29 -1069.03 -64.93`; the server asks for `/quest`. The player fell, `RemoveFallenPeds` recovered them at `1439.75 -1042.29 23.83`, and the world/radar stayed culled.
- In 1.1.9/1.1.10 the client ignored 645 RPC 44 `CreateObject` calls in that session. 1.1.11 object support ran on the device but the holding room still looked empty; `remote objects: cleared 84` shows only part of the object set became active. Near-room models `19624`/`19940` are SA-MP custom objects, not stock models; AGSAL's `SAMP.ide`, `SAMP.img` and `SAMPCOL.img` define their models and collision. The port was not loading those assets, which is the likely root cause of the empty room and `HasColModel()` rejection.
- 1.1.11 built and delivered: RPC 44/45/46/47 object state and object creation/streaming/destruction are implemented, and remote NPCs now have their speech entity reinitialized and disabled after creation and after a skin change. The object-capable 1.1.11 code did run on the device (first build with the stale `1.1.10-touch` string); the holding room was still void.
  - `RemoteObject` keeps the server object ID, model, position, rotation, draw distance, camera-collision flag, attachment data, and material count. RPC 84 material packets are consumed but not applied visually.
  - RPC 44 positions/rotations are three raw floats, not compressed vectors; this was verified against both `samp-research` `ScrCreateObject` and open.mp `CreateObject`, and the parser was corrected before building.
  - Objects are `CObject::Create(model, false)` with `ObjectCreatedBy=MISSION_OBJECT`, then positioned, oriented (degrees to radians), `UpdateRwMatrix`/`UpdateRwFrame`, and `CWorld::Add`. RPC 45/46 move/rotate existing engine objects; RPC 47 removes them.
  - The port keeps at most 280 remote objects (the engine pool is 350), nearest first within 350 m of the local player/spawn, and requests models with priority within 60 m. Existing objects re-request an unloaded model so a scene load cannot leave them invisible.
  - `ConfigureRemotePedVoice` calls `Terminate`, `Initialise(ped)`, and `DisablePedSpeech(1)`; this both fixes a stale CJ voice and silences server NPCs whose voice data is not client-authoritative.
- `2026-12-12` device evidence needs a build-identity caveat: `/sdcard/GTASA.z2p/port.log` starts with `GTA SA Port 1.1.10-touch, 2026-12-12 04:37:16`, but it also contains `remote objects: cleared 84` and the user reports installing 1.1.11. That is consistent with the first 1.1.11 APK (`48910187483`) whose `PORT_VERSION` was still `1.1.10-touch`; the final APK (`48910876378`) has the correct `1.1.11-touch` string. A fresh log is required to prove which 1.1.11 build ran. The four screenshots are at `04:39:08`, `04:39:19`, `04:39:42`, and `04:39:57`.
  - `Screenshot_2026-12-12-04-39-08-102` and `...-04-39-19-619`: singleplayer HUD is still visible (money, clock, radar), CJ stands in a Los Santos street, three police officers are present, and the multiplayer touch overlay shows `MP: PLAYER 4`. This is the "offline world and server at the same time" report, not a holding-room view.
  - `Screenshot_2026-12-12-04-39-42-598` and `...-04-39-57-131`: the Anti-Cheat dialog reports `Cheat Code: FlyHack (onfoot) (7-4)`, ping `53ms`, disconnect at `04:39:40`, and `server closed the connection`.
  - Log sequence for that run: fallback spawn `2490,-1663,13`; class spawn `1958.33,1343.12,15.36`; server holding state `1437.29,-1069.03,84.70`, interior `10`, `controllable 0`; later recovery to `1439.75,-1042.29,23.83`, interior `0`, `controllable 1`.
  - Once controllable, the local player stands still while sync health drops `100 -> 93 -> 41 -> 0` over ~52 s (police/NPC gunfire). The client keeps sending on-foot sync with `health=0` and `state_valid=1` at the same position; ~11 s later the server sends RPC 61 dialog `id=0`, then the FlyHack kick and packet 32 close.
  - This is a separate defect from RPC 44: the port keeps `state.valid=true` and sends on-foot sync after the ped is dead. The SA-MP client instead treats death as a client state transition and stops sync.
- Death-flow fix `bb2c2618a` is built into 1.1.13 but not device-tested; 1.1.12 crashed before gameplay. It stops on-foot sync when `health <= 0`, sends RPC 53 with the last damage weapon reason and `killer=0xFFFF`, and revives the ped on the next server spawn. The engine death camera is still shown; the SP hospital respawn path remains skipped.
- Optional SA-MP asset loading `10c589fce` is built into 1.1.13 but not device-tested: `PortSampAssetsPresent`/`PortSampCollisionPresent` check for user-supplied `SAMP/SAMP.IDE`, `SAMP/SAMP.IMG`, and `SAMP/SAMPCOL.IMG`; loading is gated to multiplayer so singleplayer is unchanged. `LoadCdDirectory`'s image loop now tests the index bound before reading the name, so filling all image slots cannot read past `ms_files`. Host protocol unit test returns `UNIT_OK`; Android CI compiled successfully. The Linux port dependencies remain absent locally, so CI is the compile check.
- The final 1.1.11 build (`48910876378`) may not have been the build tested at 04:37. Compare the fresh log header before treating the screenshots as final-1.1.11 behavior.
- The first 1.1.12 launch (`port.log` header `1.1.12-touch, 2026-12-12 05:55:53`) crashed during `CGame::Initialise`. The stack is `LoadLevel -> CColStore::LoadAllBoundingBoxes -> CStreaming::LoadAllRequestedModels -> CColStore::LoadCol -> CFileLoader::LoadCollisionFileFirstTime -> CColModel::CColModel+0x8`; `x00=0` and fault `0x28`, so the constructor ran on NULL. `CPool::New` returns NULL when full, and `NUM_COLMODELS` was still 10,150 while `SAMPCOL.IMG` adds 1,457 collision entries on top of the stock set. The crash happens before any SAMP IPL/map object loads, so it is not a death-flow or networking failure.
- Fix `1001c1385` raises `NUM_COLMODELS` to 12,000; `367fa92ef` bumps to `1.1.13`/`versionCode 36`/`PORT_VERSION "1.1.13-touch"`. Host protocol unit test `UNIT_OK`; CI `48920100172` built the signed APK. This is a collision-pool capacity fix, not a SAMPCOL content change; if it still crashes, capture the next `port.log` crash block.
- The 1.1.12 crash log is preserved at `/sdcard/GTASA.z2p/port-1.1.12-crash.log`; `/sdcard/GTASA.z2p/port.log` was cleared for the 1.1.13 run.
- `SAMPCOL.IMG` extraction sanity check: `AllSAMPCOLs.col` has 1,457 COL3 entries; 1,437 names match `SAMP.ide`, 20 do not, and the model-id field is a constant placeholder (`12868`) for every entry, so name lookup is the effective path. The file is a valid concatenated COL3 stream, not a corrupt dump.
- The extracted `SAMP` directory is now at `/sdcard/GTASA.z2p/SAMP` (50 MB); do not add those files to the APK. Confirm the fresh log shows the SAMP IDE/IPL loading.
- `CPopulation::ManageAllPopulation` is not the source of the police officers: it only manages existing population entities/dummies and does not spawn peds. The police/offline-world source is still unresolved; likely server NPCs or server-driven wanted state.
- A host probe can finish the registration dialog flow up to `Verify Number`, but a new account needs an SMS code. Use the user's verified account to capture post-login RPC 44 payloads.
- Remote players with special skins still fall back to `MODEL_MALE01`; only the local player's special skin uses slot 0. Extend the special-slot allocator if remote special skins are needed.
- Invisible CJ is fixed for the tested skins (4 -> 290, then 79); special-skin rendering is still to be visually confirmed.
- Launcher join test no longer has the 5 s post-join cutoff; it waits up to the caller's 30 s and reports RPC 130 reasons.

### Remote entity pipeline (1.1.14)

- Remote-player lifecycle: `RemotePlayer` tracks `is_npc`, `has_sync`, `team`, and `fighting_style`. RPC 32 `WorldPlayerAdd` parses the spawn position, heading, skin, colour, and fighting style; RPC 137 marks NPCs; RPC 138/163 remove entries; RPC 166 sets health to 0; packet 207 preserves join metadata. The purge no longer deletes join entries that have `last_seen_ms == 0`.
- Remote vehicles: `RemoteVehicle` entries are keyed by server vehicle ID. RPC 164 parses the 63-byte `NEW_VEHICLE`; RPC 165 removes; RPC 159/160/147/148/149 update position, heading, health, and trailer. Packets 200/209/210/211 consume server vehicle, unoccupied, trailer, and passenger sync, including the optional siren/landing-gear/train/trailer bits. Packets 200/211 also hide the player's on-foot ped while they are in a vehicle and refresh the player's timeout so they are not purged mid-drive.
- Android engine: up to 64 nearby server vehicles (within 300 m) are created with `CCarCtrl::CreateCarForScript`, positioned from the server quaternion, given health/colour, and marked `STATUS_ABANDONED`, locked, and engine-off. They are removed when the session ends, the snapshot fails, or the server removes them.
- Verification so far: host protocol test `UNIT_OK`; Android-target syntax-only compiles of `port/linux/platform/osw_linux.cpp` and `multiplayer_jni.cpp` succeed with RW 3.6 headers and SDL2 2.30.9; CI `48931970183` compiled the signed 1.1.14 APK. A device run in a populated area is still needed. The holding room streams no RPC 32/164 packets.

### Log capture steps (1.1.14)

1. Install `/sdcard/Download/GTA-SA-Port-1.1.14-touch.apk` over 1.1.13 (same signing key).
2. Clear the old log: `: > /sdcard/GTASA.z2p/port.log` (or delete `port.log` in the game folder).
3. Optional device-side logcat clear: `adb logcat -c` (if adb is available).
4. Launch the app, use `TEST SERVER`, then `JOIN SERVER`, and let it crash or show `server closed`.
5. Send the game folder's `port.log` (launcher has “Copy log”) and, if available, `adb logcat -d -s gtasa-port gtasa-launcher GTASAPort`.
6. Keep the whole `port.log`: the crash handler now writes registers, module offsets and `/proc/self/maps`.

### Immediate next actions

1. 1.1.14 is built and staged: CI `48931970183`, protocol test `48931948676`, build commit `5978e8e22`, APK `/sdcard/Download/GTA-SA-Port-1.1.14-touch.apk`, SHA-256 `7278532ab115983daa3d291db7897bf3c1e0d29257916695e0c2b7d70704fdcd`. Host protocol test `UNIT_OK`.
2. Install 1.1.14 over 1.1.13 (same signing key), clear `port.log`, and join a populated area. Confirm the header says `1.1.14-touch`; check `RPC 32 player add`, `RPC 164 vehicle add`, packet 200/207 handling, `remote players: ... synced`, and `remote vehicles: active=...`. The holding-room object/collision and death-flow checks from 1.1.13 still apply.
3. Reproduce a police/NPC death and check the log for `tx rpc id=53`, no on-foot sync after health reaches 0, and no `FlyHack` kick; then check server respawn revives the ped and restores the camera.
4. Capture a fresh final-1.1.11-or-newer log to resolve the stale-header question; do not treat the 04:37 run as final-1.1.11 evidence unless the header matches.
5. Check the `RPC 44 object ...` and `remote objects: active=...` lines: the holding-room objects should exist and stream in around `1437,-1069`; check whether collisions/floor are present after SAMPCOL loads.
6. If the room is visible but has no collision or looks untextured, inspect `HasColModel`, `AllSAMPCOLs.col`, object COL loading, and the `SAMP.ide` TXD references; RPC 84 and RPC 44 materials are currently parsed but not applied.
7. If the server still reports FlyHack or a similar kick after RPC 53 and stopped sync, capture the exact packet/RPC sequence around death; the server-side anti-cheat rule is not in the client.
8. Keep this file updated with the device result; if the build is good, remove the temporary `svr.alphasamp.ir` live-probe artifact notes and tag the release.
9. Join a populated area and check the log for `RPC 32 player add`, `RPC 164 vehicle add`, packet 200/207 handling, `remote players: ... synced`, and `remote vehicles: active=...`; confirm remote peds and vehicles render and do not disturb local movement or trigger FlyHack.
