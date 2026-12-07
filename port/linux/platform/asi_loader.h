// Plugin loading for the port, from Ultimate ASI Loader's layout
// (https://github.com/ThirteenAG/Ultimate-ASI-Loader).
//
// PC GTA's .asi plugins are 32-bit Windows DLLs: arm64 Android cannot load
// them, and no compatibility layer is built into the APK. What the port takes
// from Ultimate ASI Loader is its discovery and loading rules, for arm64
// plugins instead of x86 ones:
//
//  - a plugin is a shared library (`.so`) whose `InitializeASI` export the
//    loader calls once, after the game folder is known and before the game
//    reads anything, exactly as Ultimate ASI Loader calls a DLL's
//    `InitializeASI`;
//  - plugins are looked for in the game's folder and in `scripts/`, `plugins/`
//    and `update/`, and in their direct sub folders (`LoadRecursively`);
//  - `global.ini`, in the game's folder or in those folders, sets the same
//    `[GlobalSets]` options Ultimate ASI Loader reads: `LoadPlugins`,
//    `LoadFromScriptsOnly`, `LoadRecursively`, `LoadExtraPlugins` and
//    `DebugLog`. Later files win, as there;
//  - a file named `.asi` that is really an arm64 ELF library is loaded too, so
//    a plugin can keep the extension modders expect; a Windows `.asi` is
//    reported and skipped.
//
// A plugin's header is one line of C:
//
//     extern "C" void InitializeASI(void);
//
// The game's own symbols are visible to it, as a Windows ASI plugin sees the
// game's exports.
#pragma once

// Scans and loads the plugins. Called once, after PortSelectDataDirectory and
// the modloader (the working folder is the game's), before the game reads any
// file. Logs what it found; safe to call when there are no plugins.
void PortAsiLoaderInitialise();
