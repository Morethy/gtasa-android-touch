# GTA SA Port 1.0.4 — FPS, resume fix, every mission, minimap waypoint

1.0.4 is the release for five things asked for after 1.0.3: a frame-rate
counter, no black screen when the phone locks or another app is opened, retry
and skip back on **every** mission (the first bike ride included), a waypoint
you can place by tapping the minimap, and touch buttons drawn the way the
mobile port draws them. It also takes Ultimate ASI Loader's plugin layout for
arm64 plugins, and a physical controller's Start now sends the keyboard's
Escape, like the touch Start's pause.

The APK still contains **no game assets**. You supply your own PC GTA San
Andreas 1.0 folder.

---

## What changed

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
context current for up to 10 s, forces an unmake then a make (SDL's own restore
runs on the game thread, where the context is not current, and can steal it),
checks the binding, and skips one frame so the first frame after the switch is
not drawn into a stale surface. If the context cannot be rebound in that time,
the game keeps trying on the next frames instead of freezing.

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

### Mobile-style buttons

The face diamond is bigger, and the buttons are dark translucent discs with a
white rim and a white symbol, as the original mobile port draws them, instead
of the coloured PlayStation symbols. Shoulders, Start and Select stay a little
dimmer. Layout, size and opacity settings in the launcher are unchanged.

### Native plugins, the Ultimate ASI Loader way

PC `.asi` files are 32-bit Windows DLLs and still cannot run on arm64. What
1.0.4 takes from
[Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) is its
loading layout, for arm64 plugins:

- a plugin is a shared library (`.so`, or an `.asi` that is really an ELF
  library) with an `InitializeASI` export, called once after the game folder
  and modloader are known and before the game opens anything;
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

- **FPS**: a number top-left during play; the launcher switch hides it.
- **Resume**: lock the phone, wait, unlock; switch to another app and back.
  The game should draw again without a black screen.
- **Retry/skip**: fail any mission, including the first bike ride; the dialog
  should appear. Fail the same mission three times; **Skip mission** appears.
- **Waypoint**: tap the minimap; a waypoint appears. Tap again; it clears.
  Open the map, move the cursor, press **MARK**; a waypoint appears.
- **Buttons**: the new white-on-dark face diamond.

`GTA-SA/port.log` records the mission decisions, the radar taps and the
plugins found; the launcher's **Copy log** copies its end.
