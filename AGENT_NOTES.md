# Agent notes

Last updated: 2026-12-12

## Goal

Make the touch port's SA-MP client behave like the official AG-SAMP client on
`185.112.33.99:7777` (`Agsa.Arsacia.ir`): no "unsupported version" warning,
account/stat loading, remote players/vehicles, and spawn/teleport after login.

## What the capture proved

- Capture: `/sdcard/Download/PCAPdroid/PCAPdroid_12_Dec_12_55_44.pcap`
  (94,110 bytes, 1145 packets). Parser: `/tmp/opencode/pcap_ag.py`;
  output: `/tmp/opencode/pcap_official2.out`.
- The official client's join RPC 25 is byte-identical to the port/probe:
  protocol 4057, name `axios`, token 0x7cf4c396, key
  `AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA934`, version `0.3.7-R2`.
  So the warning is not caused by the join version or key.
- Official client-check replies (C>S RPC 103):
  `04 80 30 00 00 00` and `04 80 10 00 00 00`.
- Server check to the probe/port was raw
  `14 67 e4 84 80 30 00 00 00 30 00 30 00`; the useful response is
  type `4` with address `0x3080` / `0x1080` and result `0`.
- The port's old reply echoed `48 00 03 ...` (the parse is bit-shifted), so it
  now writes type `4` and `(address << 12) | 0x80`.
- The probe with the corrected check still warns ~10 s after joining because it
  never retries spawn after login. The port now does retry; this is the main
  remaining thing to verify on-device.

## Spawn bug

`port.log` from the previous build: RPC 128 class response arrived, the port
sent RPC 129, and the server replied `allow=0` (login dialog had just opened).
The port set `spawn_requested=true` and never asked again after login, so the
server stayed in class selection while chat worked.

Fixes in `port/network/samp_session.cpp`:

- Ignore invalid RPC 128 class responses (bad skin/position), but keep the last
  known-good class instead of clearing it.
- On RPC 129 `allow=0`, keep the known class and schedule a spawn retry.
- On a dialog response, keep the known class, clear only the pending spawn, and
  schedule a spawn retry.
- Retry RPC 129 from the tick once a known-good class exists and no dialog is
  open; this is what was missing after login.
- Reply to RPC 103 with the official type/address form.

## Login dialog bug (2026-12-12)

The login never completed because `SampDialogView` mapped the dialog buttons
backwards: button1 (the server's Login button) sent response `1`, and the input
text was only copied when `response != 0`. The server therefore received a
button2 response with no password; chat then said "first you need to login"
and spawn stayed `allow=0`. Fix: button1 -> `0`, button2 -> `1`, always copy
the input text/list item, and Back sends the negative button.

The app version is now 1.1.16 and the join version is back to the captured
official `0.3.7-R2`.

## Test state

- Probe builds live in `/tmp/opencode/probe/` (not committed):
  `dialogprobe_map`, `dialogprobe_type4_login`, `dialogprobe_align`,
  `dialogprobe_keepclass`, `dialogprobe_spawnretry`.
- `spawnretry.out`: keep-known-class + RPC 129 tick works, but the probe's
  auto-created account still gets `allow=0` after a dialog, and the warning
  remains at ~10 s. The probe cannot validate the real `axios` login.
- Port changes are not yet built/tested on device.
- 1.1.15 on-device: retry after login fired at 127029.630, server still
  `allow=0`; warning at 127018.256; user then confirmed chat said "first you
  need to login" — the dialog mapping above was the cause.
- The server warns ~5 s after the port's join, before the user's manual login
  (120077.533 vs login at 120084.872). The official client has saved
  credentials and spawns at 3.2 s before its 9.5 s dialog. If the retry still
  misses the warning after the real login, add saved-credential auto-login so
  the class/spawn completes before the warning.

## Next

1. Build/install 1.1.15, join as `axios`, wait ~20 s.
2. Check `port.log` for `RPC 129 spawn response ... allow=1`, `RPC 52 Spawn
   notification sent`, and absence of the warning.
3. If the warning remains, compare the server's RPC 103 check type and the
   spawn state; capture again if needed.

## Useful commands

```sh
python3 /tmp/opencode/pcap_ag.py /sdcard/Download/PCAPdroid/PCAPdroid_12_Dec_12_55_44.pcap
rg -n 'RPC 103|RPC 128|RPC 129|WARNING|spawn' /sdcard/GTASA.z2p/port.log | tail -80
```

## Kick after login (2026-12-12, 1.1.16)

Latest session (129171, join version R2): the dialog 65535 was shown at
129171.973, class/login dialogs replaced it, and it was never answered. The
login dialog response was now correct (`id=2 response=0 text=11`) at
129184.250, but the server sent "You have been kicked." 0.38 s later at
129184.634. In the earlier 127951 session the user did answer dialog 65535
with response 1 and was not kicked. The official capture answers dialog
65535 with response 1 at 1.045 s.

`pollMultiplayerDialog` used to remove the current dialog without sending a
response when a new one arrived, so dialog 65535 was silently dropped. It now
calls `dismiss()` (response 1, the official answer) before replacing it. This
also means an unanswered dialog no longer leaves the server waiting.

App version 1.1.17 (versionCode 40); join remains `0.3.7-R2`.

## Login response is 1, not 0 (2026-12-12, 1.1.18)

Decoded the official pcap's second RPC 62 properly (bit-level, no byte
alignment): its body is `id=2 response=1 listitem=0 text=<11-char password>`.
The first official RPC 62 is `id=65535 response=1`. So the server's successful
login action is response 1; the 1.1.16 swap made the positive button send 0
and the server kicked right after the login response (129953/130012 sessions).

The earlier 1.1.15-era session 105628 sent response 1 with the password; the
server sent RPC 68 spawn info afterward, but that is not proof of login (the
port and official both receive RPC 68; see the 2026-12-12 official decode).
Restored `SampDialogView` to button2 -> 0, positive/button1 -> 1, keeping the
always-copy-text fix. The empty 65535 dialog is now auto-answered with response
1 in `samp_session.cpp` instead of being shown to the player (matches the
official capture and the probe).

App version 1.1.18 (versionCode 41); join remains `0.3.7-R2`.

## Official receive path decoded; warning is not the blocker (2026-12-12)

The server->client direction is not encrypted. Feeding the raw UDP payloads to
`parse_datagram` + `BitReader` decodes it (see `/tmp/opencode/s2c_decode.cpp`).
Findings:

- The official client receives the same three `[WARNING]` lines at 573.536,
  immediately after its `RequestSpawn` / `allow=0`, 0.2 s before the Login
  dialog. The warning is the server's standard response, not a port-specific
  fingerprint. Both clients get it; the official session continues.
- The official login dialog is identical: `id=2 style=3 title=Login
  b1=Login b2=Quit`, body `Welcome back, axios! ... Last Login: 2026-12-10
  13:07:48`.
- The official login response at 579.538 is byte-identical to the port's
  (`id=2 response=1 listitem=0 text=rezaasg1387`). The captured auth challenge
  `21D141D680D627` produces exactly the official response
  `FF790335FBCEE25BA6507B2798204ADB9CCC9AA6` via `samp::compute_auth_response`.
  All observed C>S packets (join, auth, RPC 103, 128, 129, 62) match.
- The captured official login appears not to complete: no success message or
  dialog after 579.538, and the next login dialog (port, later on 2026-12-12)
  still shows `Last Login: 2026-12-10 13:07:48`. A probe login as `axios` with
  the captured password, answered before the warning, also gets "First login
  into the server." on chat.

So the warning is not what blocks login, and the captured password/session is
not a working reference. Next: capture a known-good official login (chat works)
and compare its join/auth/RPC 62 and any post-login packet, or verify the
current password. If those packets are identical, the port's login protocol is
correct and the failure is account/server-side (stale password, temporary
login/IP block, or rate limit).

## 15:57 official capture also fails login (2026-12-12)

`PCAPdroid_12_Dec_15_57_28.pcap` (official client, known-good attempt):
join RPC 25 is identical (protocol 4057, name `axios`, token `0x7cf4c396`,
key `A*37+934`, version `0.3.7-R2`), RPC 103 response identical, RPC 128
retries identical, RPC 62 `id=2 response=1 text=rezaasg1387` at 468.300,
RPC 129 `allow=0` at 468.813. Server warning at 464.961. After the client
chats (`hi` at 486.412, `reconnect` at 492.323) the server replies "First
login into the server." at 486.492/492.383; the next login dialog would still
show `Last Login: 2026-12-10`.

This capture is not a successful reference: the official client with this
password is rejected too. The port's join/auth/check/class/login packets are
byte-identical to the official's, so the remaining blocker is account-side
(stale/wrong password, temporary login/IP block, or rate limit), not the
protocol. Do not rebuild the login path again without a successful capture
and a password that the official client actually accepts.

## Official auto-login capture (2026-12-12 16:57)

`PCAPdroid_12_Dec_16_57_21.pcap` is the working reference (official client,
auto-login active, no password dialog):

- Join RPC 25 body is 576 bits (not 520): name `Axios`, token `0x7cf4c396`,
  key `1349F09613DAA4FE9B1BC18ADD415656440AAF809CE` (43 chars), version
  `0.3.7-R4`, plus a duplicate token u32 after the version. A host build of
  the port's join produces this body byte-for-byte with those values.
- No RPC 62 login response is sent; no login dialog (`RPC 61 id=2`) and no
  `[WARNING]` chat lines in the server stream. The account is recognized from
  the real GPCI key; the old dummy key/R2 join is why the port was asked for a
  password and warned.
- The server check reply is type 72 (the request type), not the old type 4:
  C>S RPC 103 replies `type=72 address=0x3824f064` then
  `address=0x382504b2`, results 0.
- After the join the official client sends RPC 128 (32-bit class selection)
  and RPC 52 (empty) twice. The server sends RPC 68 spawn info, the full
  RPC 128 class response (outcome 1, skin 170, pos 1451.40 -1065.67 213.38)
  and RPC 129 `allow=2`. The port's existing 16-bit class request still gets
  the full class response and can spawn via RPC 129 -> allow != 0 -> RPC 52.

Port 1.1.19 changes: real GPCI key, `0.3.7-R4`, duplicate token in the join,
RPC 103 reply echoes the request type and uses the official check address.
Keep the official and port sessions from overlapping; the account may be
session-locked.

Next: build/test 1.1.19 on-device; confirm no warning, no login dialog,
account/stats load, class response outcome 1 and RPC 129 allow=2, then spawn.
1.1.19 built by workflow run 48981503893; APK `/sdcard/GTA-SA-Port-1.1.19-touch.apk`, sha256 `9b2ec57c1deff800ca004f08398dbab1ad46eafaea7d56e42c94a633ab5c4023`.

## 1.1.19 test log (2026-12-12 17:21) and 1.1.20 fixes

- Auto-login did work: the server sent `Note> Account has been automatically
  logged in.` But the port joined as `axios` (lowercase) while the official
  join name is `Axios`. The server then said `First login into the server.`
  and used the new-player skin/position fallback (skin 170, 1451...). The
  account is selected by the exact join name; use the exact nickname `Axios`
  in the port as the main client does.
- RPC 103 checks: the first check (at join) gets `0x3824f064`; later checks
  get the official's second value `0x382504b2`. 1.1.19 repeated
  `0x3824f064` and the server sent the unsupported-version warning after the
  third check. 1.1.20 replies first `0x3824f064`, later `0x382504b2`.
- The class request is now 32-bit like the official. The old 16-bit request
  made the server send an extra 32-bit class list that the parser misread as
  an invalid class. RPC 128 bodies <=32 bits are ignored now.
- The official spawn flow sends RPC 52 (empty), not RPC 129; the server's
  RPC 129 to the port was empty, so the port never sent RPC 52 and the server
  never allowed the spawn. 1.1.20 sends RPC 52 after the class response and
  keeps the RPC 129 allow=2 path for the second RPC 52.
1.1.20 built by workflow run 48983759783; APK `/sdcard/GTA-SA-Port-1.1.20-touch.apk`, sha256 `039e1da216bd3ea5ea964d986b43daee45ea378fcefc20d8def843906216294b`.

## 1.1.20 test log (2026-12-12 17:50)

The 1.1.20 session still joined as `name=axios`, so the server auto-logged
into the new `axios` account again (`Note> Account...` followed by
`First login into the server.`) and used the new-player skin 170/default
spawn. The join name in the log must become `Axios`. The RPC 103 replies now
switch from `0x3824f064` to `0x382504b2` and the unsupported-version warning
is gone; the 32-bit class request and RPC 52 spawn path are active. The
remaining mismatch is only the port nickname.

## 1.1.21: send RPC 52 only after the auto-login note

The latest 1.1.20 `Axios` session finally used the capital name, but the
spawn notification still went out at 140117.166, 66 ms before the server's
`Note> Account has been automatically logged in.` at 140117.232. The server
ignored that pre-login RPC 52: there was no RPC 129 `allow=2`, no welcome or
account-unlock messages, no server-side spawn, and the website still showed
the account offline. The official 16:57 capture sends RPC 52 at 094.781,
186 ms after the auto-login note at 094.595 (193 ms after the class response
at 094.588); the server then sends RPC 129 `allow=2` at 095.349, and the
official sends its second RPC 52 at 095.393.

1.1.21 waits for the auto-login note (fallback: 1 s after the class response),
requires 200 ms after the class response and after the note, then sends
RPC 52. If the server still has not allowed the spawn, it retries RPC 52 once
after 1.5 s. The incoming RPC 129 `allow != 0` path still sends the second
RPC 52 and marks the player spawned, which starts position sync. This should
move the account from "auto-login note only" to a real server spawn.
1.1.21 built by workflow run 48987233169; APK `/sdcard/GTA-SA-Port-1.1.21-touch.apk`, sha256 `c6f292890fd17ce947ff5d7a81a37b2b88d5f991dd5fafa0c6aabcdfc670b449`.

## 1.1.22: match the official client checks before class/spawn

The 1.1.21 log still got only `Note> Account has been automatically logged in.`
and no welcome, account-unlock messages, RPC 129 `allow=2`, or server spawn.
The two `First login into the server.` lines at 141618.942 and 141649.289 are
the gamemode's replies to chat (`hi` at 141618.878, `/join` at 141649.236), so
the account is still not logged into the gamemode even though the anti-cheat
auto-login note arrived. The 1.1.21 RPC 52 went out at 141605.609, 330 ms
after the class response (212 ms after the note), and a pre-allow retry went
out at 141607.124. The official 16:57 capture sends RPC 52 only 193 ms after
the class response and never retries before `allow=2`.

A full re-decode of the official 16:57 C>S stream exposed four remaining
differences, all now fixed for 1.1.22:

- RPC 103 replies. CORRECTED in 1.1.23: the "type 0x04" bodies below were a
  bit-offset parse error (`/tmp/opencode/c2s_full.py` skipped the 4 bits
  between the compressed length and the body). The real official bodies are
  `48 64 f0 24 38 00` and `48 b2 04 25 38 00`, i.e. type 72, uptime
  `0x3824f064`/`0x382504b2` little-endian, result 0. 1.1.22 sent the
  misparsed type-4 bodies, the server ignored the check and brought back the
  unsupported-version warning. 1.1.23 restores the type-72 replies.
- RPC 83. The server's join-time RPC 83 (33 bits) is the textdraw-selection
  toggle; the official replies with RPC 83 `0f ff` (clickedid 4095). The port
  had it unhandled. 1.1.22 replies `0x0fff`.
- RPC 61 id=65535. The official does not answer the empty client-check
  dialog; the port auto-answered it with RPC 62. 1.1.22 ignores the empty
  dialog and only answers real dialogs.
- Class/spawn timing. The official sends RPC 128 once, after the second RPC
  103 check, then RPC 52 193 ms after the class response. 1.1.22 no longer
  sends RPC 128 on InitGame; it sends it in the RPC 103 handler after check
  two (8 s fallback), and sends the first RPC 52 at class + 190 ms once the
  auto-login note is present (1 s fallback). The pre-allow RPC 52 retry is
  gone. RPC 129 `allow=0` now clears the class state and re-requests the
  class instead of spamming spawn.

App version 1.1.22 (versionCode 45), `PORT_VERSION "1.1.22-touch"`. The
RPC 103 response values are captured constants from the official 0.3.7-R4
client; if the server still ignores them, the next check is whether they are
session-specific (then capture another official session and compare).

Build: commit `b7d489a0f`, CI run `48990519201`, APK
`GTA-SA-Port-1.1.22-touch.apk` sha256
`26b781a035a70e640d22b84ed5a5086c4ddb8c91782cc522a153dbef1ac26026`,
copied to `/sdcard/GTA-SA-Port-1.1.22-touch.apk`.

## 1.1.23: restore the type-72 client-check replies

1.1.22 on-device (session 143658) confirmed the regression: the server got
the type-4 RPC 103 bodies, ignored them, never sent a second check, and the
unsupported-version warning returned at 143669.202 together with the
auto-login note. The class request fell back at 8 s (143666.189), the class
response came at 143666.300, and the premature 1 s fallback sent RPC 52 at
143667.339 before the note at 143669.307; still no `allow=2`, welcome,
account skin, or server time.

Re-decoding the official 16:57 C>S with the correct bit offset shows the
RPC 103 body starts at bit 28, not bit 24: `48 64 f0 24 38 00` and
`48 b2 04 25 38 00`. That is exactly the old port reply (type 72, uptime
`0x3824f064`/`0x382504b2`, result 0). 1.1.23:

- restores the type-72 replies and increments `check_replies` only after a
  valid check request;
- keeps RPC 128 gated on the second check (8 s fallback), so class is no
  longer requested before the server finishes the checks;
- keeps the RPC 83 `0x0fff` reply and the ignored empty RPC 61 dialog;
- sends the first RPC 52 only after the auto-login note and the class
  response + 190 ms; no pre-note fallback, matching the official order.

App version 1.1.23 (versionCode 46), `PORT_VERSION "1.1.23-touch"`.

Build: commit `c96c6eed7`, CI run `48992995909`, APK
`GTA-SA-Port-1.1.23-touch.apk` sha256
`55af6050cb8b51d0076259c9ee34e75da0d6e003f9cb3b00dc0d0009ba92a316`,
copied to `/sdcard/GTA-SA-Port-1.1.23-touch.apk`.

1.1.23 on-device (session 144963) finally got both RPC 103 checks with the
correct type-72 replies, the second check at 144968.897, and the class
response at 144969.003. The server then sent RPC 68 spawn info, class skin
170 at 1451.58 -1065.88 213.38, and the auto-login note at 144971.975.
RPC 52 went out in the same tick as the note (144971.975), 16 ms before the
game logged "spawn marked applied" at 144971.991. The note came 2.97 s after
the class response, not the official 7 ms, and the server sent RPC 15
`controllable 0` at 144972.038. That is why the world is visible but static:
the server disables controls until the gamemode login completes, while chat
still works. No welcome, locked message, or `allow=2` followed.

The user's report of a freeze is that server-side controllable=0, not a
client hang: the game loop kept 60 fps. The log also has a real SIGSEGV only
when the app is being torn down: `SkinGeometryDestructor` ->
`_rwFreeListFreeReal`, with `_rpSkinGlobals.freeList == NULL`, after
"Shutdown pool started/done" (frame 2266). New game processes start after it
at 145005.930 and 145029.120; a reconnect at 145006 was denied `bad name`,
so rapid reconnects can race the old session's name release.

## 1.1.24: send RPC 52 after the local spawn, guard skin teardown

1.1.24 keeps everything from 1.1.23 and changes the last login timing
difference:

- the first RPC 52 is no longer sent in the same tick as the auto-login
  note; it waits for `spawn_applied_` and for 186 ms after the note, so the
  local game has actually applied RPC 68/class spawn before the server gets
  the spawn request. Official sent RPC 52 193 ms after class and 186 ms
  after its note; the port previously sent it 16 ms before its own spawn
  apply.
- the world-state log now prints the RPC 15 controllable flag, so the next
  log shows whether a static world is the server disabling controls.
- `RpSkinDestroy` has a GTA_PORT-only guard for the teardown crash when the
  skin plugin's free list is already gone. Non-port matching builds are
  unchanged.

App version 1.1.24 (versionCode 47), `PORT_VERSION "1.1.24-touch"`.
Host unit test: `UNIT_OK`.

Build: commit `74f39d13d`, CI run `48996640294`, APK
`GTA-SA-Port-1.1.24-touch.apk` sha256
`9f0075af2a3e9d881bfdeb48f698f6c89f3939082f081057b9ec44e9383fddae`,
copied to `/sdcard/GTA-SA-Port-1.1.24-touch.apk`.
