# GTA SA Port 1.0.4 — drag camera, conversations, resume fix, every mission

1.0.4 is the release for what was asked for after 1.0.3: drag-to-look camera
control, an on-screen D-pad that answers the girlfriends' (and the story's)
yes/no conversations, no black screen when the phone locks or another app is
opened, retry and skip back on **every** mission (the first bike ride
included), a waypoint you can place by tapping the minimap, cheaper shadows,
a Rockstar-style launcher, and a frame-rate counter. The modloader is gone so
the game runs on its own data. It also takes Ultimate ASI Loader's plugin
layout for arm64 plugins, and a physical controller's Start now sends the
keyboard's Escape, like the touch Start's pause.

The APK still contains **no game assets**. You supply your own PC GTA San
Andreas 1.0 folder.

---

## What changed

### Drag-to-look camera

The right half of the screen is a camera pad. Put a thumb anywhere there and
drag: the ring appears under the thumb, and the distance moved since the last
animation frame is handed to the game as relative **mouse** motion — the same
input the PC's third-person camera reads — so a quick swipe turns further than
a slow one and a thumb at rest stops the camera. A fraction of a mouse count
is carried to the next frame, so even a very slow drag moves the view instead
of being rounded away, and a flick that ends between two frames is still sent
when the thumb lifts. The old fixed right stick is gone, so nothing covers the
view when nobody is looking. Mouse steering and mouse flying are switched off
so the same drag turns the head, not the car. The launcher gains **Camera
sensitivity** and separate **Invert camera left/right** and **Invert camera
up/down** switches, saved with the other settings and applied when the game
starts.

### D-pad, conversations and touch menus

The overlay draws a D-pad above the movement thumb. In play it feeds the
game's controller buttons 12-15 (DirectInput's D-pad up, right, down, left),
which are the actions the PC game binds to its default joypad: **right =
yes**, **left = no** for `CONVERSATION_YES`/`CONVERSATION_NO`, plus the group
and radio commands on up/down. While a conversation is waiting for an answer,
the right and left arrows are labelled **YES** and **NO**, so a girlfriend's
invitation can be answered without a keyboard. The game reports that state in
the same message that tells the overlay whether the player is driving or in a
menu.

In the front-end the D-pad sends arrow keys, so the PC menus can be walked and
confirmed by touch (Cross is Enter, Circle is Escape, Start is Escape/Pause).

### Console mode, always

The game's settings can be a `gta_sa.set` copied from a PC, where the control
method may be mouse and keyboard. The Android build forces
`FrontEndMenuManager.m_ControlMethod = CONTROL_METHOD_JOYPAD` after the file
is loaded and keeps it there every frame, so scripts that test
`IS_PC_USING_JOYPAD` take their controller paths instead of waiting for a
keyboard the phone does not have. The camera is the exception:
`CCamera::m_bUseMouse3rdPerson` is kept **true**, because the touch drag
reaches the camera as relative mouse motion. Mouse steering and mouse flying
are kept off, so a drag never steers the vehicle.

### FPS counter

The game thread counts the frames it actually draws and samples
`CTimer::m_FrameCounter` once a real second; the Android overlay polls that
value every second and draws it top-left in a small monospaced label with a
shadow. The launcher's **FPS counter** switch turns it off; it is on by
default. The number is drawn frames per second, not the game's internal
`CTimer` average.

### Black screen after returning to the app

Switching to another app or locking the phone pauses the activity, and Android
can destroy the window's GL surface while the game's render thread still owns
the context. On return the game kept drawing into a destroyed surface, which
is the black screen.

Now `GameActivity.onPause` calls `nativeSetPaused(true)` before
`super.onPause()`, and `onResume` calls it with `false`. The pause wakes the
render queue, makes the render thread release the GL context and acknowledge,
and the queue then parks. On resume the render thread retries making the
context current for up to 30 s, forces an unmake then a make, and — the part
that was still missing — waits for the window to have a **real EGL surface**
again before it accepts the binding. A surfaceless GLES context can be made
current, which made the old check pass while every frame went nowhere. The
build also sets `SDL_HINT_VIDEO_EXTERNAL_CONTEXT`, because SDL's Android pause
path backed up the context current on the game's main thread, where the
context is not current (the render queue's thread owns it), saving NULL and
unable to restore it. SDL no longer waits for that backup when the context is
external. One frame after the resume is skipped so a stale surface is never
presented.

### Retry and skip on every mission

An earlier 1.0.4 test build excluded the intro scripts (`intro`, `intro1`,
`intro2`), which meant the first bike ride never showed them. That exception
is gone on request: any mission that ends without a pass offers **Retry**, and
**Skip mission** after the same mission has failed three times.

The prompt still waits for the mission's fade and message, but no longer
forever: 12 s after the mission ended it is shown whatever the game is doing.
`port.log` now says when a mission ended, whether it was passed, and why a
prompt is still waiting (game state, player state), so a prompt that does not
appear can be diagnosed from the log.

### Minimap waypoint by tapping the radar

A tap — a short still touch — on the minimap sets the waypoint at that point,
and a second tap clears it. The decision is made by the game thread against
the radar's own screen rectangle and transform, so a tap outside the disc does
nothing and the movement stick keeps working: the stick appears where the
thumb lands, and a stationary tap produces no stick input. The blip is the
game's own `CODEWAY` waypoint blip with the waypoint sprite, so the pause menu,
the map and the mission scripts see it exactly as one placed from the map
screen, and the front-end's select/back sounds play.

On the **map screen** the overlay's Circle used to send Escape, which backed
out before a waypoint could be placed. It now sends the pad's Circle, and the
button reads **MARK**; the game's own map-screen code places the waypoint.
Start still backs out of the map.

### Cheaper real-time shadows

The game's **Shadows** setting dropped frames when several real-time shadows
were on screen: each one renders a 128 x 128 camera, resamples it into a
64 x 64 raster and runs four blur passes of two full-screen quads. On phones
the resample raster is now 32 x 32, two blur passes are enough at that size,
and each shadow's camera updates on alternate frames (its last texture is
still drawn, and the fade and drawing still run every frame). The shadow
camera stays 128 x 128, so the silhouette keeps its edge. The setting now
costs about a quarter of what it did.

### Rockstar-style launcher

The launcher is a black-and-gold title card — a small **GTA**, a large **SAN
ANDREAS**, the port line and a gold rule — with the settings in dark cards and
a gold **PLAY** bar. The in-game FPS label uses the same gold-on-dark style.
Every setting is unchanged; the two camera invert switches are new.

### No modloader

This build does not initialise the modloader. `GTA-SA/modloader/` may still
exist from an older install, but its files are ignored: models, textures,
data lines and replacement archives all come from the game's own folder, so a
mission or a conversation is tested against the game's own data. The desktop
builds keep the modloader. Native arm64 plugins still load (below).

### Native plugins, the Ultimate ASI Loader way

PC `.asi` files are 32-bit Windows DLLs and still cannot run on arm64. What
1.0.4 takes from
[Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) is its
loading layout, for arm64 plugins:

- a plugin is a shared library (`.so`, or an `.asi` that is really an ELF
  library) with an `InitializeASI` export, called once after the game folder
  is known and before the game opens anything;
- plugins are found in the game folder, `scripts/`, `plugins/` and `update/`,
  and their direct sub folders, in name order;
- `global.ini`'s `[GlobalSets]` options are honoured: `LoadPlugins`,
  `LoadFromScriptsOnly`, `LoadRecursively`, `LoadExtraPlugins`, `DebugLog`;
- a Windows `.asi` is recognised (PE `MZ` header) and reported as skipped in
  `port.log`.

No plugin ships with the APK, and a PC mod's `.asi` still cannot be dropped in:
a native plugin must be built for arm64 against this port.

---

## Installing

1. Uninstall is not needed if 1.0.3 or 1.0.4 is installed: the APK is signed
   with the same key and installs as an update.
2. Install `GTA-SA-Port-1.0.4.apk`.
3. Launch, pick the folder that holds your PC game (`GTA-SA`), and play.

Version `1.0.4` (versionCode 17, up from the test build's 16, so it installs
over it).

## What to test

- **Camera**: drag on the right half of the screen; the view turns with the
  thumb, and stops when the thumb stops. Try the invert switches and the
  sensitivity slider.
- **Girlfriend / yes-no**: meet a girlfriend or trigger a conversation; the
  D-pad's right arrow is YES and left is NO, and both are labelled while the
  game waits for an answer.
- **Touch menus**: in the pause menu and the other front-end screens, the
  D-pad arrows move the selection; Cross confirms and Circle backs out.
- **FPS**: a number top-left during play; the launcher switch hides it.
- **Resume**: lock the phone, wait, unlock; switch to another app and back.
  The game should draw again without a black screen.
- **Shadows**: set the game's Shadows to full and walk through a busy street;
  it should no longer stutter.
- **Retry/skip**: fail any mission, including the first bike ride; the dialog
  should appear. Fail the same mission three times; **Skip mission** appears.
- **Waypoint**: tap the minimap; a waypoint appears. Tap again; it clears.
  Open the map, move the cursor, press **MARK**; a waypoint appears.
- **Buttons**: the white-on-dark face diamond, with the D-pad beside it.
- **Launcher**: the gold-on-black title screen.

`GTA-SA/port.log` records the mission decisions, the radar taps and the
plugins found; the launcher's **Copy log** copies its end.
