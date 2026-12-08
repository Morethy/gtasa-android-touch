# GTA SA Port 1.0.6 — a Shadows setting, and save files you can reach

1.0.6 answers the two things testers asked for straight after 1.0.5:

- **A real Shadows setting.** 1.0.5 had one fixed, half-cheapened shadow path with
  no switch, so a phone that still dropped frames had nowhere to go. The
  launcher now has **Shadows: Low / Off / High**, defaulting to Low.
- **Save files in the game folder.** Saves used to live in the app's private
  files folder, where a file manager cannot put a downloaded PC save. They now
  live in **`<game folder>/user`**, the way modloader folders used to sit in the
  game folder, and the launcher can import and export them. Saves made by older
  builds are moved over on the first start.

Everything from 1.0.5 is here: the official Discord button, the mouse-based
drag camera, D-pad conversations, the resume black-screen fix, retry/skip on
every mission, minimap waypoints, the FPS counter, an unmodded game and native
arm64 plugins.

**Join the server for builds, updates and support:**
**https://discord.gg/q7F2nTwqey**

The APK still contains **no game assets**. You supply your own PC GTA San
Andreas 1.0 folder.

---

## What changed

### Shadows: Low, Off, High

The launcher's **GRAPHICS** card has a new **Shadows** row. The game itself
has no shadow option, so this is the only place it is set, and it is read at
start.

| | Low (default) | Off | High |
| --- | --- | --- | --- |
| Map's baked shadows | skipped | none | drawn |
| Real-time casters (peds, cars) | 8 | 0 | 16 |
| Shadow camera update | every other frame | none | every frame |
| Shadow resample | 32 × 32, one blur pass | — | 64 × 64, four blur passes |

**Low** keeps the shadows people actually notice — the player's, cars' and
nearby peds' — and drops the two costs that were heaviest on a phone: the
map's baked shadow polys rebuilt every frame, and half the real-time casters
with their clipping through the streets. **Off** removes ground shadows
entirely and is the fastest. **High** is the PC path, for a phone that can
afford it.

If 1.0.5 still felt heavy with shadows, try **Off** first: if the frame rate
jumps, the setting is now the knob to tune. If it does not, the cost is
somewhere else and the log will help.

### Save files in the game folder

The game's user folder — saves (`GTASAsf1.b` … `GTASAsf8.b`), `gta_sa.set`,
`settings.ini`, the gallery — is now **`<game folder>/user`** instead of the
app's private storage. Copy a downloaded save there with any file manager and
it appears in **LOAD GAME**.

The launcher's new **SAVE FILES** card has:

- **Save folder** — shows the exact path, with **Copy path**.
- **Import saves** — pick one or more `.b` files with the system file picker.
  A `GTASAsfN.b` keeps its slot; any other name goes into the first free slot.
- **Export saves** — copies every `GTASAsf1.b` … `GTASAsf8.b` to
  `Download/GTA-SA-Port/saves/`, ready to share or keep.

On the first start after updating, the saves and settings left in the old
private folder are copied over once (a `.migrated` marker stops a deleted save
from coming back). If the all-files access was not granted and the game folder
cannot be written, the port quietly keeps the private folder instead.

### Version

Version `1.0.6` (versionCode **19**). It installs straight over 1.0.5 and
older 1.0.x builds — same signing key, no uninstall needed.

---

## Everything from 1.0.5

- **Official Discord.** Launcher button and address for builds, updates and
  support: <https://discord.gg/q7F2nTwqey>.
- **Drag-to-look camera**, sent as relative mouse motion (fraction carried, Y
  flipped, flick flushed on release), with sensitivity and separate invert X/Y.
  Nothing is drawn over the view; mouse steering and flying are off.
- **D-pad conversations.** Right = yes, left = no, labelled YES/NO while the
  game waits; the D-pad also navigates the menus.
- **Resume without a black screen** after locking the phone or switching apps.
- **Retry and skip on every mission**, including the intro and the scripted
  bike ride; skip from the third failure.
- **Minimap waypoint** by tapping the radar.
- **FPS counter**, switchable in the launcher.
- **No modloader on Android.** Native arm64 plugins load with Ultimate ASI
  Loader's folder and `global.ini` rules; Windows `.asi`/CLEO still cannot run.
- **Physical controllers** merge into pad 0.

---

## Install

1. Install `GTA-SA-Port-1.0.6.apk` over 1.0.5 (same signing key).
2. Start the game; the launcher moves your old saves into `<game folder>/user`.
3. Pick **Shadows** in GRAPHICS if the default is not right for the phone.

### Quick checks

- **Shadows:** set Off, walk a busy street; set High and compare. The change
  takes effect on the next start (PLAY).
- **Saves:** LOAD GAME should list the saves the port moved. Import a `.b` file
  and check it appears; Export should put it in `Download/GTA-SA-Port/saves/`.
- **Camera, D-pad, resume, missions:** as in 1.0.5.
