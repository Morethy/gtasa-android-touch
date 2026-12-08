# GTA SA Port 1.0.7 — User Track Player: your own music in the game

1.0.7 adds the PC's **User Track Player**, the radio station that plays your
own songs. The launcher can now add those songs from the phone's file picker,
and the game scans the folder on every start, so new music appears without a
restart.

Everything from 1.0.6 is here: the **Shadows: Low / Off / High** setting and
the game's user files in **`<game folder>/user`**, with **Import**/**Export
saves**. From 1.0.5: the official Discord button, the mouse-based drag camera,
D-pad conversations, the resume black-screen fix, retry/skip on every mission,
minimap waypoints, the FPS counter, an unmodded game and native arm64 plugins.

**Join the server for builds, updates and support:**
**https://discord.gg/q7F2nTwqey**

The APK still contains **no game assets**. You supply your own PC GTA San
Andreas 1.0 folder.

---

## What changed

### User tracks in the game

PC's own user track code now runs on Android. It scans the player's
**`User Tracks`** folder, writes the same `sa-ufiles.dat` and `sa-utrax.dat`
lists PC does, and the radio's **User Track Player** station plays them with
PC's play modes:

- **Radio** and **Random** choose a track at random (Random avoids repeating
  the last one).
- **Sequential** plays them in order.
- The skip button moves to the next user track.

The folder is **`<game folder>/user/User Tracks`**. It is rescanned at every
start, so a file copied in with a file manager is picked up the next time you
tap PLAY. The station only appears when the folder has at least one playable
track.

### Add music in the launcher

The new **MUSIC (USER TRACKS)** card has:

- **Add music** — pick one or more **MP3**, **OGG** or **WAV** files with the
  system file picker. They are copied into `User Tracks`. A name that is
  already there becomes `name (2).mp3` instead of overwriting the old song.
- **Music folder** — shows the exact path, with **Copy path**, for adding
  files with any file manager.

Decoding:

| Format | Decoder |
| --- | --- |
| `.mp3` | minimp3 (public domain), built into the APK |
| `.ogg` | the game's own Vorbis decoder (libvorbis, already in the APK) |
| `.wav` | the game's own PCM WAV decoder |

`.wma`, `.m4a`, `.aac`, `.flac` and the other formats PC's user track code
lists are still not playable on Android, and **Add music** skips them with a
count of what it skipped. Convert those to MP3, OGG or WAV first.

### Version

Version `1.0.7` (versionCode **20**). It installs straight over 1.0.6 and
older 1.0.x builds — same signing key, no uninstall needed.

---

## Everything from 1.0.6 and 1.0.5

- **Shadows: Low / Off / High** in the launcher (default Low). Low skips the
  map's baked shadows, keeps 8 of 16 casters, resamples at 32 × 32 with one
  blur pass and updates every other frame; Off draws none; High is PC's path.
- **User files in `<game folder>/user`** — saves, `gta_sa.set`, settings and
  the gallery. The launcher's **SAVE FILES** card shows the path and imports
  or exports saves. Older builds' saves are moved over once.
- **Official Discord** button and address.
- **Drag-to-look camera** on relative mouse motion, with sensitivity and
  separate invert X/Y.
- **D-pad conversations** (right = yes, left = no), labelled YES/NO.
- **Resume** without a black screen after switching apps.
- **Retry / Skip** on every mission, including scripted intros.
- **Minimap waypoints** by tapping the radar.
- **FPS counter**, switchable in the launcher.
- **No modloader on Android**; native arm64 plugins load with Ultimate ASI
  Loader's rules, Windows `.asi`/CLEO cannot run.
- **Physical controllers** merge into pad 0.

---

## Install and quick checks

1. Install `GTA-SA-Port-1.0.7.apk` over 1.0.6 (same signing key).
2. Open the launcher, tap **Add music**, pick a few MP3s (or OGG/WAV files).
3. Tap **PLAY**, then choose the **User Track Player** radio station.

### Quick checks

- **Adding music:** after **Add music**, **Music folder** should show
  `<game folder>/user/User Tracks`, and that folder should contain the copied
  files. A second import of the same song should create `name (2).mp3`, not
  replace it.
- **Playing music:** the User Track Player station should appear in the radio
  list; Sequential should advance through the songs, and skip should go to
  the next one.
- **Rescan:** add a song with a file manager while the game is closed, start
  the game again; the new song should be in the list.
- **Saves and shadows:** as in 1.0.6.
