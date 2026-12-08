# GTA SA Port 1.0.5 — official Discord, camera fixed

1.0.5 adds the port's **official Discord server** and puts the camera back to
the drag-to-look handling that reads relative mouse motion, which is what the
PC's third-person camera expects. Everything from 1.0.4 is here: D-pad
conversations, the resume black-screen fix, retry/skip on every mission,
minimap waypoints, cheaper shadows, the Rockstar-style launcher, the FPS
counter, an unmodded game and native arm64 plugins.

**Join the server for builds, updates and support:**
**https://discord.gg/q7F2nTwqey**

The launcher has a **Join the official Discord** button; it opens the invite
in the Discord app or a browser. There is no account or sign-in in the port
itself.

The APK still contains **no game assets**. You supply your own PC GTA San
Andreas 1.0 folder.

---

## What changed

### Official Discord

The server is the place for new test builds, release announcements, setup help
and bug reports. The launcher's new **COMMUNITY** card opens
<https://discord.gg/q7F2nTwqey>; the address is printed under the button so it
can be typed in if the phone has neither the Discord app nor a browser.

### Camera: drag-to-look, done the PC way

The right half of the screen is the camera pad. Put a thumb anywhere there and
drag; nothing is drawn over the view. Each animation frame's travel is handed
to the game as **relative mouse motion** — whole mouse counts, with the
fraction carried to the next frame so a very slow drag still moves — which is
the input the PC's third-person camera reads. A quick swipe turns further than
a slow one, a resting thumb stops the camera, and a flick that ends between two
frames is sent when the thumb lifts.

The launcher keeps **Camera sensitivity** (30%–250%) and separate **Invert
camera left/right** and **Invert camera up/down** switches. Mouse steering and
mouse flying are forced off, so the same drag turns the head rather than the
car. The game stays in joypad mode for missions, menus and conversations, but
the camera and aiming use the mouse path.

### Version

Version `1.0.5` (versionCode **18**). It installs straight over 1.0.4 — same
signing key, no uninstall needed.

---

## Everything from 1.0.4

- **D-pad conversations.** The overlay's D-pad sends the game's D-pad buttons:
  right = **yes**, left = **no** for girlfriends' invitations and story
  prompts, up/down for group and radio commands. While a conversation waits
  the arrows are labelled YES and NO. In the front-end the D-pad sends the
  arrow keys, so menus work by touch; Cross confirms, Circle backs out.
- **Resume without a black screen.** On pause the render thread releases the
  GL context; on resume it waits for a real EGL surface before binding again,
  with `SDL_HINT_VIDEO_EXTERNAL_CONTEXT` so SDL does not back up a context its
  own thread does not own. Locking the phone or switching apps and coming back
  draws again.
- **Retry and skip on every mission**, including the first bike ride and the
  scripted intros. Retry returns to the mission marker; Skip appears after
  three failures.
- **Minimap waypoint.** Tap the radar to place a waypoint, tap again to clear
  it. On the map screen Circle becomes **MARK**.
- **Cheaper real-time shadows.** 32 x 32 resample, two blur passes and
  alternate-frame shadow camera updates, so the game's **Shadows** setting no
  longer stutters on a phone.
- **Rockstar-style launcher** and gold-on-dark FPS badge.
- **FPS counter**, switched off in the launcher if wanted.
- **No modloader on Android.** Files in `GTA-SA/modloader/` are ignored; the
  game runs on its own data. Desktop builds keep the modloader.
- **Native arm64 plugins**, loaded from the game folder, `scripts/`,
  `plugins/` and `update/` with Ultimate ASI Loader's `global.ini` rules.
  Windows `.asi`/CLEO plugins are still x86 and cannot run.
- **Physical controllers** merge into pad 0; a physical Start sends Escape,
  like the touch Start's pause.

---

## Install

1. Uninstall is not needed if 1.0.4 or an older 1.0.4 build is installed: the
   APK is signed with the same sideload key and versionCode 18 is higher.
2. Install `GTA-SA-Port-1.0.5.apk`.
3. Start the game, point the launcher at your GTA San Andreas folder (the one
   with `models/` and `data/`), and press **PLAY**.

The APK is arm64 only, targets Android 7.0 (API 24) and later, and carries the
OpenGL ES 2 renderer.

### Quick checks

- **Camera:** drag on the right half; the view follows the thumb and stops
  when it stops. Try sensitivity and both invert switches.
- **Discord:** tap **Join the official Discord** in the launcher; the invite
  should open.
- **Conversations:** D-pad right accepts, left declines, with YES/NO on screen.
- **Menus:** D-pad moves, Cross confirms, Circle backs out.
- **Resume:** lock the phone or switch apps, then return; the game should
  draw again. `port.log` prints the resume state with `GTASA_PORT_TRACE`.
- **Missions:** fail one on purpose; Retry should appear, and Skip after the
  third failure.
