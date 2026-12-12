// win/osw.cpp for Linux: the game's platform layer (skeleton/platform.h's ps* functions, osw.h's and win.h's), its
// entry point and its main loop, on the port's window layer (platform.h: SDL2, or headless).
//
// It follows osw.cpp's logic where that is the game's: WinMain's state machine (start-up splashes, the two movies,
// the front end, the game), psSelectDevice's choice of a video mode, MainWndProc's handling of focus, keys and the
// mouse, gtaTranslateShiftKey, InitUserDirectories' folders and CGamma. What is Windows' only has no counterpart: the
// single-instance event, sticky keys, the multi-monitor dialog, the CPU, OS, DirectX and memory checks, the code
// checksum and the DVD drive search. The movies are osw.cpp's own code (CreateVideoPlayer and the rest, the movie
// states, their pause on focus) on movie/dshow_ffmpeg.cpp's DirectShow (FFmpeg). DirectInput's mouse and pads are
// osw.cpp's own code, on platform/dinput_port.cpp's DirectInput (the window layer's mouse and pads).
#include "platform.h"
#include "asi_loader.h"

#include <windows.h>
#include <d3d9.h>
#include <prerelease/dinput.h>
#include <prerelease/dshow.h>

#include <rwcore.h>
#include <rwplcore.h>

#if defined(__ANDROID__)
#include <SDL_system.h>

#include "samp_game_bridge.h"
#include "Core/ModelIds.h"
#include "Core/Pools.h"
#include "ModelInfo/ModelInfo.h"
#include "Objects/Object.h"
#include "Objects/CutsceneObject.h"
#include "Peds/copped.h"
#include "Peds/population.h"
#endif

#include "../../debug_log.h"

#include <algorithm>
#include <execinfo.h>
#include <fcntl.h>
#include <math.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unwind.h>
#include <unistd.h>
#include <vector>

#include <dlfcn.h>
#include <ucontext.h>

#include "Core/Camera.h"
#include "Vehicles/Vehicle.h"
#include "win/GameState.h"
#include "win/osw.h"
#include "win/win.h"
#include "skeleton/skeleton.h"
#include "skeleton/platform.h"
#include "Core/controllerconfig.h"
#include "Core/Pad.h"
#include "Core/Main.h"
#include "Core/player.h"
#include "Core/World.h"
#include "Peds/PlayerPed.h"
#include "Peds/PedIntelligence.h"
#include "Task/TaskPlayer.h"
#include "FrontEnd/Frontend.h"
#include "FrontEnd/hud.h"
#include "FrontEnd/Radar.h"
#include "Core/dma.h"
#include "FrontEnd/loadingscreen.h"
#include "RwStuff/MemoryMgr.h"
#include "RwStuff/setup.h"
#include "SaveLoad/pcsave.h"
#include "Text/text.h"
#include "Core/FileMgr.h"
#include "Core/Game.h"
#include "Core/Timer.h"
#include "Control/cheat.h"
#include "Control/carctrl.h"
#include "Control/conversations.h"
#include "Control/entryexits.h"
#include "Control/gamelogic.h"
#include "Core/Clock.h"
#include "Maths/Quaternion.h"
#include "ModelInfo/ModelInfo.h"
#include "Renderer/weather.h"
#include "Control/replay.h"
#include "Audio/AudioEngine.h"
#include "Audio/PC/GameAudioEvents.h"
#include "Renderer/PostEffects.h"
#include "Renderer/Streaming.h"

// ---- osw.cpp's globals that other units read (osw.h, win.h) ----

extern "C" {
char **arrayOfVideomode;
D3DGAMMARAMP gammaTable;
D3DGAMMARAMP savedGamma;
}
RwBool dontCreateVideoPlayer;
IUnknown *videoFilter;
IVideoWindow *videoWindow;
IMediaEventEx *mediaEvent;
IMediaControl *mediaControl;
IUnknown *graphBuilder;
bool8 bGammaSaved;
int32 PC_Scratch[4096];
uint32 gGameState;
psGlobalType PsGlobal;
RwUInt32 dwTotalVideoMemory = 256u << 20;  // what GetVideoModeStringArray_ weighs a mode against
RwBool bWindowActive;
RwBool bRWInitialised;
RwBool videoModeNotSelected = TRUE;
RwBool ForegroundApp = TRUE;
static RwBool windowMinimised;
static RwInt32 GcurSelVM = -1;
static RwInt32 nVideoModeListSubSystem = -1;
RwMemoryFunctions memFuncs = {CMemoryMgr::Malloc, CMemoryMgr::Free, CMemoryMgr::Realloc, CMemoryMgr::Calloc};
CGamma gamma;
CJoySticks AllValidWinJoys;
float padY1;
float padX1;
float padY2;
float padX2;

#define PSDINPUT ((LPDIRECTINPUT8A)PSGLOBAL(m_field18))
#define PSMOUSE ((LPDIRECTINPUTDEVICE8A)PSGLOBAL(m_field1c))

CGamma::CGamma() {}
CGamma::~CGamma() {}

// osw.cpp's, on the renderer's D3D9 device (stubs/render_null.cpp): the GL ES 2 renderer's takes a gamma ramp, which
// its swap applies (docs/linux-port.md#gamma); the null renderer has no device, as an adapter with no gamma caps
void CGamma::init()
{
    m_field0 = 1;
    m_field4 = 0.5f;
    m_field8 = -1000.0f;
    m_fieldc = 1000.0f;

    // PC D3D9: GetDeviceCaps' D3DCAPS2_FULLSCREENGAMMA and D3DCAPS2_CANCALIBRATEGAMMA, and RwD3D9GetCaps' DeclTypes
    // without D3DDTCAPS_DEC3N: RWMBR has no packed normals to drop
    int count = RwD3D9GetCurrentD3DDevice() != NULL ? 1 : 0;

    if (!count)
    {
        m_field0 = count;
    }
}

void CGamma::setGamma(float fGamma, bool bApply)
{
    fGamma *= 0.7f;

    if (m_field0)
    {
        m_fieldc = fGamma;

        if (fGamma != m_field8)
        {
            m_field8 = fGamma;
        }
        else if (!bApply)
        {
            return;
        }

        IDirect3DDevice9 *device = (IDirect3DDevice9 *)RwD3D9GetCurrentD3DDevice();

        if (device)
        {
            float exponent = 1.0f - fGamma + 0.2f;

            if (!bGammaSaved)
            {
                bGammaSaved = true;
                ((IDirect3DDevice9 *)RwD3D9GetCurrentD3DDevice())->GetGammaRamp(0, &savedGamma);
            }

            for (int i = 0; i < 256; i++)
            {
                WORD value = (WORD)(pow((i + 1) * (1.0f / 256.0f), exponent) * 65535.0);

                gammaTable.blue[i] = value;
                gammaTable.green[i] = value;
                gammaTable.red[i] = value;
            }

            device->SetGammaRamp(0, D3DSGR_CALIBRATE, &gammaTable);
        }
    }
}

void CJoySticks::ClearJoyInfo(int JoyNumber)
{
    JoyStickNum[JoyNumber].wDeviceID = 0;
    JoyStickNum[JoyNumber].bJoyAttachedToPort = false;
    JoyStickNum[JoyNumber].bZAxisPresent = false;
    JoyStickNum[JoyNumber].bZRotPresent = false;
}

CJoySticks::CJoySticks()
{
    for (int JoyNumber = 0; JoyNumber < 2; JoyNumber++)
        ClearJoyInfo(JoyNumber);
}

// ---- the user's folders: "GTA San Andreas User Files" is the port's user folder (paths.cpp) ----

char *InitUserDirectories()
{
    static char gUserFilesDir[256];
    static char gGalleryDir[256];
    static char gUserTracksDir[256];
    snprintf(gUserFilesDir, sizeof(gUserFilesDir), "%s", PortGameUserDirectory());
    snprintf(gGalleryDir, sizeof(gGalleryDir), "%s/Gallery", gUserFilesDir);
    snprintf(gUserTracksDir, sizeof(gUserTracksDir), "%s/User Tracks", gUserFilesDir);
    mkdir(gGalleryDir, 0755);
    mkdir(gUserTracksDir, 0755);
    return gUserFilesDir;
}

// osw.cpp's registry helpers, on settings.ini's [GTA:San Andreas] (the frame limit's FrameLimit under GTA_FIXES, #4932)
LONG ReadRegistryValue(const char *name, void *data, DWORD *type, DWORD size)
{
    if (!PortSettingsGetString("GTA:San Andreas", name, (char *)data, size))
        return -1;
    if (type)
        *type = 1;  // REG_SZ
    return 0;
}

LONG WriteRegistryString(const char *name, const char *value)
{
    PortSettingsSetString("GTA:San Andreas", name, value);
    return 0;
}

LONG WriteRegistryDword(const char *name, DWORD value)
{
    PortSettingsSetInt("GTA:San Andreas", name, (int)value);
    return 0;
}

// ---- skeleton/platform.h ----

void psWindowSetText(const RwChar *text) { PortWindowSetTitle(text); }
void psErrorMessage(const RwChar *message) { PortWindowMessageBox(true, RsGlobal.appName, message); }
void psWarningMessage(const RwChar *message) { PortWindowMessageBox(false, RsGlobal.appName, message); }

RwBool psCameraBeginUpdate(RwCamera *pCamera)
{
    if (!RwCameraBeginUpdate(Scene.camera)) {
        RsEventHandler(rsACTIVATE, (void *)FALSE);
        return FALSE;
    }
    return TRUE;
}

#if defined(GTA_FIXES)
int32 GetFrameLimit();  // Frontend_PC.cpp's: the menu's frame limit, 0 uncapped (#4932)

// osw.cpp's WaitForFrameLimit (#4932, GTA_FIXES), on CLOCK_MONOTONIC: each frame starts 1000 / limit ms after the one
// before, sleeping to the last millisecond or two and spinning through those; a frame late by more than a frame
// starts the count again; uncapped, no wait; a replay's playback or a beat keeps PC's 30 at most
static void WaitForFrameLimit()
{
    static unsigned long long next;
    int32 limit = GetFrameLimit();

    if ((limit == 0 || limit > RsGlobal.maxFPS) &&
        (CReplay::Mode == REPLAY_MODE_PLAYBACK || AudioEngine.IsBeatInfoPresent()))
        limit = RsGlobal.maxFPS;
    if (limit <= 0) {
        next = 0;
        return;
    }
    unsigned long long period = 1000000000ull / limit;
    unsigned long long now = PortNanoseconds();
    if (next == 0 || (long long)(now - next) > (long long)period)
        next = now;
    for (;;) {
        now = PortNanoseconds();
        long long left = (long long)(next - now);
        if (left <= 0)
            break;
        if (left >= 2000000)
            usleep((useconds_t)((left - 1000000) / 1000));
    }
    next += period;
}
#endif

void psCameraShowRaster(RwCamera *camera)
{
    // the port's: the window system's events read at a frame's present if none were for 100 ms. PC's title fades and
    // loading screens (CLoadingScreen's, GS_START_UP's ten seconds and more at vsync) draw with no message loop, and
    // a Wayland compositor calls a window that doesn't answer its pings for a few seconds not responding (#4742);
    // what was read waits in SDL's queue for MessageLoop, as Windows' messages wait for PeekMessage
    PortWindowKeepAlive("a frame's present");
    PortHangBeat();
#if defined(GTA_FIXES)
    // the limit is kept by WaitForFrameLimit (#4932): vsync only for the loading screens, as with PC's limiter off
    if (CLoadingScreen::IsActive())
#else
    if (FrontEndMenuManager.m_PrefsFrameLimiter || CLoadingScreen::IsActive())
#endif
        RwCameraShowRaster(camera, PSGLOBAL(m_field0), rwRASTERFLIPWAITVSYNC);
    else
        RwCameraShowRaster(camera, PSGLOBAL(m_field0), 0);
}

RwUInt32 psTimer() { return GetTickCount(); }

// PC's (osw.cpp) reads the D3D9 front buffer into a 32-bit image. Here it's the camera raster's, through RenderWare
// (the driver's camera lock reads the back buffer, as D3D9's X8R8G8B8, #4579); the null renderer has none (NULL, as
// before: the gallery's JPegCompressScreen and RwGrabScreen need an image)
RwImage *psGrabScreen(RwCamera *camera)
{
    RwRaster *raster = camera ? RwCameraGetRaster(camera) : NULL;
    RwImage *image;

    if (raster == NULL || RwRasterGetWidth(raster) <= 0 || RwRasterGetHeight(raster) <= 0)
        return NULL;
    image = RwImageCreate(RwRasterGetWidth(raster), RwRasterGetHeight(raster), 32);
    if (image == NULL)
        return NULL;
    RwImageAllocatePixels(image);
    if (!RwImageSetFromRaster(image, raster)) {
        RwImageDestroy(image);
        return NULL;
    }
    return image;
}

void psMouseSetVisibility(RwBool visible) { PortWindowShowCursor(visible != FALSE); }

void psMouseSetPos(RwV2d *pos)
{
    PortWindowWarpMouse((int)pos->x, (int)pos->y);
    PSGLOBAL(lastMousePos).x = (RwReal)(LONG)pos->x;
    PSGLOBAL(lastMousePos).y = (RwReal)(LONG)pos->y;
}

RwChar *psPathnameCreate(const RwChar *srcBuffer)
{
    // the game's paths keep Windows' separator: the file calls resolve it (win32.cpp)
    RwChar *dstBuffer = (RwChar *)CMemoryMgr::Malloc(rwstrlen(srcBuffer) + 1, 0);
    if (dstBuffer) {
        RwChar *charToConvert;
        rwstrcpy(dstBuffer, srcBuffer);
        while ((charToConvert = rwstrchr(dstBuffer, '/')))
            *charToConvert = '\\';
    }
    return dstBuffer;
}

void psPathnameDestroy(RwChar *buffer)
{
    if (buffer)
        RwFree(buffer);
}

RwChar psPathGetSeparator() { return '\\'; }
RwMemoryFunctions *psGetMemoryFunctions() { return &memFuncs; }
RwBool psInstallFileSystem() { return TRUE; }
RwBool psNativeTextureSupport() { return RwD3D9DeviceSupportsDXTTexture(); }
void psTerminate() {}
RwBool psAlwaysOnTop(RwBool) { return TRUE; }

// InitialiseLanguage: the locale's language where Windows' gives the user's and the keyboard layout's
static void InitialiseLanguage()
{
    const char *names[] = {getenv("LC_ALL"), getenv("LC_MESSAGES"), getenv("LANG")};
    const char *locale = "";
    for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (names[i] && *names[i]) {
            locale = names[i];
            break;
        }
    }
    LANGUAGE keyboard = LANGUAGE_ENGLISH;
    if (!strncmp(locale, "fr", 2))
        keyboard = LANGUAGE_FRENCH;
    else if (!strncmp(locale, "de", 2))
        keyboard = LANGUAGE_GERMAN;
    else if (!strncmp(locale, "it", 2))
        keyboard = LANGUAGE_ITALIAN;
    else if (!strncmp(locale, "es", 2))
        keyboard = LANGUAGE_SPANISH;
    // Windows' LANG_ codes, which the movies' choice reads (LANG_FRENCH 0x0c, LANG_GERMAN 0x07, else LANG_ENGLISH 9)
    FrontEndMenuManager.OS_Language = keyboard == LANGUAGE_FRENCH ? 0x0c : keyboard == LANGUAGE_GERMAN ? 0x07 : 0x09;
    FrontEndMenuManager.m_PrefsKeyboardLanguage = keyboard;
    FrontEndMenuManager.m_PrefsLanguage = keyboard == LANGUAGE_SPANISH ? LANGUAGE_SPANISH : LANGUAGE_ENGLISH;
    TheText.Unload(false);
    TheText.Load(false);
}

RwBool psInitialize()
{
    PsGlobal.lastMousePos.y = 0.0f;
    PsGlobal.lastMousePos.x = 0.0f;
    PsGlobal.fullScreen = FALSE;
    PsGlobal.m_field18 = NULL;
    PsGlobal.m_field1c = NULL;
    PsGlobal.m_field20 = NULL;
    PsGlobal.m_field24 = NULL;
    RsGlobal.ps = &PsGlobal;

    CFileMgr::Initialise();
    C_PcSave::SetSaveDirectory(InitUserDirectories());
    InitialiseLanguage();

    gGameState = GS_START_UP;

    FrontEndMenuManager.LoadSettings();
    TheText.Unload(false);
    return TRUE;
}

// ---- video modes ----

RwInt32 j__RwEngineGetNumVideoModes() { return RwEngineGetNumVideoModes(); }

static RwBool FreeVideoModeList()
{
    RwInt32 numModes = RwEngineGetNumVideoModes();
    if (arrayOfVideomode) {
        for (RwInt32 i = 0; i < numModes; i++)
            RwFree(arrayOfVideomode[i]);
        RwFree(arrayOfVideomode);
        arrayOfVideomode = NULL;
    }
    return TRUE;
}

extern "C" char **GetVideoModeStringArray_()
{
    RwVideoMode vm;
    if (arrayOfVideomode) {
        if (nVideoModeListSubSystem == RwEngineGetCurrentSubSystem())
            return arrayOfVideomode;
        FreeVideoModeList();
    }
    nVideoModeListSubSystem = RwEngineGetCurrentSubSystem();
    RwInt32 numModes = RwEngineGetNumVideoModes();
    arrayOfVideomode = (char **)CMemoryMgr::Calloc(numModes, sizeof(char *), 0);
    for (RwInt32 i = 0; i < numModes; i++) {
        RwEngineGetVideoModeInfo(&vm, i);
        // PC lists 4:3, 5:4 and 16:10 modes only; the port lists every full-screen mode of 640x480 and up
        if ((vm.flags & rwVIDEOMODEEXCLUSIVE) && vm.width >= 640 && vm.height >= 480) {
            char *text = (char *)CMemoryMgr::Calloc(100, 1, 0);
            arrayOfVideomode[i] = text;
            rwsprintf(text, "%lu X %lu X %lu", (unsigned long)vm.width, (unsigned long)vm.height,
                      (unsigned long)vm.depth);
        } else
            arrayOfVideomode[i] = NULL;
    }
    return arrayOfVideomode;
}

// PC's RwD3D9ChangeVideoMode resizes the window with SetWindowPos, whose WM_SIZE (sent at once) resizes the camera
// (rsCAMERASIZE) to the mode's size before SetupBackBufferVertex sizes the post effects' front buffer from it. SDL's
// resize comes at the next message loop, and never while full screen, so the camera's resize is done here, as the
// WM_SIZE would; a windowed resize event of the same size then changes nothing. Without it the front buffer kept the
// old mode's size under a larger camera (#4637)
extern "C" void CSettings__SetCurrentVideoMode(RwInt32 Mode)
{
    RwD3D9ChangeVideoMode(Mode);
    RwVideoMode vm;
    if (bRWInitialised && RwEngineGetVideoModeInfo(&vm, RwEngineGetCurrentVideoMode())) {
        RwRect rect = {0, 0, vm.width, vm.height};
        RsEventHandler(rsCAMERASIZE, &rect);
    }
#if defined(GTA_FIXES)
    // Fix from SilentPatch (MIT, by Silent): the heat haze is set up again for the new resolution. PC sets up the post
    // effects before the screen's new size is in RsGlobal, and HeatHazeFXInit, which sizes the haze's scan and render
    // squares by the HUD scale, does nothing while the haze's type is the one it last set up, so after a change of
    // resolution the haze kept the old one's sizes. Here the size comes first and the type is forgotten
    RsGlobal.screenWidth = RwRasterGetWidth(RwCameraGetRaster(Scene.camera));
    RsGlobal.screenHeight = RwRasterGetHeight(RwCameraGetRaster(Scene.camera));
    CPostEffects::m_HeatHazeFXTypeLast = -1;
    CPostEffects::SetupBackBufferVertex();
#else
    CPostEffects::SetupBackBufferVertex();
    RsGlobal.screenWidth = RwRasterGetWidth(RwCameraGetRaster(Scene.camera));
    RsGlobal.screenHeight = RwRasterGetHeight(RwCameraGetRaster(Scene.camera));
#endif
}

RwUInt8 isCurrentModeFullscreen()
{
    RwVideoMode vm;
    RwEngineGetVideoModeInfo(&vm, GcurSelVM);
    return (vm.flags & rwVIDEOMODEEXCLUSIVE) != 0;
}

// osw.cpp's single-monitor path: the front end's resolution if it's a mode, else the first 800x600x32 one
// ---- the start-up selection window (#4686) ----
//
// PC's psSelectDevice shows its device selection dialog (resource 104) only when there's more than one adapter; the
// non-matching builds show it on every start, with the renderer as a third choice. Here it comes before the game's
// window opens, as the window is made for the renderer (GL or Vulkan): PortSelectDevice, from main. The choices are
// saved where osw.cpp keeps its registry values (settings.ini's [GTA:San Andreas]: Renderer, Display), and the mode
// is the menu's resolution (gta_sa.set's, FrontEndMenuManager.m_PrefsResolution), so the next start offers them again.

// stubs/render_null.cpp: the render queue's backends linked in (rq/RQBackend.h, #4685)
bool PortRenderBackendLinked(const char *name);
bool PortRenderBackendSelect(const char *name);

namespace {

// the renderers the Linux port offers (no D3D9: user, 2026-12-01), by the render queue backend's name
const struct
{
    const char *backend;
    const char *label;
} rendererOptions[] = {
#if defined(__APPLE__)
    // macOS: Metal's (#4680); it has no GL ES, and Vulkan only through MoltenVK
    {"metal", "Metal"},
#else
    {"gles2", "OpenGL"},
    {"vulkan", "Vulkan"},
#endif
};

const char SETTINGS_SECTION[] = "GTA:San Andreas";

// the dialog's mode, or -1 when it didn't run: psSelectDevice takes it
RwInt32 dialogMode = -1;
// psSelectDevice changed the menu's resolution to the dialog's: gta_sa.set is saved once WinMain has read the controls
// back from it, since SaveSettings writes the controls too and before that they're still the defaults
bool dialogModeToSave;

// a display's modes, labelled as Resolutions (osw.cpp) labels PC's, with the menu's resolution selected (else 800x600)
void ListDialogModes(PortSelectionDialog *dialog)
{
    PortVideoMode modes[PortSelectionDialog::MAX_ITEMS];
    dialog->numModes = PortWindowGetVideoModes(modes, PortSelectionDialog::MAX_ITEMS);
    dialog->mode = 0;
    for (int i = 0; i < dialog->numModes; i++) {
        float aspect = (float)modes[i].height / modes[i].width;
        const char *kind = aspect == 0.75f || aspect == 0.8f                                 ? " (FULLSCREEN)"
                           : aspect == 0.6f || aspect == 0.625f || aspect == 0.5625f ? " (WIDESCREEN)"
                                                                                       : "";
        snprintf(dialog->modes[i].label, sizeof(dialog->modes[i].label), "%d x %d x %d%s", modes[i].width,
                 modes[i].height, modes[i].depth, kind);
        dialog->modes[i].enabled = true;
        if (modes[i].width == 800 && modes[i].height == 600 && dialog->mode == 0)
            dialog->mode = i;
    }
    if (FrontEndMenuManager.m_PrefsResolutionDisp > 0 && FrontEndMenuManager.m_PrefsResolutionDisp < dialog->numModes)
        dialog->mode = FrontEndMenuManager.m_PrefsResolutionDisp;
}

}  // namespace

// From main, before the game's window: the display, the mode and the renderer, from the window or (headless, one
// renderer as on macOS, or $GTASA_PORT_SELECT=skip) the saved ones. $GTASA_RENDERER names a renderer to select first
// ("gles2", "vulkan"). False for EXIT
bool PortSelectDevice()
{
    static PortSelectionDialog dialog;
    memset(&dialog, 0, sizeof(dialog));
    dialog.listModes = ListDialogModes;

    int display = 0;
    PortSettingsGetInt(SETTINGS_SECTION, "Display", &display);
    dialog.numDisplays = PortWindowGetNumDisplays();
    if (dialog.numDisplays > PortSelectionDialog::MAX_ITEMS)
        dialog.numDisplays = PortSelectionDialog::MAX_ITEMS;
    for (int i = 0; i < dialog.numDisplays; i++) {
        PortWindowGetDisplayName(i, dialog.displays[i].label, sizeof(dialog.displays[i].label));
        dialog.displays[i].enabled = true;
    }
    dialog.display = display >= 0 && display < dialog.numDisplays ? display : 0;
    PortWindowSetDisplay(dialog.display);
    ListDialogModes(&dialog);

    // the launcher's resolution ($GTASA_PORT_VIDEOMODE, "WxH", set by the Android app) picks the mode of that size;
    // without one, an Android build takes the display's largest mode, so the game fills the phone instead of starting
    // at PC's 800x600 in a box on a 20:9 screen
    {
        PortVideoMode modes[PortSelectionDialog::MAX_ITEMS];
        int modeCount = PortWindowGetVideoModes(modes, PortSelectionDialog::MAX_ITEMS);
        const char *wanted = getenv("GTASA_PORT_VIDEOMODE");
        bool found = false;
        if (wanted && *wanted) {
            int width = 0, height = 0;
            if (sscanf(wanted, "%dx%d", &width, &height) == 2) {
                for (int i = 0; i < modeCount && i < dialog.numModes; i++)
                    if (modes[i].width == width && modes[i].height == height) {
                        dialog.mode = i;
                        found = true;
                        break;
                    }
            }
            if (!found)
                fprintf(stderr, "selection: no %s in the display's modes\n", wanted);
        }
#if defined(__ANDROID__)
        if (!found && dialog.numModes > 0)
            dialog.mode = dialog.numModes - 1;
#endif
    }

    char saved[32] = "";
    PortSettingsGetString(SETTINGS_SECTION, "Renderer", saved, sizeof(saved));
    if (getenv("GTASA_RENDERER"))
        snprintf(saved, sizeof(saved), "%s", getenv("GTASA_RENDERER"));
    dialog.renderer = -1;
    dialog.numRenderers = sizeof(rendererOptions) / sizeof(rendererOptions[0]);
    int linkedRenderers = 0;
    for (int i = 0; i < dialog.numRenderers; i++) {
        PortSelectionItem &item = dialog.renderers[i];
        item.enabled = PortRenderBackendLinked(rendererOptions[i].backend);
        if (item.enabled)
            linkedRenderers++;
        snprintf(item.label, sizeof(item.label), "%s%s", rendererOptions[i].label,
                 item.enabled ? "" : " (not in this build)");
        if (item.enabled && (dialog.renderer < 0 || strcmp(saved, rendererOptions[i].backend) == 0))
            dialog.renderer = i;
    }

    // what the last start's renderer said (#4745), or that it never finished starting: RendererStarting still names
    // it, so it stopped the game (a crash in its driver, say)
    PortSettingsGetString(SETTINGS_SECTION, "RendererNote", dialog.note, sizeof(dialog.note));
    char starting[32] = "";
    PortSettingsGetString(SETTINGS_SECTION, "RendererStarting", starting, sizeof(starting));
    for (int i = 0; i < dialog.numRenderers; i++)
        if (strcmp(starting, rendererOptions[i].backend) == 0)
            snprintf(dialog.note, sizeof(dialog.note), "%s stopped the game while starting (a crash in its driver?)",
                     rendererOptions[i].label);

    // a build with one renderer has nothing to choose: macOS, whose only one is Metal, starts directly (user,
    // 2026-12-04, #4682), with the choices the window would have preselected: the saved display, the menu's resolution
    // (gta_sa.set's) else 800x600, full screen on the desktop as every mode is. The menu's Display Setup still changes
    // them. Linux and Windows, with several renderers, keep the window
    const char *select = getenv("GTASA_PORT_SELECT");
    bool skip = (select && strcmp(select, "skip") == 0) || linkedRenderers <= 1;
    if (!skip) {
        // the window waits for the user, which the hang watchdog doesn't count
        PortHangWaitForUser(true);
        bool chosen = PortWindowSelectionDialog(&dialog);
        PortHangWaitForUser(false);
        if (!chosen)
            return false;
    } else if (linkedRenderers <= 1 && getenv("GTASA_PORT_TRACE")) {
        fprintf(stderr, "selection: one renderer linked, no window\n");
    }

    PortSettingsSetInt(SETTINGS_SECTION, "Display", dialog.display);
    PortWindowSetDisplay(dialog.display);
    dialogMode = dialog.numModes > 0 ? dialog.mode : -1;
    if (dialog.renderer >= 0) {
        PortSettingsSetString(SETTINGS_SECTION, "Renderer", rendererOptions[dialog.renderer].backend);
        PortRenderBackendSelect(rendererOptions[dialog.renderer].backend);
    }
    // until the renderer started or said why not (PortRendererStarted, PortRendererStartFailed)
    PortSettingsSetString(SETTINGS_SECTION, "RendererStarting", PortRenderSelected());
    if (getenv("GTASA_PORT_TRACE"))
        fprintf(stderr, "selection: display %d, mode %d, renderer %s\n", dialog.display, dialogMode,
                dialog.renderer >= 0 ? rendererOptions[dialog.renderer].backend : "none");
    return true;
}

// ---- the renderer's start, said (#4745) ----

// The renderer didn't start: what failed, on stderr and in a message box (no black window), with the diagnostics line;
// the game then ends. No other renderer is taken in its place (user, 2026-12-01): the reason is kept for the next
// start's selection window (settings.ini's RendererNote), where the saved renderer stays chosen and the player picks
static void PortRendererStartFailed(const char *why)
{
    PortDiagnosticsPrintLine();
    const char *renderer = strcmp(PortRenderSelected(), "vulkan") == 0  ? "Vulkan"
                           : strcmp(PortRenderSelected(), "metal") == 0 ? "Metal"
                                                                        : "OpenGL";
    char note[256];
    snprintf(note, sizeof(note), "%s didn't start: %s", renderer, why && *why ? why : "(no reason given)");
    PortSettingsSetString(SETTINGS_SECTION, "RendererNote", note);
    PortSettingsSetString(SETTINGS_SECTION, "RendererStarting", "");
    char text[2048];
    snprintf(text, sizeof(text),
             "The %s renderer could not start.\n\n%s\n\nThe graphics drivers for this %d-bit build may be missing "
             "(docs/linux-port.md, Troubleshooting). `gta_sa --diagnose` prints a full report of the system's OpenGL "
             "and Vulkan.",
             renderer, why && *why ? why : "(no reason given)", (int)sizeof(void *) * 8);
    PortWindowMessageBox(true, "GTA: San Andreas", text);
}

// The renderer started: the diagnostics line, and what the selection window says next time (settings.ini's
// RendererNote): that GL ran in software; nothing once the chosen one runs on a GPU
static void PortRendererStarted()
{
    PortDiagnosticsPrintLine();
    char note[256] = "";
    if (strcmp(PortRenderSelected(), "gles2") == 0 && PortDiagnosticsSoftwareGL())
        snprintf(note, sizeof(note), "OpenGL ran in software (%s): no GPU driver?", PortDiagnosticsSoftwareGL());
    PortSettingsSetString(SETTINGS_SECTION, "RendererNote", note);
    PortSettingsSetString(SETTINGS_SECTION, "RendererStarting", "");
}

RwBool psSelectDevice()
{
    RwVideoMode vm;
    if (!RwEngineGetNumSubSystems() || !RwEngineSetSubSystem(RwEngineGetCurrentSubSystem()))
        return FALSE;

    char **modes = GetVideoModeStringArray_();
    RwInt32 numModes = RwEngineGetNumVideoModes();
    if (dialogMode >= 0 && dialogMode < numModes) {
        // the selection window's (#4686), which the menu's resolution then keeps (gta_sa.set)
        GcurSelVM = dialogMode;
        if (FrontEndMenuManager.m_PrefsResolution != dialogMode || FrontEndMenuManager.m_PrefsResolutionDisp != dialogMode) {
            FrontEndMenuManager.m_PrefsResolution = FrontEndMenuManager.m_PrefsResolutionDisp = dialogMode;
            dialogModeToSave = true;
        }
    } else if (FrontEndMenuManager.m_PrefsResolutionDisp > 0 && FrontEndMenuManager.m_PrefsResolutionDisp < numModes &&
        modes[FrontEndMenuManager.m_PrefsResolutionDisp]) {
        FrontEndMenuManager.m_PrefsResolution = FrontEndMenuManager.m_PrefsResolutionDisp;
        GcurSelVM = FrontEndMenuManager.m_PrefsResolutionDisp;
    } else {
        GcurSelVM = -1;
        for (RwInt32 i = 0; i < numModes && GcurSelVM < 0; i++) {
            RwEngineGetVideoModeInfo(&vm, i);
            if (vm.width == 800 && vm.height == 600 && vm.depth == 32 && (vm.flags & rwVIDEOMODEEXCLUSIVE))
                GcurSelVM = i;
        }
        if (GcurSelVM < 0) {
            PortWindowMessageBox(true, "GTA: San Andreas", "Cannot find 800x600x32 video mode");
            return FALSE;
        }
    }
    RwEngineGetVideoModeInfo(&vm, GcurSelVM);
    FrontEndMenuManager.CurrentOption = 0;
    if (!RwEngineSetVideoMode(GcurSelVM))
        return FALSE;
    if (vm.flags & rwVIDEOMODEEXCLUSIVE) {
        RsGlobal.screenWidth = vm.width;
        RsGlobal.screenHeight = vm.height;
        PSGLOBAL(fullScreen) = TRUE;
    }
    RwD3D9EngineSetMultiSamplingLevels(FrontEndMenuManager.m_PrefsAntiAliasing);
    return TRUE;
}

// ---- the movies: osw.cpp's player as it is, on movie/dshow_ffmpeg.cpp's DirectShow ----

RwCamera *PortMainCamera() { return Scene.camera; }

void videoPlayerWaitState(OAFilterState state)
{
    OAFilterState current;

    do
    {
        mediaControl->GetState(10, &current);
    } while (state != current);
}

HRESULT videoPlayerEvent()
{
    long code;
    LONG_PTR param1;
    LONG_PTR param2;
    HRESULT hr = S_OK;

    while (SUCCEEDED(mediaEvent->GetEvent(&code, &param1, &param2, 0)))
    {
        hr = mediaEvent->FreeEventParams(code, param1, param2);

        if (code == EC_COMPLETE)
        {
            switch (gGameState)
            {
            case GS_LOGO_MPEG:
                gGameState = GS_INIT_INTRO_MPEG;
                break;

            case GS_INTRO_MPEG:
                gGameState = GS_INIT_ONCE;
                break;
            }

            mediaEvent->SetNotifyWindow(NULL, 0, 0);
        }
    }

    return hr;
}

HRESULT videoPlayerShow()
{
    RECT rect;
    HRESULT hr;

    GetClientRect((HWND)PSGLOBAL(m_field0), &rect);

    hr = videoWindow->SetWindowPosition(rect.left, rect.top, rect.right, rect.bottom);

    if (SUCCEEDED(hr))
    {
        hr = videoWindow->put_MessageDrain((OAHWND)PSGLOBAL(m_field0));
        SetFocus((HWND)PSGLOBAL(m_field0));
    }

    return hr;
}

void ReleaseVideoPlayer()
{
    if (mediaEvent)
    {
        mediaEvent->Release();
    }

    mediaEvent = NULL;

    if (videoFilter)
    {
        videoFilter->Release();
    }

    videoFilter = NULL;

    if (mediaControl)
    {
        mediaControl->Release();
    }

    mediaControl = NULL;

    if (videoWindow)
    {
        videoWindow->Release();
    }

    videoWindow = NULL;

    if (graphBuilder)
    {
        graphBuilder->Release();
    }

    graphBuilder = NULL;
}

void StopVideoPlayer()
{
    if (mediaControl)
    {
        mediaControl->Stop();
    }

    ReleaseVideoPlayer();
}

void CreateVideoPlayer(int cmdShow, const char *file)
{
    WCHAR wideFile[256];
    HRESULT hr;

    UpdateWindow((HWND)PSGLOBAL(m_field0));

    MultiByteToWideChar(CP_ACP, 0, file, -1, wideFile, 255);

    hr = CoInitialize(NULL);

    if (FAILED(hr))
    {
        return;
    }

    hr = CoCreateInstance(CLSID_FilterGraph, NULL, CLSCTX_INPROC, IID_IGraphBuilder, (void **)&graphBuilder);

    if (FAILED(hr))
    {
        return;
    }

    // osw.cpp calls RenderFile through a slot table of its own (IGraphBuilderSlots), for the original's vtable offset
    hr = ((IGraphBuilder *)graphBuilder)->RenderFile(wideFile, NULL);

    if (FAILED(hr))
    {
        return;
    }

    hr = graphBuilder->QueryInterface(IID_IMediaControl, (void **)&mediaControl);

    if (FAILED(hr))
    {
        return;
    }

    hr = graphBuilder->QueryInterface(IID_IMediaEventEx, (void **)&mediaEvent);

    if (FAILED(hr))
    {
        return;
    }

    hr = graphBuilder->QueryInterface(IID_IMediaSeeking, (void **)&videoFilter);

    if (FAILED(hr))
    {
        return;
    }

    hr = graphBuilder->QueryInterface(IID_IVideoWindow, (void **)&videoWindow);

    if (FAILED(hr))
    {
        return;
    }

    hr = videoWindow->put_Owner((OAHWND)PSGLOBAL(m_field0));

    if (FAILED(hr))
    {
        return;
    }

    hr = videoWindow->put_WindowStyle(WS_CHILD | WS_CLIPSIBLINGS | WS_CLIPCHILDREN);

    if (FAILED(hr))
    {
        return;
    }

    hr = mediaEvent->SetNotifyWindow((OAHWND)PSGLOBAL(m_field0), WM_USER + 13, 0);

    if (FAILED(hr))
    {
        return;
    }

    videoPlayerShow();

    hr = mediaControl->Run();

    if (FAILED(hr))
    {
        return;
    }

    SetFocus((HWND)PSGLOBAL(m_field0));
}

// user32's window calls the player makes: the window layer's window is the screen, and has the focus while it plays
extern "C" BOOL WINAPI UpdateWindow(HWND) { return TRUE; }

extern "C" BOOL WINAPI GetClientRect(HWND, LPRECT rect)
{
    rect->left = 0;
    rect->top = 0;
    PortWindowGetDrawableSize((int *)&rect->right, (int *)&rect->bottom);
    return TRUE;
}

extern "C" HWND WINAPI SetFocus(HWND window) { return window; }

// MainWndProc's WM_ACTIVATEAPP, its movie part: a movie pauses while the window is away and plays on when it's back;
// going away while full screen at start-up means no movies
static void ActivateMovie(bool active)
{
    switch (gGameState)
    {
    case GS_START_UP:
        if (!active && PSGLOBAL(fullScreen))
        {
            dontCreateVideoPlayer = TRUE;
        }

        break;

    case GS_LOGO_MPEG:
    case GS_INTRO_MPEG:
    {
        OAFilterState state;

        // the port's: osw.cpp asks a graph that couldn't be made (mediaControl NULL) too
        if (!mediaControl)
        {
            break;
        }

        mediaControl->GetState(10, &state);

        if (!active)
        {
            if (state == 2 && mediaControl)
            {
                if (mediaControl->Pause())
                {
                    OutputDebugStringA("Failed to pause the MPEG");
                }
                else
                {
                    videoPlayerWaitState(1);
                }
            }
        }
        else
        {
            videoPlayerShow();

            if (state != 2 && mediaControl)
            {
                if (mediaControl->Run())
                {
                    OutputDebugStringA("Failed to run the MPEG");
                }
                else
                {
                    videoPlayerWaitState(2);
                    SetFocus((HWND)PSGLOBAL(m_field0));
                }
            }
        }

        break;
    }
    }
}

// ---- focus, input ----

bool IsForeground() { return ForegroundApp != FALSE; }
bool isForegroundWindow() { return ForegroundApp != FALSE; }

// ---- DirectInput: osw.cpp's, as it is, on platform/dinput_port.cpp ----

HRESULT unused_DiCreate8()
{
    HRESULT hr;

    if (!PSGLOBAL(m_field18))
    {
        hr = DirectInput8Create(NULL, DIRECTINPUT_VERSION, IID_IDirectInput8A, &PSGLOBAL(m_field18), NULL);

        if (FAILED(hr))
        {
            return hr;
        }
    }

    return S_OK;
}

long DInput_InitMouseDevice(bool exclusive)
{
    HRESULT hr;
    DWORD flags;

    if (exclusive)
    {
        flags = DISCL_FOREGROUND | DISCL_EXCLUSIVE;
    }
    else
    {
        flags = DISCL_FOREGROUND | DISCL_NONEXCLUSIVE;
    }

    hr = PSDINPUT->CreateDevice(GUID_SysMouse, (LPDIRECTINPUTDEVICE8A *)&PSGLOBAL(m_field1c), NULL);

    if (FAILED(hr))
    {
        return hr;
    }

    hr = PSMOUSE->SetDataFormat(&c_dfDIMouse2);

    if (FAILED(hr))
    {
        return hr;
    }

    hr = PSMOUSE->SetCooperativeLevel((HWND)PSGLOBAL(m_field0), flags);

    if (FAILED(hr))
    {
        return hr;
    }

    PSMOUSE->Acquire();

    return S_OK;
}

int CapturePad(unsigned int padID)
{
    DIJOYSTATE2 state;
    LPDIRECTINPUTDEVICE8A *pad = NULL;
    HRESULT hr;

    if (padID == 0)
    {
        pad = (LPDIRECTINPUTDEVICE8A *)&PSGLOBAL(m_field20);
    }
    else if (padID == 1)
    {
        pad = (LPDIRECTINPUTDEVICE8A *)&PSGLOBAL(m_field24);
    }

    if (!*pad)
    {
        return 0;
    }

    hr = (*pad)->Poll();

    if (FAILED(hr))
    {
        hr = (*pad)->Acquire();

        while (hr == DIERR_INPUTLOST)
        {
            hr = (*pad)->Acquire();
        }

        if (FAILED(hr))
        {
            return hr;
        }

        hr = (*pad)->Poll();

        if (FAILED(hr))
        {
            return hr;
        }
    }

    hr = (*pad)->GetDeviceState(sizeof(DIJOYSTATE2), &state);

    if (FAILED(hr))
    {
        return hr;
    }

    if (ControlsManager.m_bJoyJustInitialised == true)
    {
        ControlsManager.m_OldJoyState = state;
        ControlsManager.m_NewJoyState = state;
        ControlsManager.m_bJoyJustInitialised = false;
    }
    else
    {
        ControlsManager.m_OldJoyState = ControlsManager.m_NewJoyState;
        ControlsManager.m_NewJoyState = state;
    }

    RsPadEventHandler(rsPADBUTTONUP, &padID);

    if (*pad)
    {
        padX1 = state.lX * 0.0005f;
        padY1 = state.lY * 0.0005f;

        DWORD pov = state.rgdwPOV[0];

        if (LOWORD(pov) != 0xffff)
        {
            float degrees = pov * 0.01f;
            float angle = degrees * 0.017453292f;

            padX1 = sinf(angle);
            padY1 = cosf(angle) * -1.0f;
        }

        if (AllValidWinJoys.JoyStickNum[padID].bZRotPresent && AllValidWinJoys.JoyStickNum[padID].bZAxisPresent)
        {
            padX2 = state.lZ * 0.0005f;
            padY2 = state.lRz * 0.0005f;
        }
    }

    padID = CPad::GetMapPadOneToPadTwo() != 0;

    RsPadEventHandler(rsPADBUTTONUP, &padID);
    RsPadEventHandler(rsPADBUTTONDOWN, &padID);

    padID = CPad::GetMapPadOneToPadTwo() != 0;

    CPad *pPad = CPad::GetPad(padID);

    if (fabs(padX1) > 0.3f)
    {
        if (FrontEndMenuManager.m_PrefsJoyLeftXInvert)
        {
            padX1 = -padX1;
        }

        if (!FrontEndMenuManager.m_PrefsJoyLeftAxisInvert)
        {
            pPad->PCTempJoyState.LeftStickX = padX1 * PAD_STICK_RANGE;
        }
        else
        {
            pPad->PCTempJoyState.LeftStickY = padX1 * PAD_STICK_RANGE;
        }
    }

    if (fabs(padY1) > 0.3f)
    {
        if (FrontEndMenuManager.m_PrefsJoyLeftYInvert)
        {
            padY1 = -padY1;
        }

        if (!FrontEndMenuManager.m_PrefsJoyLeftAxisInvert)
        {
            pPad->PCTempJoyState.LeftStickY = padY1 * PAD_STICK_RANGE;
        }
        else
        {
            pPad->PCTempJoyState.LeftStickX = padY1 * PAD_STICK_RANGE;
        }
    }

    if (fabs(padX2) > 0.3f)
    {
        if (FrontEndMenuManager.m_PrefsJoyRightXInvert)
        {
            padX2 = -padX2;
        }

        if (!FrontEndMenuManager.m_PrefsJoyRightAxisInvert)
        {
            pPad->PCTempJoyState.RightStickX = padX2 * PAD_STICK_RANGE;
        }
        else
        {
            pPad->PCTempJoyState.RightStickY = padX2 * PAD_STICK_RANGE;
        }
    }

    if (fabs(padY2) > 0.3f)
    {
        if (FrontEndMenuManager.m_PrefsJoyRightYInvert)
        {
            padY2 = -padY2;
        }

        if (!FrontEndMenuManager.m_PrefsJoyRightAxisInvert)
        {
            pPad->PCTempJoyState.RightStickY = padY2 * PAD_STICK_RANGE;
        }
        else
        {
            pPad->PCTempJoyState.RightStickX = padY2 * PAD_STICK_RANGE;
        }
    }

    return 0;
}

HRESULT diPadSetRanges(LPDIRECTINPUTDEVICE8A pad, DWORD padNum)
{
    DIPROPRANGE range;
    DIDEVICEOBJECTINSTANCEA instance;

    instance.dwSize = sizeof(instance);
    range.diph.dwSize = sizeof(DIPROPRANGE);
    range.diph.dwHeaderSize = sizeof(DIPROPHEADER);
    range.diph.dwHow = DIPH_BYOFFSET;
    range.diph.dwObj = DIJOFS_X;
    range.lMin = -2000;
    range.lMax = 2000;

    if (pad && SUCCEEDED(pad->GetObjectInfo(&instance, DIJOFS_X, DIPH_BYOFFSET)))
    {
        if (FAILED(pad->SetProperty(DIPROP_RANGE, &range.diph)))
        {
            return 1;
        }
    }

    range.diph.dwObj = DIJOFS_Y;

    if (pad && SUCCEEDED(pad->GetObjectInfo(&instance, DIJOFS_Y, DIPH_BYOFFSET)))
    {
        if (FAILED(pad->SetProperty(DIPROP_RANGE, &range.diph)))
        {
            return 1;
        }
    }

    range.diph.dwObj = DIJOFS_Z;

    if (pad && SUCCEEDED(pad->GetObjectInfo(&instance, DIJOFS_Z, DIPH_BYOFFSET)))
    {
        if (FAILED(pad->SetProperty(DIPROP_RANGE, &range.diph)))
        {
            return 1;
        }

        AllValidWinJoys.JoyStickNum[padNum].bZAxisPresent = true;
    }

    range.diph.dwObj = DIJOFS_RZ;

    if (pad && SUCCEEDED(pad->GetObjectInfo(&instance, DIJOFS_RZ, DIPH_BYOFFSET)))
    {
        if (FAILED(pad->SetProperty(DIPROP_RANGE, &range.diph)))
        {
            return 1;
        }

        AllValidWinJoys.JoyStickNum[padNum].bZRotPresent = true;
    }

    return 0;
}

long DInput8_GetMouseState(DIMOUSESTATE2 *state)
{
    HRESULT hr;

    if (!PSMOUSE)
    {
        return 1;
    }

    ZeroMemory(state, 20);

    hr = PSMOUSE->GetDeviceState(20, state);

    if (FAILED(hr))
    {
        hr = PSMOUSE->Acquire();

        while (hr == DIERR_INPUTLOST)
        {
            hr = PSMOUSE->Acquire();
        }

        ZeroMemory(state, 20);

        return PSMOUSE->GetDeviceState(20, state);
    }

    return S_OK;
}

void DIReleaseMouse()
{
    if (PSMOUSE)
    {
        PSMOUSE->Unacquire();
        PSMOUSE->Release();
        PSGLOBAL(m_field1c) = NULL;
    }
}

// osw.cpp has it as diPadEnum's static; the port keeps it at file scope so that a hot-plug's enumeration
// (ReenumeratePads) starts again from pad 0
static RwInt32 nPadsEnumerated; // real name unknown: named from its use in diPadEnum (was unk_c92468)

BOOL CALLBACK diPadEnum(LPCDIDEVICEINSTANCEA instance, LPVOID context)
{
    LPDIRECTINPUTDEVICE8A *pad = NULL;

    if (nPadsEnumerated == 0)
    {
        pad = (LPDIRECTINPUTDEVICE8A *)&PSGLOBAL(m_field20);
    }
    else if (nPadsEnumerated == 1)
    {
        pad = (LPDIRECTINPUTDEVICE8A *)&PSGLOBAL(m_field24);
    }

    if (!PSDINPUT->CreateDevice(instance->guidInstance, pad, NULL))
    {
        if ((*pad)->SetDataFormat(&c_dfDIJoystick2))
        {
            (*pad)->Release();
            return DIENUM_CONTINUE;
        }

        nPadsEnumerated++;

        if ((*pad)->SetCooperativeLevel((HWND)PSGLOBAL(m_field0), DISCL_FOREGROUND | DISCL_NONEXCLUSIVE))
        {
            (*pad)->Release();
            return DIENUM_CONTINUE;
        }

        return nPadsEnumerated != 2;
    }

    return DIENUM_CONTINUE;
}

HRESULT initPads()
{
    HRESULT hr;

    hr = PSDINPUT->EnumDevices(DI8DEVCLASS_GAMECTRL, diPadEnum, NULL, DIEDFL_ATTACHEDONLY);

    if (hr)
    {
        return hr;
    }

    if (PSGLOBAL(m_field20))
    {
        hr = diPadSetRanges((LPDIRECTINPUTDEVICE8A)PSGLOBAL(m_field20), 0);

        if (PSGLOBAL(m_field24))
        {
            hr = diPadSetRanges((LPDIRECTINPUTDEVICE8A)PSGLOBAL(m_field24), 1);
        }

        return 0;
    }

    return 1;
}

void diPadInit()
{
    DIPROPDWORD property;
    DIDEVCAPS caps;

    int i = 0;
    while (i < 2)
    {
        AllValidWinJoys.ClearJoyInfo(i);
        i++;
    }

    initPads();

    if (PSGLOBAL(m_field20))
    {
        AllValidWinJoys.JoyStickNum[0].bJoyAttachedToPort = true;

        caps.dwSize = sizeof(caps);
        ((LPDIRECTINPUTDEVICE8A)PSGLOBAL(m_field20))->GetCapabilities(&caps);

        property.diph.dwSize = sizeof(DIPROPDWORD);
        property.diph.dwHeaderSize = sizeof(DIPROPHEADER);
        property.diph.dwObj = 0;
        property.diph.dwHow = 0;

        ((LPDIRECTINPUTDEVICE8A)PSGLOBAL(m_field20))->GetProperty(DIPROP_VIDPID, &property.diph);

        AllValidWinJoys.JoyStickNum[0].wVendorID = LOWORD(property.dwData);
        AllValidWinJoys.JoyStickNum[0].wProductID = HIWORD(property.dwData);

        ControlsManager.InitDefaultControlConfigJoyPad(32);
    }

    if (PSGLOBAL(m_field24))
    {
        ((LPDIRECTINPUTDEVICE8A)PSGLOBAL(m_field24))->GetProperty(DIPROP_VIDPID, &property.diph);

        AllValidWinJoys.JoyStickNum[1].wVendorID = LOWORD(property.dwData);
        AllValidWinJoys.JoyStickNum[1].wProductID = HIWORD(property.dwData);
        AllValidWinJoys.JoyStickNum[1].bJoyAttachedToPort = true;
    }
}

// ---- hot-plug (#4641; the port's: PC finds its pads once, in WinMain) ----

// What WinMain does after diPadInit, for the joypad's bindings: gta_sa.set's, as ControlsManager.LoadSettings reads
// them. Only the JOY_STICK column is taken from the file (the keys and the mouse stay as they are now); a file with
// no joypad binding at all (saved while no pad was plugged in) leaves InitDefaultControlConfigJoyPad's defaults.
#if defined(__ANDROID__)
static void EnsureTouchDPadBindings();
#endif
static void ReloadSavedPadBindings()
{
    static CControllerConfig now[NUM_OF_CONTROLLER_ACTIONS][MAX_WAYS_OF_CONTROL];
    memcpy(now, ControlsManager.ConfigurationForAction, sizeof(now));

    bool loaded = false;
    CFileMgr::SetDirMyDocuments();
    s_native file = CFileMgr::OpenFile("gta_sa.set", "rb");
    if (file) {
        loaded = ControlsManager.LoadSettings(file);
        CFileMgr::CloseFile(file);
    }
    CFileMgr::SetDir("");

    int saved = 0;
    for (int action = 0; action < NUM_OF_CONTROLLER_ACTIONS; action++) {
        if (ControlsManager.ConfigurationForAction[action][JOY_STICK].m_uiActionInitiator != NO_JOYBUTTONS)
            saved++;
    }
    if (!loaded || !saved) {
        memcpy(ControlsManager.ConfigurationForAction, now, sizeof(now));
    } else {
        for (int action = 0; action < NUM_OF_CONTROLLER_ACTIONS; action++) {
            for (int type = KEYBOARD; type < MAX_WAYS_OF_CONTROL; type++) {
                if (type != JOY_STICK)
                    ControlsManager.ConfigurationForAction[action][type] = now[action][type];
            }
        }
    }
    fprintf(stderr, "pads: %s\n",
            saved && loaded ? "the joypad bindings saved in gta_sa.set" : "the default joypad bindings");
#if defined(__ANDROID__)
    EnsureTouchDPadBindings();
#endif
}

#if defined(__ANDROID__)
// The phone's overlay has a D-pad and no keyboard, so its right and left arrows are
// the only way to answer a conversation (a girlfriend's invitation, a story prompt):
// the game's CONVERSATION_YES/NO actions. A gta_sa.set copied from a PC may bind the
// pad differently or not at all, or restore the mouse's bindings, so the D-pad's own
// bindings are put back after every settings load and pad re-enumeration.
static void EnsureTouchDPadBindings()
{
    ControlsManager.SetControllerKeyAssociatedWithAction(CONVERSATION_YES, JOYBUTTON_FOURTEEN, JOY_STICK);
    ControlsManager.SetControllerKeyAssociatedWithAction(CONVERSATION_NO, JOYBUTTON_SIXTEEN, JOY_STICK);
    ControlsManager.SetControllerKeyAssociatedWithAction(GROUP_CONTROL_FWD, JOYBUTTON_THIRTEEN, JOY_STICK);
    ControlsManager.SetControllerKeyAssociatedWithAction(GROUP_CONTROL_BWD, JOYBUTTON_FIFTHTEEN, JOY_STICK);
    ControlsManager.SetControllerKeyAssociatedWithAction(VEHICLE_RADIO_STATION_UP, JOYBUTTON_THIRTEEN, JOY_STICK);
    ControlsManager.SetControllerKeyAssociatedWithAction(VEHICLE_RADIO_STATION_DOWN, JOYBUTTON_FIFTHTEEN, JOY_STICK);
}
#endif

// SDL saw a pad plugged in or unplugged: PC's pads are found again as WinMain finds them (diPadInit, which gives a
// new pad 0 InitDefaultControlConfigJoyPad's defaults), then the saved bindings are put back over the defaults
static void ReenumeratePads()
{
    if (!PSDINPUT)
        return;
    LPDIRECTINPUTDEVICE8A *slots[] = {(LPDIRECTINPUTDEVICE8A *)&PSGLOBAL(m_field20),
                                      (LPDIRECTINPUTDEVICE8A *)&PSGLOBAL(m_field24)};
    for (int i = 0; i < 2; i++) {
        if (*slots[i]) {
            (*slots[i])->Unacquire();
            (*slots[i])->Release();
            *slots[i] = NULL;
        }
    }
    nPadsEnumerated = 0;
    diPadInit();
    ReloadSavedPadBindings();

    // nothing held over from a pad that's gone: its buttons as released, its POV centred
    memset(&ControlsManager.m_OldJoyState, 0, sizeof(ControlsManager.m_OldJoyState));
    memset(&ControlsManager.m_NewJoyState, 0, sizeof(ControlsManager.m_NewJoyState));
    for (int i = 0; i < 4; i++)
        ControlsManager.m_OldJoyState.rgdwPOV[i] = ControlsManager.m_NewJoyState.rgdwPOV[i] = 0xffffffff;
    CPad::GetPad(0)->Clear(false, true);
    CPad::GetPad(1)->Clear(false, true);
    fprintf(stderr, "pads: %d attached\n", (PSGLOBAL(m_field20) != NULL) + (PSGLOBAL(m_field24) != NULL));
}

char *getDvdGamePath() { return NULL; }

extern "C" void gtaTranslateShiftKey(RsKeyCodes *ck, int down)
{
    (void)down;
    *ck = PortWindowIsShiftDown(false) ? rsLSHIFT : rsNULL;
    if (*ck != rsNULL)
        RsKeyboardEventHandler(rsKEYDOWN, ck);
    *ck = PortWindowIsShiftDown(true) ? rsRSHIFT : rsNULL;
    if (*ck != rsNULL)
        RsKeyboardEventHandler(rsKEYDOWN, ck);
    *ck = !PortWindowIsShiftDown(false) ? rsLSHIFT : rsNULL;
    if (*ck != rsNULL)
        RsKeyboardEventHandler(rsKEYUP, ck);
    *ck = !PortWindowIsShiftDown(true) ? rsRSHIFT : rsNULL;
    if (*ck != rsNULL)
        RsKeyboardEventHandler(rsKEYUP, ck);
}

// MainWndProc's cases, for the window layer's events
static void HandleEvent(const PortEvent &event)
{
    switch (event.type) {
    case PORT_EVENT_QUIT:
        RsGlobal.quit = TRUE;
        break;
    case PORT_EVENT_FOCUS:
        if (getenv("GTASA_PORT_TRACE"))
            fprintf(stderr, "SDL2: focus %s\n", event.down ? "gained" : "lost");  // #4681
        if (!event.down) {
            AudioEngine.PauseAllSounds();
            ForegroundApp = FALSE;
            RsEventHandler(rsACTIVATE, (void *)FALSE);
        } else {
            AudioEngine.ResumeAllSounds();
            PortWindowShowCursor(false);
            RsEventHandler(rsACTIVATE, (void *)TRUE);
            CGame::InitAfterLostFocus();
            ForegroundApp = TRUE;
        }
        CPad::GetPad(0)->Clear(false, true);
        CPad::GetPad(1)->Clear(false, true);
        ActivateMovie(event.down);
        break;
    case PORT_EVENT_MINIMISED:
        windowMinimised = event.down;
        break;
    case PORT_EVENT_RESIZE:
        if (bRWInitialised && event.x > 0 && event.y > 0) {
            RwRect rect = {0, 0, event.x, event.y};
            RsEventHandler(rsCAMERASIZE, &rect);
        }
        break;
    case PORT_EVENT_KEY: {
        RsKeyCodes ck = (RsKeyCodes)event.key;
        if (ck != rsNULL)
            RsKeyboardEventHandler(event.down ? rsKEYDOWN : rsKEYUP, &ck);
        else
            gtaTranslateShiftKey(&ck, event.down);
        break;
    }
    case PORT_EVENT_MOUSE_MOVE:
        FrontEndMenuManager.WinMousePosX = event.x;
        FrontEndMenuManager.WinMousePosY = event.y;
        break;
    case PORT_EVENT_PADS_CHANGED:
        ReenumeratePads();
        break;
    default:
        break;
    }
}

void MessageLoop()
{
    PortEvent event;
    PortHangBeat();
    while (PortWindowPollEvent(&event))
        HandleEvent(event);

    // what DirectShow's threads do while a movie plays, and their message to the notify window: MainWndProc's
    // WM_USER + 13
    if (PortDirectShowPump() == WM_USER + 13)
    {
        if (gGameState == GS_INTRO_MPEG || gGameState == GS_LOGO_MPEG)
        {
            videoPlayerEvent();
        }
    }
}

// user32's cursor calls (windows.h's subset): the window's client area is the screen
extern "C" BOOL WINAPI ClientToScreen(HWND, LPPOINT) { return TRUE; }

extern "C" BOOL WINAPI SetCursorPos(int x, int y)
{
    PortWindowWarpMouse(x, y);
    return TRUE;
}

extern "C" int WINAPI ShowCursor(BOOL show)
{
    PortWindowShowCursor(show != FALSE);
    return show ? 0 : -1;
}

// The map screen, noted by its input handler (Frontend.cpp's SCR_MAP case) so the
// touch overlay can give Circle its waypoint meaning there: the screen itself is
// private to CMenuManager, and the handler runs once a frame while it is open.
static unsigned long long s_mapScreenTime;

extern "C" void PortNoteMapScreen(void) { __atomic_store_n(&s_mapScreenTime, PortNanoseconds(), __ATOMIC_RELAXED); }

static bool PortIsMapScreen(void)
{
    unsigned long long noted = __atomic_load_n(&s_mapScreenTime, __ATOMIC_RELAXED);
    return noted != 0 && PortNanoseconds() - noted < 250000000ULL;
}

// Whether the game is waiting for the player's yes/no answer to a conversation.
// The PC pad answers it with D-pad right (yes) and left (no); the touch overlay
// shows those two arrows as YES/NO while this is true.
static bool PortConversationPrompt()
{
    for (int i = 0; i < NUM_CONVERSATIONS; i++) {
        CConversationForPed &conversation = CConversations::m_aConversations[i];
        if (!conversation.m_pPed || !conversation.m_bEnabled)
            continue;
        if (conversation.m_Status != CConversationForPed::STATUS_PED_SPEAKING &&
            conversation.m_Status != CConversationForPed::STATUS_WAITINGFORINPUT)
            continue;
        if (conversation.m_CurrentNode < 0 || conversation.m_CurrentNode >= NUM_CONVERSATION_NODES)
            continue;
        const CConversationNode &node = CConversations::m_aNodes[conversation.m_CurrentNode];
        if (node.m_NodeYes >= 0 || node.m_NodeNo >= 0)
            return true;
    }
    return false;
}

// The minimap's tap, as mobile San Andreas has: a touch on the radar sets the
// waypoint, and a second one clears it. The UI thread only records the point
// (PortRadarTap, main.c's JNI); the game thread places the blip in PortRadarTick,
// next to the radar state it changes.
static volatile float s_radarTapX, s_radarTapY;  // 0 to 1 across the screen
static volatile int s_radarTapPending;

extern "C" void PortRadarTap(float x, float y)
{
    s_radarTapX = x;
    s_radarTapY = y;
    __atomic_store_n(&s_radarTapPending, 1, __ATOMIC_SEQ_CST);
}

// The game calls this once a frame, after the scripts and the game logic
// (Core/Game.cpp, next to PortMissionTick).
extern "C" void PortRadarTick(void)
{
    if (!__atomic_exchange_n(&s_radarTapPending, 0, __ATOMIC_SEQ_CST))
        return;

    // the map screen has its own cursor and waypoint button, and a menu or a
    // load must not take a stray tap
    if (FrontEndMenuManager.m_MainMenu || FrontEndMenuManager.DisplayingMap || CLoadingScreen::IsActive())
        return;

    // the radar disc, as CRadar::TransformRadarPointToScreenSpace draws it
    float width = SCALE_HUD_X(RADAR_WIDTH);
    float height = SCALE_HUD_Y(RADAR_HEIGHT);
    float centreX = 0.5f * width + SCALE_HUD_X(RADAR_LEFT);
    float centreY = HUD_BOTTOM_Y(RADAR_TOP_FROM_BOTTOM) + 0.5f * height;
    float screenX = s_radarTapX * RsGlobal.screenWidth;
    float screenY = s_radarTapY * RsGlobal.screenHeight;
    CVector2D radarPt((screenX - centreX) / (0.5f * width), (centreY - screenY) / (0.5f * height));

    if (radarPt.MagnitudeSqr() > 1.0f)
        return;  // not on the minimap

    CRadar::LimitRadarPoint(radarPt);
    CVector2D world;
    CRadar::TransformRadarPointToRealWorldSpace(world, radarPt);

    if (FrontEndMenuManager.m_field2c) {
        AudioEngine.ReportFrontendAudioEvent(AUDIO_EVENT_FRONTEND_BACK, 0.0f, 1.0f);
        CRadar::ClearBlip(FrontEndMenuManager.m_field2c);
        FrontEndMenuManager.m_field2c = 0;
        fprintf(stderr, "radar: waypoint cleared at the minimap\n");
    } else {
        AudioEngine.ReportFrontendAudioEvent(AUDIO_EVENT_FRONTEND_SELECT, 0.0f, 1.0f);
        FrontEndMenuManager.m_field2c =
            CRadar::SetCoordBlip(BLIPTYPE_COORDS, CVector(world.x, world.y, 0.0f), 0, BLIPDISPLAY_BLIPONLY, "CODEWAY");
        CRadar::SetBlipSprite(FrontEndMenuManager.m_field2c, RADAR_SPRITE_WAYPOINT);
        fprintf(stderr, "radar: waypoint at %.1f %.1f\n", world.x, world.y);
    }
}

#if defined(__ANDROID__)
// GameActivity's onPause and onResume (main.c's JNI), on the UI thread. The render
// queue's thread must let go of the GL context before Android destroys the window's
// surface, and take the new surface when the activity comes back: a context left
// bound to the destroyed surface draws into nothing, and the game shows black.
extern "C" int IsAndroidPaused;
extern "C" int AndroidPausedAck;
extern "C" int skipFrame;
// the render queue (glue/rwmbr_os.cpp): wakes its thread from its wait
void PortRenderQueueWake();

extern "C" void PortAndroidActivityPaused(int paused)
{
    if (paused)
    {
        __atomic_store_n(&IsAndroidPaused, 1, __ATOMIC_SEQ_CST);
        PortRenderQueueWake();
        // wait (bounded) for the render queue's thread to release the context: Android
        // destroys the surface on the UI thread once this returns
        for (int i = 0; i < 100; i++)
        {
            if (__atomic_load_n(&AndroidPausedAck, __ATOMIC_SEQ_CST))
                break;
            usleep(5000);
        }
        if (getenv("GTASA_PORT_TRACE"))
            fprintf(stderr, "android: paused, context %s\n",
                    __atomic_load_n(&AndroidPausedAck, __ATOMIC_SEQ_CST) ? "released" : "still bound");
    }
    else
    {
        // the game itself is foreground again even if the window's focus event is late:
        // the loop draws only while ForegroundApp is set
        ForegroundApp = TRUE;
        __atomic_store_n(&IsAndroidPaused, 0, __ATOMIC_SEQ_CST);
        // the first frame back is not presented (the surface was just recreated)
        skipFrame = 1;
        PortRenderQueueWake();
        if (getenv("GTASA_PORT_TRACE"))
            fprintf(stderr, "android: resumed\n");
    }
}
#endif

// ---- the entry point: osw.cpp's WinMain ----

// $GTASA_PORT_RATE: once a real second in play, the frames drawn and how far the game's clock went in that second
// (CTimer::m_snTimeInMilliseconds, clipped as the world sees it, and the unclipped one), to tell a low frame rate from
// a clock that runs slow (#4645)
bool portRateTrace;
unsigned long long portRateQueueWait, portRateCdWait, portRateCdBytes;
unsigned portRateQueueFlushes, portRateQueueFinishes, portRateCdReads;

unsigned long long PortNanoseconds()
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 1000000000ull + now.tv_nsec;
}

// a frame of 100 ms or longer, real time (the time step can't tell: it's 0 in the menu, clipped in play): what the
// main thread waited on in it, the render queue's thread and the CD stream, and how much it read (#4681)
static void TraceLongFrame(bool afterAway)
{
    static unsigned long long frameStart, queueWait, cdWait, cdBytes;
    static unsigned queueFlushes, queueFinishes, cdReads;
    unsigned long long now = PortNanoseconds();
    if (frameStart && !afterAway && now - frameStart >= 100000000ull)
        fprintf(stderr,
                "rate: long frame %.0f ms%s: waited %.0f ms on the render queue (%u flushes, %u finishes), %.0f ms on "
                "the CD stream (%u reads, %.0f KB)\n",
                (now - frameStart) / 1e6, FrontEndMenuManager.m_field5c ? " in the menu" : "",
                (portRateQueueWait - queueWait) / 1e6, portRateQueueFlushes - queueFlushes,
                portRateQueueFinishes - queueFinishes, (portRateCdWait - cdWait) / 1e6, portRateCdReads - cdReads,
                (portRateCdBytes - cdBytes) / 1024.0);
    frameStart = now;
    queueWait = portRateQueueWait;
    queueFlushes = portRateQueueFlushes;
    queueFinishes = portRateQueueFinishes;
    cdWait = portRateCdWait;
    cdReads = portRateCdReads;
    cdBytes = portRateCdBytes;
}

// the rate trace's time with the window away (unfocused): since when (0 while it's there), and how long it was away
// in all since the last rate line
static unsigned long long windowAwaySince, windowAway;

static void TraceGameRate()
{
    static uint64 start;
    static uint32 frames, gameStart, nonClippedStart;
    // while the window is away osw.cpp's loop draws nothing (WinMain sleeps 100 ms a turn), and the game opens its
    // menu when it's back (CGame::InitAfterLostFocus): said as such, and the second it fell in started again, rather
    // than counted as a second of a few frames (the user's single-digit "fps" in the menu, #4681)
    bool afterAway = windowAway != 0;
    if (afterAway) {
        if (start)
            fprintf(stderr, "rate: the window was away %.1f s (no frames drawn while it is, as on PC)\n",
                    windowAway / 1e9);
        windowAway = 0;
        start = 0;
    }
    // each frame's length (its unclipped time step) by Idle's MIN_FRAME_TIME of 14 ms: under 2 ms, 2-14 ms, 14 ms or
    // longer (#4654)
    static uint32 lastFrame, shortFrames, midFrames, longFrames;
    if (CTimer::m_FrameCounter != lastFrame) {
        lastFrame = CTimer::m_FrameCounter;
        TraceLongFrame(afterAway);
        float frameMs = CTimer::ms_fTimeStepNonClipped * 20.0f;
        if (frameMs < 2.0f)
            shortFrames++;
        else if (frameMs < 14.0f)
            midFrames++;
        else
            longFrames++;
    }
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!start) {
        start = now.QuadPart;
        gameStart = CTimer::m_snTimeInMilliseconds;
        nonClippedStart = CTimer::m_snTimeInMillisecondsNonClipped;
        frames = CTimer::m_FrameCounter;
        return;
    }
    double real = (now.QuadPart - start) / 1e9;
    if (real < 1.0)
        return;
    fprintf(stderr, "rate: %.1f fps, game clock %.0f ms (unclipped %.0f) a real second, timestep %.3f\n",
            (CTimer::m_FrameCounter - frames) / real, (CTimer::m_snTimeInMilliseconds - gameStart) / real,
            (CTimer::m_snTimeInMillisecondsNonClipped - nonClippedStart) / real, CTimer::ms_fTimeStep);
    fprintf(stderr, "rate: frames under 2 ms %u, 2-14 ms %u, 14 ms or longer %u\n", shortFrames, midFrames,
            longFrames);
    shortFrames = midFrames = longFrames = 0;
    start = now.QuadPart;
    gameStart = CTimer::m_snTimeInMilliseconds;
    nonClippedStart = CTimer::m_snTimeInMillisecondsNonClipped;
    frames = CTimer::m_FrameCounter;
}

// The frame rate the on-screen counter shows (GameActivity): the frames drawn in the
// last real second, sampled by the loop. 0 until a second has passed.
static int frameRate;

extern "C" int PortFrameRate(void) { return __atomic_load_n(&frameRate, __ATOMIC_RELAXED); }

// The launcher's direct-join mode (launcher.conf's mode=multiplayer, main.c's GTASA_PORT_MP):
// no legal screens, no movies, no front end, and no story scripts (CGame::Initialise). The
// player is made here instead, because the script that normally calls SetupPlayerPed is off.
extern "C" int PortMultiplayerMode(void)
{
    const char *value = getenv("GTASA_PORT_MP");
    return value && value[0] && strcmp(value, "0") != 0;
}

extern "C" int PortSampAssetsPresent(void)
{
    if (!PortMultiplayerMode())
        return 0;
    return access(ResolvePath("SAMP\\SAMP.IDE").c_str(), R_OK) == 0 &&
           access(ResolvePath("SAMP\\SAMP.IMG").c_str(), R_OK) == 0;
}

extern "C" int PortSampCollisionPresent(void)
{
    if (!PortMultiplayerMode())
        return 0;
    return access(ResolvePath("SAMP\\SAMPCOL.IMG").c_str(), R_OK) == 0;
}

static long long PortMilliseconds()
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (long long)now.tv_sec * 1000LL + (long long)(now.tv_nsec / 1000000L);
}

static void StartMultiplayerPlayer()
{
    const long long started = PortMilliseconds();

    PortLogInfo("game", "StartMultiplayerPlayer begin state=%u frame=%u player0=%p", (unsigned)gGameState,
                (unsigned)CTimer::m_FrameCounter, (void *)FindPlayerPed(0));
    if (FindPlayerPed(0)) {
        PortLogInfo("game", "StartMultiplayerPlayer: player already exists");
        return;
    }

    CEntryExitManager::DisableAllEntryExits(true);
    PortLogInfo("game", "multiplayer: disabled entry exits");

    // A safe stock-map spot until the server's class spawn arrives: Grove Street, outside
    // Sweet's house. The network thread's spawn teleports the player when RPC 128 does.
    const CVector spawn(2490.0f, -1663.0f, 13.0f);

    if (!CStreaming::HasModelLoaded(0)) {
        PortLogInfo("game", "multiplayer: requesting player model 0");
        CStreaming::RequestSpecialModel(0, "player",
                                        STRFLAG_DONTDELETE | STRFLAG_FORCE_LOAD | STRFLAG_PRIORITY_LOAD);
        CStreaming::LoadAllRequestedModels(true);
        PortLogInfo("game", "multiplayer: LoadAllRequestedModels(player) done after %lld ms loaded=%d",
                    (long long)(PortMilliseconds() - started), (int)CStreaming::HasModelLoaded(0));
    }
    if (!CStreaming::HasModelLoaded(0)) {
        PortLogWarn("game", "multiplayer: player model 0 did not load");
        fprintf(stderr, "multiplayer: player model 0 did not load\n");
        return;
    }

    PortLogInfo("game", "multiplayer: calling SetupPlayerPed(0)");
    CPlayerPed::SetupPlayerPed(0);
    CPlayerPed *ped = FindPlayerPed(0);
    PortLogInfo("game", "multiplayer: SetupPlayerPed returned ped=%p after %lld ms", (void *)ped,
                (long long)(PortMilliseconds() - started));
    if (!ped) {
        PortLogWarn("game", "multiplayer: SetupPlayerPed failed");
        fprintf(stderr, "multiplayer: SetupPlayerPed failed\n");
        return;
    }

    PortLogInfo("game", "multiplayer: configuring ped");
    ped->SetCharCreatedBy(MISSION_CHAR);
    CWorld::PlayerInFocus = 0;
    PortLogInfo("game", "multiplayer: teleporting to fallback spawn %.2f %.2f %.2f", spawn.x, spawn.y, spawn.z);
    ped->Teleport(spawn, false);
    ped->SetHeading(0.0f);
    ped->m_nHealth = 100.0f;
    ped->m_nArmour = 0.0f;
    ped->SetPlayerCanBeDamaged(true);
    ped->SetWantedLevel(0);
    ped->SetPedState(PED_IDLE);

    CWorld::Players[0].PlayerState = CPlayerInfo::PLAYERSTATE_PLAYING;
    CWorld::Players[0].Score = 0;
    CWorld::Players[0].DisplayScore = 0;

    CPad::GetPad(0)->DisablePlayerControls = 0;
    CHud::m_Wants_To_Draw_Hud = true;
    CHud::m_LastDisplayScore = 0;
    CHud::m_DisplayScoreState = CHud::ZONE_FORCE_ON;
    CHud::m_WantedState = CHud::ZONE_OFF;
    CHud::m_WeaponState = CHud::ZONE_OFF;
    CHud::bScriptDontDisplayRadar = false;

    PortLogInfo("game", "multiplayer: adding on-foot task");
    ped->GetPedIntelligence()->AddTaskDefault(new CTaskSimplePlayerOnFoot(), false);
    PortLogInfo("game", "multiplayer: setting camera behind player");
    TheCamera.SetCameraDirectlyBehindForFollowPed_CamOnAString();
    PortLogInfo("game", "multiplayer: CStreaming::LoadScene(%.2f %.2f %.2f) begin", spawn.x, spawn.y, spawn.z);
    CStreaming::LoadScene(spawn);
    PortLogInfo("game", "multiplayer: CStreaming::LoadScene done after %lld ms", (long long)(PortMilliseconds() - started));

    // No front end ran, so do its new-game fade: black now, then in over two seconds.
    TheCamera.SetFadeColour(0, 0, 0);
    TheCamera.Fade(0.0f, CCamera::FADE_OUT);
    TheCamera.ProcessFade();
    TheCamera.Fade(2.0f, CCamera::FADE_IN);
    PortLogInfo("game", "StartMultiplayerPlayer done in %lld ms", (long long)(PortMilliseconds() - started));
}

#if defined(__ANDROID__)
extern "C" void PortMultiplayerFrame(void);

// The local player's movement for the multiplayer session (multiplayer_jni.cpp).
// 12 floats: position, velocity, quaternion, health, armour.
extern "C" int PortLocalPlayerSnapshot(float *out)
{
    static bool loggedNotPlaying;
    static bool loggedNoPed;
    static bool loggedFirst;

    if (!out || gGameState != GS_PLAYING_GAME) {
        if (!loggedNotPlaying) {
            loggedNotPlaying = true;
            PortLogInfo("game", "snapshot: not playing yet (state=%u out=%p)", (unsigned)gGameState, (void *)out);
        }
        return 0;
    }

    CPlayerPed *ped = FindPlayerPed(0);
    if (!ped) {
        if (!loggedNoPed) {
            loggedNoPed = true;
            PortLogWarn("game", "snapshot: no local player ped");
        }
        return 0;
    }
    if (!loggedFirst) {
        loggedFirst = true;
        PortLogInfo("game", "snapshot: first valid local player ped=%p pos=%.2f %.2f %.2f", (void *)ped,
                    ped->GetPosition().x, ped->GetPosition().y, ped->GetPosition().z);
    }

    const CVector &position = ped->GetPosition();
    const CVector &velocity = ped->GetMoveSpeed();
    const CVector forward = ped->GetForward();
    const float heading = atan2f(-forward.x, forward.y);
    const float half = heading * 0.5f;

    out[0] = position.x;
    out[1] = position.y;
    out[2] = position.z;
    out[3] = velocity.x;
    out[4] = velocity.y;
    out[5] = velocity.z;
    out[6] = 0.0f;
    out[7] = 0.0f;
    out[8] = sinf(half);
    out[9] = cosf(half);
    out[10] = ped->GetHealth();
    out[11] = ped->m_nArmour;
    return 1;
}

extern "C" int PortLocalPlayerIsDead(void)
{
    if (gGameState != GS_PLAYING_GAME)
        return 0;
    CPlayerPed *ped = FindPlayerPed(0);
    if (!ped)
        return 0;
    if (ped->GetHealth() <= 0.0f)
        return 1;
    const int32 state = ped->GetPedState();
    return state == PED_DIE || state == PED_DEAD ? 1 : 0;
}

extern "C" unsigned PortLocalPlayerDeathReason(void)
{
    CPlayerPed *ped = FindPlayerPed(0);
    if (!ped)
        return 255;
    const int32 reason = ped->LastDamagedWeaponType;
    return reason >= 0 && reason <= 255 ? static_cast<unsigned>(reason) : 255u;
}

namespace {

const int kMaxRemotePeds = 64;

struct RemotePedSlot
{
    uint16_t id;
    uint16_t skin;
    CPed *ped;
    float x;
    float y;
    float z;
    float heading;
    float health;
    float armour;
};

RemotePedSlot remotePedSlots[kMaxRemotePeds];
int localSkin = 0;
int localSpecialSkin = -1;

struct SpecialPedSkin
{
    int skin;
    const char *model;
};

const SpecialPedSkin kSpecialPedSkins[] = {
    {1, "truth"},   {2, "maccer"}, {3, "andre"},  {4, "bbthin"}, {5, "bb"},
    {6, "emmet"},   {8, "janitor"}, {42, "jethro"}, {65, "kendl"}, {86, "ryder3"},
    {119, "sindaco"}, {149, "smokev"}, {208, "suzie"}, {273, "tbone"}, {289, "zero"},
};

const int kNumSpecialPedSkins = sizeof(kSpecialPedSkins) / sizeof(kSpecialPedSkins[0]);
const int kLocalSpecialSlot = 0;

const char *FindSpecialPedModelName(int skin)
{
    for (int index = 0; index < kNumSpecialPedSkins; ++index) {
        if (kSpecialPedSkins[index].skin == skin)
            return kSpecialPedSkins[index].model;
    }
    return NULL;
}

bool EnsurePedModelLoaded(int model)
{
    if (model < 0 || model > 311)
        return false;
    CBaseModelInfo *modelInfo = CModelInfo::GetModelInfo(model);
    if (!modelInfo || modelInfo->GetModelType() != MI_TYPE_PED)
        return false;
    if (CStreaming::HasModelLoaded(model))
        return true;
    CStreaming::RequestModel((uint32)model, STRFLAG_FORCE_LOAD | STRFLAG_DONTDELETE);
    CStreaming::LoadAllRequestedModels(false);
    return CStreaming::HasModelLoaded(model);
}

bool EnsureLocalSpecialSkinLoaded(int skin, const char *modelName)
{
    if (localSpecialSkin == skin && CStreaming::HasSpecialCharLoaded(kLocalSpecialSlot))
        return true;
    CStreaming::RequestSpecialChar(kLocalSpecialSlot, modelName,
                                   STRFLAG_DONTDELETE | STRFLAG_FORCE_LOAD |
                                       STRFLAG_PRIORITY_LOAD);
    CStreaming::LoadAllRequestedModels(true);
    if (!CStreaming::HasSpecialCharLoaded(kLocalSpecialSlot))
        return false;
    localSpecialSkin = skin;
    localSkin = -1;
    return true;
}

bool ApplyLocalSkin(CPlayerPed *ped, int skin)
{
    if (!ped)
        return false;
    if (skin < 0 || skin > 311)
        skin = 0;
    if (skin == 0) {
        if (localSkin != 0) {
            if (!CStreaming::HasModelLoaded(0)) {
                CStreaming::RequestSpecialModel(0, "player",
                                                STRFLAG_DONTDELETE | STRFLAG_FORCE_LOAD |
                                                    STRFLAG_PRIORITY_LOAD);
                CStreaming::LoadAllRequestedModels(true);
            }
            if (!CStreaming::HasModelLoaded(0)) {
                PortLogWarn("game", "local skin: player model 0 not loaded");
                return false;
            }
            ped->SetModelIndex(0);
            CWorld::Players[0].LoadPlayerSkin();
            localSkin = 0;
            PortLogInfo("game", "local skin: CJ (model 0)");
        }
        return true;
    }

    int model = skin;
    const char *specialModel = FindSpecialPedModelName(skin);
    if (specialModel) {
        if (EnsureLocalSpecialSkinLoaded(skin, specialModel)) {
            model = MODEL_SPECIAL01 + kLocalSpecialSlot;
        } else {
            PortLogWarn("game", "local skin: special model %s for skin %d not loaded", specialModel, skin);
            specialModel = NULL;
        }
    }
    if (!specialModel && !EnsurePedModelLoaded(model)) {
        PortLogWarn("game", "local skin: model %d not loaded, using %d", model, (int)MODEL_MALE01);
        model = MODEL_MALE01;
        if (!EnsurePedModelLoaded(model)) {
            PortLogWarn("game", "local skin: fallback model %d not loaded", model);
            return false;
        }
    }
    if (localSkin != model) {
        ped->SetModelIndex((uint32)model);
        localSkin = model;
        PortLogInfo("game", "local skin: model %d applied for skin %d", model, skin);
    }
    CWorld::Players[0].DeletePlayerSkin();
    return true;
}

float HeadingFromQuat(const float *q)
{
    return atan2f(2.0f * (q[3] * q[2] + q[0] * q[1]),
                  1.0f - 2.0f * (q[1] * q[1] + q[2] * q[2]));
}

void RemoveRemotePed(RemotePedSlot &slot)
{
    if (slot.ped && CPools::GetPedPool().IsValidPtr(slot.ped))
        CPopulation::RemovePed(slot.ped);
    slot.ped = NULL;
    slot.id = 0xFFFF;
    slot.skin = 0xFFFF;
}

const int kMaxRemoteVehicles = 64;
const float kRemoteVehicleMaxDistance = 300.0f;
const float kRemoteVehiclePriorityDistance = 80.0f;

struct RemoteVehicleSlot
{
    uint16_t id;
    int model;
    CVehicle *vehicle;
    float position[3];
    float rotation[4];
    float health;
};

RemoteVehicleSlot remoteVehicleSlots[kMaxRemoteVehicles];

struct RemoteVehicleCandidate
{
    const SampRemoteVehicle *remote;
    float distance2;
};

bool RemoteVehicleCandidateNearer(const RemoteVehicleCandidate &left,
                                  const RemoteVehicleCandidate &right)
{
    return left.distance2 < right.distance2;
}

bool EnsureVehicleModelLoaded(int model)
{
    if (model < 400 || model > 611)
        return false;
    CBaseModelInfo *modelInfo = CModelInfo::GetModelInfo(model);
    if (!modelInfo || modelInfo->GetModelType() != MI_TYPE_VEHICLE)
        return false;
    if (CStreaming::HasModelLoaded(model))
        return true;
    CStreaming::RequestModel(model, STRFLAG_FORCE_LOAD | STRFLAG_PRIORITY_LOAD);
    return false;
}

void RemoveRemoteVehicle(RemoteVehicleSlot &slot)
{
    if (slot.vehicle && CPools::GetVehiclePool().IsValidPtr(slot.vehicle)) {
        CWorld::Remove(slot.vehicle);
        delete slot.vehicle;
    }
    slot.vehicle = NULL;
    slot.id = 0xFFFF;
    slot.model = -1;
}

void ApplyRemoteVehicleTransform(CVehicle *vehicle, const SampRemoteVehicle &incoming)
{
    if (!vehicle)
        return;
    float z = incoming.position[2];
    if (incoming.model >= 400 &&
        !CModelInfo::IsBikeModel(incoming.model) && !CModelInfo::IsBmxModel(incoming.model))
        z += 0.25f;
    CMatrix matrix;
    matrix.SetTranslate(incoming.position[0], incoming.position[1], z);
    CQuaternion quat(incoming.rotation[0], incoming.rotation[1], incoming.rotation[2],
                     incoming.rotation[3]);
    quat.Normalise();
    matrix.SetRotate(quat);
    vehicle->SetMatrix(matrix);
    vehicle->UpdateRwMatrix();
    vehicle->UpdateRwFrame();
    vehicle->SetMoveSpeed(incoming.velocity[0], incoming.velocity[1], incoming.velocity[2]);
}

const int kMaxRemoteObjects = 280;
const float kRemoteObjectMaxDistance = 350.0f;
const float kRemoteObjectPriorityDistance = 60.0f;

struct RemoteObjectSlot
{
    uint16_t id;
    int model;
    CObject *object;
    float position[3];
    float rotation[3];
};

RemoteObjectSlot remoteObjectSlots[kMaxRemoteObjects];

struct RemoteObjectCandidate
{
    const SampRemoteObject *remote;
    float distance2;
};

bool RemoteObjectCandidateNearer(const RemoteObjectCandidate &left,
                                 const RemoteObjectCandidate &right)
{
    return left.distance2 < right.distance2;
}

bool IsRemoteObjectModelUsable(int model)
{
    if (model < 0 || model >= NUM_MODEL_INFOS)
        return false;
    CBaseModelInfo *modelInfo = CModelInfo::GetModelInfo(model);
    if (!modelInfo || !modelInfo->HasColModel())
        return false;
    const uint8 type = modelInfo->GetModelType();
    return type == MI_TYPE_ATOMIC || type == MI_TYPE_TIME || type == MI_TYPE_CLUMP ||
           type == MI_TYPE_LOD;
}

void RemoveRemoteObject(RemoteObjectSlot &slot)
{
    if (slot.object && CPools::GetObjectPool().IsValidPtr(slot.object)) {
        CWorld::Remove(slot.object);
        CWorld::RemoveReferencesToDeletedObject(slot.object);
        delete slot.object;
    }
    slot.object = NULL;
    slot.id = 0xFFFF;
    slot.model = -1;
}

void ConfigureRemotePedVoice(CPed *ped)
{
    if (!ped)
        return;
    ped->m_PedSpeechAudioEntity.Terminate();
    ped->m_PedSpeechAudioEntity.Initialise(ped);
    ped->DisablePedSpeech(1);
}

}  // namespace

extern "C" int PortSampApplySpawn(float x, float y, float z, float heading_degrees, int skin,
                                  const int *weapons, const int *ammo)
{
    PortLogInfo("game", "apply spawn: pos=%.2f %.2f %.2f heading=%.3f skin=%d state=%u ped=%p", x, y, z,
                heading_degrees, skin, (unsigned)gGameState, (void *)FindPlayerPed(0));
    if (gGameState != GS_PLAYING_GAME) {
        PortLogWarn("game", "apply spawn ignored: state=%u", (unsigned)gGameState);
        return 0;
    }
    if (!isfinite(x) || !isfinite(y) || !isfinite(z) || !isfinite(heading_degrees)) {
        PortLogWarn("game", "apply spawn ignored: non-finite position");
        return 0;
    }
    CPlayerPed *ped = FindPlayerPed(0);
    if (!ped) {
        PortLogWarn("game", "apply spawn ignored: no local ped");
        return 0;
    }
    // open.mp sends 0,0,0 when the server has no class; keep the fallback spawn, but
    // mark the spawn handled so on-foot sync still starts.
    const bool server_has_class = x * x + y * y >= 1.0f && z >= -100.0f && z <= 1000.0f;

    if (server_has_class) {
        const bool was_dead = ped->GetHealth() <= 0.0f || ped->GetPedState() == PED_DIE ||
                              ped->GetPedState() == PED_DEAD ||
                              CWorld::Players[0].PlayerState == CPlayerInfo::PLAYERSTATE_HASDIED;
        if (was_dead) {
            PortLogInfo("game", "apply spawn: reviving dead player");
            CGameLogic::RestorePlayerStuffDuringResurrection(ped, CVector(x, y, z), heading_degrees);
            CWorld::Players[0].PlayerState = CPlayerInfo::PLAYERSTATE_PLAYING;
            CGameLogic::GameState = CGameLogic::GAMESTATE_PLAYING;
            CPad::GetPad(0)->DisablePlayerControls = 0;
        }
    }

    ApplyLocalSkin(ped, skin);
    if (weapons && ammo) {
        ped->ClearWeapons();
        for (int index = 0; index < 3; ++index) {
            if (weapons[index] > 0 && ammo[index] > 0) {
                ped->GiveWeapon((eWeaponType)weapons[index], (UInt32)ammo[index], false);
                PortLogInfo("game", "apply spawn: weapon %d ammo %d", weapons[index], ammo[index]);
            }
        }
    }

    if (!server_has_class) {
        PortLogInfo("game", "apply spawn: server has no class, keeping fallback spawn");
        return 1;
    }

    ped->Teleport(CVector(x, y, z), false);
    ped->SetHeading(heading_degrees * 0.017453292519943295f);
    ped->m_nHealth = 100.0f;
    ped->m_nArmour = 0.0f;
    PortLogInfo("game", "apply spawn: CStreaming::LoadScene begin");
    CStreaming::LoadScene(CVector(x, y, z));
    PortLogInfo("game", "apply spawn: CStreaming::LoadScene done");
    return 1;
}

extern "C" int PortSampApplyWorldState(const SampWorldState *state)
{
    if (!state || state->fields == 0)
        return 1;
    if (gGameState != GS_PLAYING_GAME)
        return 0;
    CPlayerPed *ped = FindPlayerPed(0);
    if (!ped)
        return 0;

    PortLogInfo("game", "world state: fields=0x%x pos=%.2f %.2f %.2f skin=%d interior=%d controllable=%d",
                (unsigned)state->fields, state->position[0], state->position[1], state->position[2],
                state->skin, state->interior, state->controllable);

    if (state->fields & SAMP_WORLD_SKIN)
        ApplyLocalSkin(ped, state->skin);
    if (state->fields & SAMP_WORLD_INTERIOR) {
        int interior = state->interior;
        if (interior < 0)
            interior = 0;
        if (interior > 255)
            interior = 255;
        CGame::currArea = interior;
        ped->SetAreaCode((uint8)interior);
    }
    if (state->fields & SAMP_WORLD_POSITION) {
        if (isfinite(state->position[0]) && isfinite(state->position[1]) &&
            isfinite(state->position[2]) &&
            (state->position[0] * state->position[0] + state->position[1] * state->position[1] >= 1.0f) &&
            state->position[2] > -100.0f && state->position[2] < 1000.0f) {
            const CVector position(state->position[0], state->position[1], state->position[2]);
            ped->Teleport(position, false);
            CStreaming::LoadScene(position);
        }
    }
    if ((state->fields & SAMP_WORLD_HEADING) && isfinite(state->heading))
        ped->SetHeading(state->heading);
    if (state->fields & SAMP_WORLD_HEALTH) {
        float health = state->health;
        if (health < 1.0f)
            health = 1.0f;
        if (health > 100.0f)
            health = 100.0f;
        ped->m_nHealth = health;
    }
    if (state->fields & SAMP_WORLD_ARMOUR) {
        float armour = state->armour;
        if (armour < 0.0f)
            armour = 0.0f;
        if (armour > 100.0f)
            armour = 100.0f;
        ped->m_nArmour = armour;
    }
    if ((state->fields & SAMP_WORLD_INTERIOR) && !(state->fields & SAMP_WORLD_POSITION))
        CStreaming::LoadScene(ped->GetPosition());
    if (state->fields & SAMP_WORLD_TIME) {
        int hour = state->hour;
        int minute = state->minute;
        if (hour < 0)
            hour = 0;
        if (hour > 23)
            hour = 23;
        if (minute < 0)
            minute = 0;
        if (minute > 59)
            minute = 59;
        CClock::SetGameClock((uint8)hour, (uint8)minute, CClock::GetGameClockDays());
    }
    if (state->fields & SAMP_WORLD_WEATHER)
        CWeather::ForceWeatherNow((Int16)state->weather);
    if (state->fields & SAMP_WORLD_CONTROLLABLE)
        CPad::GetPad(0)->DisablePlayerControls = state->controllable ? 0 : 0xFF;
    if (state->fields & SAMP_WORLD_MONEY) {
        CWorld::Players[0].Score = state->money;
        CWorld::Players[0].DisplayScore = state->money;
        CHud::m_LastDisplayScore = state->money;
        CHud::m_DisplayScoreState = CHud::ZONE_FORCE_ON;
    }
    if (state->fields & SAMP_WORLD_WANTED)
        ped->SetWantedLevel(state->wanted);
    return 1;
}

extern "C" void PortSampClearRemotePeds(void)
{
    int removed = 0;
    for (int index = 0; index < kMaxRemotePeds; ++index) {
        if (remotePedSlots[index].ped) {
            RemoveRemotePed(remotePedSlots[index]);
            removed++;
        }
    }
    if (removed)
        PortLogInfo("game", "remote peds: cleared %d", removed);
}

extern "C" void PortSampClearRemoteVehicles(void)
{
    int removed = 0;
    for (int index = 0; index < kMaxRemoteVehicles; ++index) {
        if (remoteVehicleSlots[index].vehicle) {
            RemoveRemoteVehicle(remoteVehicleSlots[index]);
            removed++;
        }
    }
    if (removed)
        PortLogInfo("game", "remote vehicles: cleared %d", removed);
}

extern "C" void PortSampClearRemoteObjects(void)
{
    int removed = 0;
    for (int index = 0; index < kMaxRemoteObjects; ++index) {
        if (remoteObjectSlots[index].object) {
            RemoveRemoteObject(remoteObjectSlots[index]);
            removed++;
        }
    }
    if (removed)
        PortLogInfo("game", "remote objects: cleared %d", removed);
}

extern "C" void PortSampUpdateRemoteObjects(const SampRemoteObject *objects, int count,
                                            const float *focus_position)
{
    static int last_active = -1;
    static uint32_t last_priority_load = 0;
    static std::vector<RemoteObjectCandidate> candidates;

    if (gGameState != GS_PLAYING_GAME) {
        PortSampClearRemoteObjects();
        last_active = 0;
        return;
    }

    for (int index = 0; index < kMaxRemoteObjects; ++index) {
        if (remoteObjectSlots[index].object &&
            !CPools::GetObjectPool().IsValidPtr(remoteObjectSlots[index].object)) {
            PortLogWarn("game", "remote objects: slot %d id=%u object %p went invalid", index,
                        (unsigned)remoteObjectSlots[index].id,
                        (void *)remoteObjectSlots[index].object);
            remoteObjectSlots[index].object = NULL;
            remoteObjectSlots[index].id = 0xFFFF;
            remoteObjectSlots[index].model = -1;
        }
    }

    CVector focus(0.0f, 0.0f, 0.0f);
    if (focus_position) {
        focus = CVector(focus_position[0], focus_position[1], focus_position[2]);
    } else {
        CPlayerPed *ped = FindPlayerPed(0);
        if (ped)
            focus = ped->GetPosition();
    }

    candidates.clear();
    if (objects && count > 0) {
        const int limit = count > 4096 ? 4096 : count;
        candidates.reserve((size_t)limit);
        for (int index = 0; index < limit; ++index) {
            const SampRemoteObject &incoming = objects[index];
            if (incoming.id == 0xFFFF || !IsRemoteObjectModelUsable(incoming.model))
                continue;
            if (!isfinite(incoming.position[0]) || !isfinite(incoming.position[1]) ||
                !isfinite(incoming.position[2]))
                continue;
            const float dx = incoming.position[0] - focus.x;
            const float dy = incoming.position[1] - focus.y;
            const float dz = incoming.position[2] - focus.z;
            const float distance2 = dx * dx + dy * dy + dz * dz;
            if (distance2 > kRemoteObjectMaxDistance * kRemoteObjectMaxDistance)
                continue;
            RemoteObjectCandidate candidate;
            candidate.remote = &incoming;
            candidate.distance2 = distance2;
            candidates.push_back(candidate);
        }
    }
    std::sort(candidates.begin(), candidates.end(), RemoteObjectCandidateNearer);
    if ((int)candidates.size() > kMaxRemoteObjects)
        candidates.resize((size_t)kMaxRemoteObjects);

    std::vector<bool> claimed(candidates.size(), false);
    int priority_requests = 0;

    for (int slot_index = 0; slot_index < kMaxRemoteObjects; ++slot_index) {
        RemoteObjectSlot &slot = remoteObjectSlots[slot_index];
        if (!slot.object)
            continue;

        size_t match = candidates.size();
        for (size_t index = 0; index < candidates.size(); ++index) {
            if (candidates[index].remote->id == slot.id) {
                match = index;
                break;
            }
        }
        if (match == candidates.size() || candidates[match].remote->model != slot.model) {
            RemoveRemoteObject(slot);
            continue;
        }

        const SampRemoteObject &incoming = *candidates[match].remote;
        if (!CStreaming::HasModelLoaded(incoming.model) &&
            candidates[match].distance2 <=
                kRemoteObjectPriorityDistance * kRemoteObjectPriorityDistance) {
            CStreaming::RequestModel(incoming.model, STRFLAG_PRIORITY_LOAD);
            priority_requests++;
        }
        bool moved = false;
        bool rotated = false;
        for (int index = 0; index < 3; ++index) {
            const float delta = incoming.position[index] - slot.position[index];
            if (delta * delta > 0.0004f)
                moved = true;
            if (fabsf(incoming.rotation[index] - slot.rotation[index]) > 0.01f)
                rotated = true;
        }
        if (moved || rotated) {
            CWorld::Remove(slot.object);
            if (moved)
                slot.object->SetPosition(incoming.position[0], incoming.position[1],
                                         incoming.position[2]);
            if (rotated)
                slot.object->SetOrientation(incoming.rotation[0] * 0.017453292519943295f,
                                            incoming.rotation[1] * 0.017453292519943295f,
                                            incoming.rotation[2] * 0.017453292519943295f);
            slot.object->UpdateRwMatrix();
            slot.object->UpdateRwFrame();
            CWorld::Add(slot.object);
        }
        for (int index = 0; index < 3; ++index) {
            slot.position[index] = incoming.position[index];
            slot.rotation[index] = incoming.rotation[index];
        }
        claimed[match] = true;
    }

    int created = 0;
    int pool_full = 0;
    for (size_t index = 0; index < candidates.size(); ++index) {
        if (claimed[index])
            continue;
        const SampRemoteObject &incoming = *candidates[index].remote;

        int slot_index = -1;
        for (int candidate_slot = 0; candidate_slot < kMaxRemoteObjects; ++candidate_slot) {
            if (!remoteObjectSlots[candidate_slot].object) {
                slot_index = candidate_slot;
                break;
            }
        }
        if (slot_index < 0) {
            pool_full = 1;
            break;
        }

        CObject *object = CObject::Create(incoming.model, false);
        if (!object) {
            PortLogWarn("game", "remote objects: CObject::Create failed for id=%u model=%d",
                        (unsigned)incoming.id, (int)incoming.model);
            pool_full = 1;
            continue;
        }
        object->ObjectCreatedBy = MISSION_OBJECT;
        object->SetPosition(incoming.position[0], incoming.position[1], incoming.position[2]);
        object->SetOrientation(incoming.rotation[0] * 0.017453292519943295f,
                               incoming.rotation[1] * 0.017453292519943295f,
                               incoming.rotation[2] * 0.017453292519943295f);
        object->UpdateRwMatrix();
        object->UpdateRwFrame();
        CWorld::Add(object);

        RemoteObjectSlot &slot = remoteObjectSlots[slot_index];
        slot.object = object;
        slot.id = incoming.id;
        slot.model = incoming.model;
        for (int axis = 0; axis < 3; ++axis) {
            slot.position[axis] = incoming.position[axis];
            slot.rotation[axis] = incoming.rotation[axis];
        }
        created++;

        if (!CStreaming::HasModelLoaded(incoming.model)) {
            const bool priority =
                candidates[index].distance2 <=
                kRemoteObjectPriorityDistance * kRemoteObjectPriorityDistance;
            CStreaming::RequestModel(incoming.model, priority ? STRFLAG_PRIORITY_LOAD : 0);
            if (priority)
                priority_requests++;
        }
    }

    if (priority_requests > 0) {
        const uint32_t now = CTimer::GetTimeInMilliseconds();
        if (now - last_priority_load >= 250) {
            last_priority_load = now;
            PortLogInfo("game", "remote objects: loading %d priority models", priority_requests);
            CStreaming::LoadAllRequestedModels(true);
        }
    }

    int active = 0;
    for (int index = 0; index < kMaxRemoteObjects; ++index)
        if (remoteObjectSlots[index].object)
            active++;
    if (active != last_active) {
        last_active = active;
        PortLogInfo("game", "remote objects: active=%d incoming=%d created=%d pool_full=%d",
                    active, count, created, pool_full);
    }
    if (pool_full && !created)
        PortLogWarn("game", "remote objects: object pool has no free slot");
}

extern "C" void PortSampUpdateRemoteVehicles(const SampRemoteVehicle *vehicles, int count,
                                             const float *focus_position)
{
    static int last_active = -1;
    static uint32_t last_priority_load = 0;
    static std::vector<RemoteVehicleCandidate> candidates;

    if (gGameState != GS_PLAYING_GAME) {
        PortSampClearRemoteVehicles();
        last_active = 0;
        return;
    }

    for (int index = 0; index < kMaxRemoteVehicles; ++index) {
        if (remoteVehicleSlots[index].vehicle &&
            !CPools::GetVehiclePool().IsValidPtr(remoteVehicleSlots[index].vehicle)) {
            PortLogWarn("game", "remote vehicles: slot %d id=%u vehicle %p went invalid", index,
                        (unsigned)remoteVehicleSlots[index].id,
                        (void *)remoteVehicleSlots[index].vehicle);
            remoteVehicleSlots[index].vehicle = NULL;
            remoteVehicleSlots[index].id = 0xFFFF;
            remoteVehicleSlots[index].model = -1;
        }
    }

    CVector focus(0.0f, 0.0f, 0.0f);
    if (focus_position) {
        focus = CVector(focus_position[0], focus_position[1], focus_position[2]);
    } else {
        CPlayerPed *ped = FindPlayerPed(0);
        if (ped)
            focus = ped->GetPosition();
    }

    candidates.clear();
    if (vehicles && count > 0) {
        const int limit = count > 4096 ? 4096 : count;
        candidates.reserve((size_t)limit);
        for (int index = 0; index < limit; ++index) {
            const SampRemoteVehicle &incoming = vehicles[index];
            if (incoming.id == 0xFFFF || incoming.model < 400 || incoming.model > 611)
                continue;
            if (!isfinite(incoming.position[0]) || !isfinite(incoming.position[1]) ||
                !isfinite(incoming.position[2]))
                continue;
            const float dx = incoming.position[0] - focus.x;
            const float dy = incoming.position[1] - focus.y;
            const float dz = incoming.position[2] - focus.z;
            const float distance2 = dx * dx + dy * dy + dz * dz;
            if (distance2 > kRemoteVehicleMaxDistance * kRemoteVehicleMaxDistance)
                continue;
            RemoteVehicleCandidate candidate;
            candidate.remote = &incoming;
            candidate.distance2 = distance2;
            candidates.push_back(candidate);
        }
    }
    std::sort(candidates.begin(), candidates.end(), RemoteVehicleCandidateNearer);
    if ((int)candidates.size() > kMaxRemoteVehicles)
        candidates.resize((size_t)kMaxRemoteVehicles);

    std::vector<bool> claimed(candidates.size(), false);
    int priority_requests = 0;
    int created = 0;
    int pool_full = 0;

    for (int slot_index = 0; slot_index < kMaxRemoteVehicles; ++slot_index) {
        RemoteVehicleSlot &slot = remoteVehicleSlots[slot_index];
        if (!slot.vehicle)
            continue;

        size_t match = candidates.size();
        for (size_t index = 0; index < candidates.size(); ++index) {
            if (candidates[index].remote->id == slot.id) {
                match = index;
                break;
            }
        }
        if (match == candidates.size() || candidates[match].remote->model != slot.model) {
            RemoveRemoteVehicle(slot);
            continue;
        }

        const SampRemoteVehicle &incoming = *candidates[match].remote;
        ApplyRemoteVehicleTransform(slot.vehicle, incoming);
        if (incoming.colour1 != 0xFF)
            slot.vehicle->m_colour1 = incoming.colour1;
        if (incoming.colour2 != 0xFF)
            slot.vehicle->m_colour2 = incoming.colour2;
        slot.vehicle->m_nHealth = incoming.health;
        for (int index = 0; index < 3; ++index)
            slot.position[index] = incoming.position[index];
        for (int index = 0; index < 4; ++index)
            slot.rotation[index] = incoming.rotation[index];
        slot.health = incoming.health;
        claimed[match] = true;
    }

    for (size_t index = 0; index < candidates.size(); ++index) {
        if (claimed[index])
            continue;
        const SampRemoteVehicle &incoming = *candidates[index].remote;
        if (!EnsureVehicleModelLoaded(incoming.model)) {
            priority_requests++;
            continue;
        }

        int slot_index = -1;
        for (int candidate_slot = 0; candidate_slot < kMaxRemoteVehicles; ++candidate_slot) {
            if (!remoteVehicleSlots[candidate_slot].vehicle) {
                slot_index = candidate_slot;
                break;
            }
        }
        if (slot_index < 0) {
            pool_full = 1;
            break;
        }

        CVehicle *vehicle = CCarCtrl::CreateCarForScript(
            incoming.model,
            CVector(incoming.position[0], incoming.position[1], incoming.position[2]), false);
        if (!vehicle) {
            PortLogWarn("game", "remote vehicles: CreateCarForScript failed id=%u model=%d",
                        (unsigned)incoming.id, (int)incoming.model);
            continue;
        }
        vehicle->SetStatus(STATUS_ABANDONED);
        vehicle->m_nVehicleFlags.bIsLocked = true;
        vehicle->m_nVehicleFlags.bEngineOn = false;
        ApplyRemoteVehicleTransform(vehicle, incoming);
        vehicle->m_nHealth = incoming.health;
        if (incoming.colour1 != 0xFF)
            vehicle->m_colour1 = incoming.colour1;
        if (incoming.colour2 != 0xFF)
            vehicle->m_colour2 = incoming.colour2;

        RemoteVehicleSlot &slot = remoteVehicleSlots[slot_index];
        slot.vehicle = vehicle;
        slot.id = incoming.id;
        slot.model = incoming.model;
        for (int axis = 0; axis < 3; ++axis)
            slot.position[axis] = incoming.position[axis];
        for (int axis = 0; axis < 4; ++axis)
            slot.rotation[axis] = incoming.rotation[axis];
        slot.health = incoming.health;
        created++;

        PortLogInfo("game",
                    "remote vehicles: created id=%u slot=%d model=%d at %.2f %.2f %.2f "
                    "health=%.1f",
                    (unsigned)incoming.id, slot_index, incoming.model, incoming.position[0],
                    incoming.position[1], incoming.position[2], incoming.health);
    }

    if (priority_requests > 0) {
        const uint32_t now = CTimer::GetTimeInMilliseconds();
        if (now - last_priority_load >= 250) {
            last_priority_load = now;
            PortLogInfo("game", "remote vehicles: loading %d priority models", priority_requests);
            CStreaming::LoadAllRequestedModels(true);
        }
    }

    int active = 0;
    for (int index = 0; index < kMaxRemoteVehicles; ++index)
        if (remoteVehicleSlots[index].vehicle)
            active++;
    if (active != last_active) {
        last_active = active;
        PortLogInfo("game", "remote vehicles: active=%d incoming=%d created=%d pool_full=%d",
                    active, count, created, pool_full);
    }
    if (pool_full && !created)
        PortLogWarn("game", "remote vehicles: vehicle pool has no free slot");
}

extern "C" void PortSampUpdateRemotePeds(const SampRemotePed *peds, int count)
{
    static int last_active = -1;

    if (gGameState != GS_PLAYING_GAME) {
        PortSampClearRemotePeds();
        last_active = 0;
        return;
    }

    for (int index = 0; index < kMaxRemotePeds; ++index) {
        if (remotePedSlots[index].ped &&
            !CPools::GetPedPool().IsValidPtr(remotePedSlots[index].ped)) {
            PortLogWarn("game", "remote peds: slot %d id=%u ped %p went invalid", index,
                        (unsigned)remotePedSlots[index].id, (void *)remotePedSlots[index].ped);
            remotePedSlots[index].ped = NULL;
            remotePedSlots[index].id = 0xFFFF;
        }
    }

    bool seen[kMaxRemotePeds] = {};
    if (peds) {
        for (int ped_index = 0; ped_index < count; ++ped_index) {
            const SampRemotePed &incoming = peds[ped_index];
            if (incoming.id == 0xFFFF)
                continue;

            int slot_index = -1;
            for (int index = 0; index < kMaxRemotePeds; ++index) {
                if (remotePedSlots[index].ped && remotePedSlots[index].id == incoming.id) {
                    slot_index = index;
                    break;
                }
            }

            if (slot_index < 0) {
                for (int index = 0; index < kMaxRemotePeds; ++index) {
                    if (!remotePedSlots[index].ped) {
                        slot_index = index;
                        break;
                    }
                }
            }
            if (slot_index < 0)
                continue;

            RemotePedSlot &slot = remotePedSlots[slot_index];
            int model = incoming.skin > 0 && incoming.skin <= 311 ? (int)incoming.skin : (int)MODEL_MALE01;
            if (!slot.ped) {
                if (!EnsurePedModelLoaded(model) && model != MODEL_MALE01) {
                    PortLogWarn("game", "remote peds: skin model %d not loaded for id=%u, using %d",
                                model, (unsigned)incoming.id, (int)MODEL_MALE01);
                    model = MODEL_MALE01;
                }
                if (!EnsurePedModelLoaded(model)) {
                    PortLogWarn("game", "remote peds: model %d not loaded, skipped id=%u", model,
                                (unsigned)incoming.id);
                    continue;
                }

                CPed *ped = CPopulation::AddPed(PEDTYPE_CIVMALE, model,
                                                CVector(incoming.position[0], incoming.position[1],
                                                        incoming.position[2]),
                                                false);
                if (!ped) {
                    PortLogWarn("game", "remote peds: AddPed failed for id=%u", (unsigned)incoming.id);
                    continue;
                }
                PortLogInfo("game", "remote peds: created id=%u slot=%d ped=%p model=%d at %.2f %.2f %.2f",
                            (unsigned)incoming.id, slot_index, (void *)ped, model, incoming.position[0],
                            incoming.position[1], incoming.position[2]);
                ped->SetCharCreatedBy(MISSION_CHAR);
                ped->m_nHealth = 100.0f;
                ped->m_nArmour = 0.0f;
                ConfigureRemotePedVoice(ped);
                slot.ped = ped;
                slot.id = incoming.id;
                slot.skin = (uint16_t)model;
                slot.x = incoming.position[0];
                slot.y = incoming.position[1];
                slot.z = incoming.position[2];
                slot.heading = HeadingFromQuat(incoming.rotation);
                slot.health = incoming.health;
                slot.armour = incoming.armour;
                ped->SetHeading(slot.heading);
            } else {
                const int desired = incoming.skin > 0 && incoming.skin <= 311 ? (int)incoming.skin
                                                                              : (int)MODEL_MALE01;
                if (desired != slot.skin && EnsurePedModelLoaded(desired)) {
                    slot.ped->SetModelIndex((uint32)desired);
                    ConfigureRemotePedVoice(slot.ped);
                    slot.skin = (uint16_t)desired;
                    slot.ped->m_nHealth = incoming.health > 0.0f ? incoming.health : 100.0f;
                    slot.health = incoming.health;
                    slot.ped->m_nArmour = incoming.armour;
                    slot.armour = incoming.armour;
                    PortLogInfo("game", "remote peds: id=%u skin=%d", (unsigned)incoming.id, desired);
                }
                const float dx = incoming.position[0] - slot.x;
                const float dy = incoming.position[1] - slot.y;
                const float dz = incoming.position[2] - slot.z;
                const float heading = HeadingFromQuat(incoming.rotation);
                if (dx * dx + dy * dy + dz * dz > 0.0025f ||
                    fabsf(heading - slot.heading) > 0.01f) {
                    slot.ped->Teleport(
                        CVector(incoming.position[0], incoming.position[1], incoming.position[2]),
                        false);
                    slot.ped->SetHeading(heading);
                    slot.x = incoming.position[0];
                    slot.y = incoming.position[1];
                    slot.z = incoming.position[2];
                    slot.heading = heading;
                }
                if (fabsf(incoming.health - slot.health) > 0.5f) {
                    slot.ped->m_nHealth = incoming.health > 0.0f ? incoming.health : 1.0f;
                    slot.health = incoming.health;
                }
                if (fabsf(incoming.armour - slot.armour) > 0.5f) {
                    slot.ped->m_nArmour = incoming.armour;
                    slot.armour = incoming.armour;
                }
            }
            seen[slot_index] = true;
        }
    }

    for (int index = 0; index < kMaxRemotePeds; ++index) {
        if (remotePedSlots[index].ped && !seen[index]) {
            PortLogInfo("game", "remote peds: removed id=%u slot=%d", (unsigned)remotePedSlots[index].id, index);
            RemoveRemotePed(remotePedSlots[index]);
        }
    }

    int active = 0;
    for (int index = 0; index < kMaxRemotePeds; ++index)
        if (remotePedSlots[index].ped)
            active++;
    if (active != last_active) {
        last_active = active;
        PortLogInfo("game", "remote peds: active=%d incoming=%d", active, count);
    }
}
#endif

static void SampleFrameRate()
{
    static uint64 start;
    static uint32 frames;
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (!start) {
        start = now.QuadPart;
        frames = CTimer::m_FrameCounter;
        return;
    }
    double real = (now.QuadPart - start) / 1e9;
    if (real < 1.0)
        return;
    __atomic_store_n(&frameRate, (int)((CTimer::m_FrameCounter - frames) / real + 0.5), __ATOMIC_RELAXED);
    start = now.QuadPart;
    frames = CTimer::m_FrameCounter;
}

// the hang watchdog's line on the game (hang_watchdog.cpp, #4843)
static void DescribeGameForHang(char *text, unsigned size)
{
    snprintf(text, size, "game state %u, frame %u, game time %u ms%s%s", (unsigned)gGameState,
             (unsigned)CTimer::m_FrameCounter, (unsigned)CTimer::m_snTimeInMilliseconds,
             FrontEndMenuManager.m_field5c ? ", in the menu" : "", CLoadingScreen::IsActive() ? ", loading" : "");
}

// A crash prints the game state and a backtrace to stderr (no Windows crash dialog to fall back on).
// On Android the stderr pipe's reader dies with the process, so the report also goes straight
// to port.log (main.c's PortLogDirect); the addresses are the module's, for addr2line after the fact.
#if defined(__ANDROID__)
extern "C" void PortLogDirect(const char *text, int length);
static void CrashWrite(const char *text)
{
    PortLogDirect(text, (int)strlen(text));
}
static void CrashWriteN(const char *text, int length)
{
    PortLogDirect(text, length);
}
#else
static void CrashWrite(const char *text)
{
    if (write(2, text, strlen(text)) < 0) {
    }
}
static void CrashWriteN(const char *text, int length)
{
    if (write(2, text, length) < 0) {
    }
}
#endif

static void CrashDumpMaps(void)
{
    int fd = open("/proc/self/maps", O_RDONLY);
    char buffer[4096];
    ssize_t received;
    size_t total = 0;

    if (fd < 0) {
        CrashWrite("  (no /proc/self/maps)\n");
        return;
    }
    CrashWrite("--- /proc/self/maps ---\n");
    while ((received = read(fd, buffer, sizeof(buffer))) > 0 && total < 65536) {
        CrashWriteN(buffer, (int)received);
        total += (size_t)received;
    }
    CrashWrite("\n--- end /proc/self/maps ---\n");
    close(fd);
}

static uintptr_t crashBase;

static void CrashLogAddress(const char *label, int index, uintptr_t address)
{
    char text[768];
    int length;

#if defined(__ANDROID__)
    Dl_info symbol;
    memset(&symbol, 0, sizeof(symbol));
    if (dladdr((void *)address, &symbol)) {
        const uintptr_t module_base = (uintptr_t)symbol.dli_fbase;
        if (!crashBase && module_base)
            crashBase = module_base;
        if (symbol.dli_sname) {
            length = snprintf(text, sizeof(text), "  %s#%02d %p %s+0x%lx module=%s base=%p off=0x%lx\n",
                              label, index, (void *)address, symbol.dli_sname,
                              (unsigned long)(address - (uintptr_t)symbol.dli_saddr),
                              symbol.dli_fname ? symbol.dli_fname : "?", (void *)module_base,
                              (unsigned long)(address - module_base));
        } else {
            length = snprintf(text, sizeof(text), "  %s#%02d %p %s+0x%lx base=%p\n", label, index,
                              (void *)address, symbol.dli_fname ? symbol.dli_fname : "?",
                              (unsigned long)(address - module_base), (void *)module_base);
        }
    } else {
        length = snprintf(text, sizeof(text), "  %s#%02d %p (no dladdr)\n", label, index, (void *)address);
    }
#else
    length = snprintf(text, sizeof(text), "  %s#%02d %p\n", label, index, (void *)address);
#endif
    if (length > 0)
        CrashWrite(text);
}

struct CrashUnwindState {
    int count;
};

static _Unwind_Reason_Code CrashUnwindFrame(struct _Unwind_Context *context, void *argument)
{
    CrashUnwindState *state = (CrashUnwindState *)argument;
    const uintptr_t address = (uintptr_t)_Unwind_GetIP(context);
    if (address) {
        CrashLogAddress("bt", state->count, address);
        state->count++;
    }
    return state->count >= 64 ? _URC_END_OF_STACK : _URC_NO_REASON;
}

static void CrashHandler(int signal, siginfo_t *info, void *context)
{
    void *frames[64];
    char text[512];
    uintptr_t pc = 0;
    int length, i, count;
    const char *fault_kind = "fault";
    const int code = info ? info->si_code : 0;

    if (signal == SIGSEGV) {
        if (code == 1)
            fault_kind = "SEGV_MAPERR";
        else if (code == 2)
            fault_kind = "SEGV_ACCERR";
        else
            fault_kind = "SEGV";
    } else if (signal == SIGBUS) {
        fault_kind = "SIGBUS";
    } else if (signal == SIGILL) {
        fault_kind = "SIGILL";
    } else if (signal == SIGFPE) {
        fault_kind = "SIGFPE";
    } else if (signal == SIGABRT) {
        fault_kind = "SIGABRT";
    }

#if defined(__aarch64__)
    if (context)
        pc = (uintptr_t)((ucontext_t *)context)->uc_mcontext.pc;
#endif

    length = snprintf(text, sizeof(text),
                      "\n*** CRASH: signal %d (%s) code %d fault %p pc %p state %u frame %u\n",
                      signal, fault_kind, code, info ? info->si_addr : NULL, (void *)pc,
                      (unsigned)gGameState, (unsigned)CTimer::m_FrameCounter);
    CrashWrite(text);
    if (pc)
        CrashLogAddress("pc", 0, pc);

#if defined(__aarch64__)
    if (context) {
        ucontext_t *uc = (ucontext_t *)context;
        for (i = 0; i < 31; i++) {
            length = snprintf(text, sizeof(text), "  x%02d=%p\n", i,
                              (void *)(uintptr_t)uc->uc_mcontext.regs[i]);
            CrashWrite(text);
        }
        length = snprintf(text, sizeof(text), "  sp=%p pc=%p pstate=%#llx\n",
                          (void *)(uintptr_t)uc->uc_mcontext.sp, (void *)(uintptr_t)uc->uc_mcontext.pc,
                          (unsigned long long)uc->uc_mcontext.pstate);
        CrashWrite(text);
        CrashLogAddress("lr", 0, (uintptr_t)uc->uc_mcontext.regs[30]);
    }
#endif

    CrashDumpMaps();

    CrashUnwindState state = {0};
    _Unwind_Backtrace(CrashUnwindFrame, &state);
    if (state.count == 0) {
        count = backtrace(frames, 64);
        for (i = 0; i < count; i++)
            CrashLogAddress("raw", i, (uintptr_t)frames[i]);
    }

    length = snprintf(text, sizeof(text), "*** CRASH END base %p frames %d (port.log is the game folder's)\n",
                      (void *)crashBase, state.count);
    CrashWrite(text);
    _exit(128 + signal);
}

#if !defined(__APPLE__) && !defined(__ANDROID__)  // Mach-O and Android have no __executable_start
// a hardened toolchain's stack protector names the function whose frame was overrun, which glibc's doesn't
extern "C" char __executable_start;
extern "C" void __stack_chk_fail(void)
{
    char text[128];
    int length = snprintf(text, sizeof(text), "stack overrun in the function at %p (base %p, game state %u)\n",
                          __builtin_return_address(0), (void *)&__executable_start, (unsigned)gGameState);
    if (write(2, text, length) < 0) {
    }
    _exit(134);
}
#endif

#if defined(__ANDROID__)
// SDL2's Android activity calls SDL_main, which calls this (port/android/app/src/main/cpp/main.c)
extern "C" int gtasa_main(int argc, char **argv)
#else
int main(int argc, char **argv)
#endif
{
    bool8 firstRun = true;
    const bool multiplayer = PortMultiplayerMode() != 0;
    PortLogInfo("game", "gtasa_main begin (multiplayer=%d argc=%d)", multiplayer ? 1 : 0, argc);
    RwV2d pos;
    uint32 lastState = ~0u;
    bool trace = getenv("GTASA_PORT_TRACE") != NULL;
    bool rateTrace = portRateTrace = getenv("GTASA_PORT_RATE") != NULL;
    int cmdShow = 1;  // WinMain's (SW_SHOWNORMAL): CreateVideoPlayer takes it and doesn't use it

    // the window and GL context only, then out (CI's check of the renderer's start with no game files)
    if (getenv("GTASA_PORT_RENDER_CHECK"))
        return PortWindowRenderCheck();
    // the system's GL, EGL and Vulkan, reported and out (#4745): no game files needed
    for (int i = 1; i < argc; i++)
        if (strcmp(argv[i], "--diagnose") == 0)
            return PortDiagnose();

    // the game's folder, before anything reads it (CFileMgr::Initialise takes the working directory)
    if (!PortSelectDataDirectory(&argc, argv)) {
        PortLogError("game", "PortSelectDataDirectory failed");
        return 1;
    }
    PortLogInfo("game", "data directory selected");

    // The Android build is unmodded: the modloader is not initialised, so nothing
    // in GTA-SA/modloader/ can replace a game file. The desktop builds keep it.
#if !defined(__ANDROID__)
    PortModLoaderInitialise();
#endif
    // the player's arm64 plugins, from the folders and global.ini rules of
    // Ultimate ASI Loader (platform/asi_loader.cpp): after the modloader, before
    // the game opens anything
    PortAsiLoaderInitialise();

    {
        // on a stack of its own, as a crash may be the stack's
        static char crashStack[65536];
        stack_t alternate;
        alternate.ss_sp = crashStack;
        alternate.ss_size = sizeof(crashStack);
        alternate.ss_flags = 0;
        sigaltstack(&alternate, NULL);
        struct sigaction action;
        memset(&action, 0, sizeof(action));
        action.sa_sigaction = CrashHandler;
        action.sa_flags = SA_ONSTACK | SA_RESETHAND | SA_SIGINFO;
        sigaction(SIGSEGV, &action, NULL);
        sigaction(SIGBUS, &action, NULL);
        sigaction(SIGFPE, &action, NULL);
        sigaction(SIGABRT, &action, NULL);
    }
    PortLogInfo("game", "crash handler installed (SIGSEGV/SIGBUS/SIGFPE/SIGABRT)");
    PortHangWatchdogStart(DescribeGameForHang);

    if (!PortWindowInitialise()) {
        PortLogError("game", "PortWindowInitialise failed");
        return 1;
    }
    PortLogInfo("game", "window layer initialised");

    if (RsEventHandler(rsINITIALIZE, NULL) == rsEVENTERROR) {
        PortLogError("game", "rsINITIALIZE failed");
        return 1;
    }
    PortLogInfo("game", "runtime initialised");

    for (int i = 1; i < argc; i++)
        RsEventHandler(rsPREINITCOMMANDLINE, argv[i]);

    // the non-matching builds' selection window, on every start (#4686; none on macOS, which has one renderer):
    // EXIT ends the game here, as PC's dialog's does in psSelectDevice
    if (!PortSelectDevice()) {
        RsEventHandler(rsTERMINATE, NULL);
        return 0;
    }

    PSGLOBAL(m_field0) = PortWindowCreate(RsGlobal.appName, RsGlobal.screenWidth, RsGlobal.screenHeight, false);
    // no window for the renderer (no GL path worked, or SDL can't make a Vulkan window): said, and out (#4745)
    if (!PSGLOBAL(m_field0)) {
        PortLogError("game", "PortWindowCreate failed: %s", PortWindowLastError());
        PortRendererStartFailed(PortWindowLastError());
        RsEventHandler(rsTERMINATE, NULL);
        return 1;
    }
    PortLogInfo("game", "window created %dx%d", RsGlobal.screenWidth, RsGlobal.screenHeight);
    // the window class's WM_SETCURSOR: no system cursor over the window (the menus draw their own)
    PortWindowShowCursor(false);

    ControlsManager.MakeControllerActionsBlank();
    ControlsManager.InitDefaultControlConfiguration();
    if (SUCCEEDED(unused_DiCreate8())) {
        DInput_InitMouseDevice(false);
        diPadInit();
    }
#if defined(__ANDROID__)
    // On Android the on-screen pad is a real game controller, so the game runs in its
    // console (joypad) mode from the first frame. Activities and missions that ask
    // IS_PC_USING_JOYPAD then take their controller path instead of waiting for a mouse
    // or keyboard that a phone does not have.
    FrontEndMenuManager.m_ControlMethod = CONTROL_METHOD_JOYPAD;
    // The camera is the mouse's, though: the touch overlay drags the view by sending
    // relative mouse motion (window_sdl2.cpp's PortWindowGetMouseState feeds it to
    // DirectInput), and PC's third-person camera only reads the mouse when this is set.
    // Mouse steering and flying would turn the car from the same drag, so they stay off.
    CCamera::m_bUseMouse3rdPerson = true;
    CVehicle::m_bEnableMouseSteering = false;
    CVehicle::m_bEnableMouseFlying = false;
#endif
    ControlsManager.InitDefaultControlConfigMouse(MousePointerStateHelper.GetMouseSetUp(),
                                                  FrontEndMenuManager.m_ControlMethod == 0);

    if (!RsEventHandler(rsRWINITIALIZE, PSGLOBAL(m_field0))) {
        PortWindowDestroy();
        PortRendererStartFailed(PortRenderFailure());
        RsEventHandler(rsTERMINATE, NULL);
        return 1;
    }
    PortRendererStarted();

    for (int i = 1; i < argc; i++)
        RsEventHandler(rsCOMMANDLINE, argv[i]);

    {
        RwRect rect = {0, 0, RsGlobal.screenWidth, RsGlobal.screenHeight};
        RsEventHandler(rsCAMERASIZE, &rect);
    }

    PortWindowShow();

    CFileMgr::SetDirMyDocuments();
    s_native file = CFileMgr::OpenFile("gta_sa.set", "rb");
    if (file) {
        if (!ControlsManager.LoadSettings(file))
            ControlsManager.ReinitControls();
        CFileMgr::CloseFile(file);
    }
    CFileMgr::SetDir("");
#if defined(__ANDROID__)
    // gta_sa.set may remember the mouse from a file copied off a PC: the phone's pad
    // is still the controller the game has to see.
    FrontEndMenuManager.m_ControlMethod = CONTROL_METHOD_JOYPAD;
    // but the camera is the touch drag's, sent as relative mouse motion
    CCamera::m_bUseMouse3rdPerson = true;
    CVehicle::m_bEnableMouseSteering = false;
    CVehicle::m_bEnableMouseFlying = false;
    // and its D-pad still answers conversations: right = yes, left = no
    EnsureTouchDPadBindings();
#endif
    // the selection window's resolution, now that the controls in memory are the file's (see dialogModeToSave)
    if (dialogModeToSave) {
        dialogModeToSave = false;
        FrontEndMenuManager.SaveSettings();
    }

    while (true) {
        pos.x = RsGlobal.screenWidth * 0.5f;
        pos.y = RsGlobal.screenHeight * 0.5f;
        bRWInitialised = TRUE;
        RsMouseSetPos(&pos);
        gamma.init();

        while (!RsGlobal.quit && !FrontEndMenuManager.m_WantsToRestartGame) {
            MessageLoop();
            if (RsGlobal.quit)
                break;
            if (!ForegroundApp) {
                if (rateTrace && !windowAwaySince)
                    windowAwaySince = PortNanoseconds();
                bWindowActive = FALSE;
                Sleep(100);
                continue;
            }
            if (windowAwaySince) {
                windowAway += PortNanoseconds() - windowAwaySince;
                windowAwaySince = 0;
            }

            if (gGameState != lastState) {
                PortLogInfo("game", "state %u -> %u (frame %u, game time %u ms)", (unsigned)lastState,
                            (unsigned)gGameState, (unsigned)CTimer::m_FrameCounter,
                            (unsigned)CTimer::m_snTimeInMilliseconds);
                if (trace)
                    fprintf(stderr, "game state %u\n", (unsigned)gGameState);
                lastState = gGameState;
            }
#if defined(__ANDROID__)
            // The on-screen pad follows the game: on foot, in a vehicle, or in a menu. Only changes cross into Java;
            // SDL_AndroidSendMessage posts them to GameActivity.onUnhandledMessage.
            {
                // Keep the phone in console mode even if a copied gta_sa.set or the game's
                // own menu says mouse: the overlay only speaks the pad's language. The
                // camera still reads the mouse, which is how the drag reaches it; mouse
                // steering and flying are off so a drag turns the head, not the car.
                if (FrontEndMenuManager.m_ControlMethod != CONTROL_METHOD_JOYPAD ||
                    !CCamera::m_bUseMouse3rdPerson || CVehicle::m_bEnableMouseSteering ||
                    CVehicle::m_bEnableMouseFlying) {
                    FrontEndMenuManager.m_ControlMethod = CONTROL_METHOD_JOYPAD;
                    CCamera::m_bUseMouse3rdPerson = true;
                    CVehicle::m_bEnableMouseSteering = false;
                    CVehicle::m_bEnableMouseFlying = false;
                }
                static int padState = -1;
                int now = 0;
                if (gGameState == GS_PLAYING_GAME && FindPlayerVehicle(0))
                    now |= 1;
                if (gGameState == GS_FRONTEND || FrontEndMenuManager.m_field5c)
                    now |= 2;
                // the map screen: Circle marks the waypoint there, as on the pad
                if (gGameState == GS_FRONTEND && PortIsMapScreen())
                    now |= 4;
                // a conversation is waiting for D-pad right (yes) or left (no)
                if (gGameState == GS_PLAYING_GAME && PortConversationPrompt())
                    now |= 8;
                if (now != padState) {
                    padState = now;
                    SDL_AndroidSendMessage(0x8001, now);
                }
            }
#endif
            SampleFrameRate();
#if defined(__ANDROID__)
            PortMultiplayerFrame();
#endif
            switch (gGameState) {
            case GS_START_UP:
                if (multiplayer) {
                    PortLogInfo("game", "multiplayer: skipping splashes and movies, going to GS_INIT_ONCE");
                    gGameState = GS_INIT_ONCE;
                    break;
                }
                CLoadingScreen::LoadSplashes(true, false);
                CLoadingScreen::Init(true, true);
                CLoadingScreen::DoPCTitleFadeIn();
                CLoadingScreen::DoPCTitleFadeOut();
                CLoadingScreen::Shutdown(false);
                CLoadingScreen::LoadSplashes(true, true);
                CLoadingScreen::Init(true, true);
                CLoadingScreen::DoPCTitleFadeIn();
                CLoadingScreen::DoPCTitleFadeOut();
                CLoadingScreen::Shutdown(false);
                gGameState = GS_INIT_LOGO_MPEG;
                break;
            case GS_INIT_LOGO_MPEG:
                if (!dontCreateVideoPlayer)
                {
                    CreateVideoPlayer(cmdShow, "movies\\Logo.mpg");
                }

                gGameState = GS_LOGO_MPEG;
                break;

            // osw.cpp's skip test, one copy per state as there. The port's addition: a movie whose graph couldn't
            // be made (no file, no decoder, the null build's DirectShow) is skipped; osw.cpp waits for a key there
            case GS_LOGO_MPEG:
                CPad::UpdatePads();

                if (dontCreateVideoPlayer || !mediaControl || ControlsManager.GetJoyButtonJustDown() ||
                    CPad::GetPad(0)->NewState.CheckForInput() || CPad::GetPad(0)->GetLeftMouseButtonJustDown() ||
                    CPad::GetPad(0)->GetReturnJustDown() || CPad::GetPad(0)->GetKeyJustDown(' ') ||
                    CPad::GetPad(0)->GetAltJustDown() || CPad::GetPad(0)->GetTabJustDown())
                {
                    gGameState++;
                }

                break;

            case GS_INTRO_MPEG:
                CPad::UpdatePads();

                if (dontCreateVideoPlayer || !mediaControl || ControlsManager.GetJoyButtonJustDown() ||
                    CPad::GetPad(0)->NewState.CheckForInput() || CPad::GetPad(0)->GetLeftMouseButtonJustDown() ||
                    CPad::GetPad(0)->GetReturnJustDown() || CPad::GetPad(0)->GetKeyJustDown(' ') ||
                    CPad::GetPad(0)->GetAltJustDown() || CPad::GetPad(0)->GetTabJustDown())
                {
                    gGameState++;
                }

                break;

            case GS_INIT_INTRO_MPEG:
                if (mediaControl)
                {
                    mediaControl->Stop();
                }

                ReleaseVideoPlayer();

                if (FrontEndMenuManager.OS_Language == 0x0c || FrontEndMenuManager.OS_Language == 0x07)
                {
                    CreateVideoPlayer(cmdShow, "movies\\GTAtitlesGER.mpg");
                }
                else
                {
                    CreateVideoPlayer(cmdShow, "movies\\GTAtitles.mpg");
                }

                gGameState = GS_INTRO_MPEG;
                break;

            case GS_INIT_ONCE:
                if (mediaControl)
                {
                    mediaControl->Stop();
                }

                ReleaseVideoPlayer();

                PortLogInfo("game", "GS_INIT_ONCE: CLoadingScreen::Init done");
                CLoadingScreen::Init(true, false);
                if (!multiplayer)
                    CLoadingScreen::DoPCTitleFadeIn();
                PortLogInfo("game", "GS_INIT_ONCE: CGame::InitialiseEssentialsAfterRW begin");
                if (!CGame::InitialiseEssentialsAfterRW()) {
                    PortLogError("game", "GS_INIT_ONCE: InitialiseEssentialsAfterRW failed; quitting");
                    RsGlobal.quit = TRUE;
                }
                PortLogInfo("game", "GS_INIT_ONCE: CGame::InitialiseCoreDataAfterRW begin");
                CGame::InitialiseCoreDataAfterRW();
                PortLogInfo("game", "GS_INIT_ONCE: done, next state %s",
                            multiplayer ? "GS_INIT_PLAYING_GAME" : "GS_INIT_FRONTEND");
                gGameState = multiplayer ? GS_INIT_PLAYING_GAME : GS_INIT_FRONTEND;
                break;
            case GS_INIT_FRONTEND:
                FrontEndMenuManager.m_field33 = true;
                FrontEndMenuManager.m_MainMenu = true;
                if (videoModeNotSelected) {
                    FrontEndMenuManager.m_PrefsResolution = GcurSelVM;
                    FrontEndMenuManager.m_PrefsResolutionDisp = GcurSelVM;
                    videoModeNotSelected = FALSE;
                }
                gGameState = GS_FRONTEND;
                CLoadingScreen::DoPCTitleFadeOut();
                break;
            case GS_FRONTEND:
                if (!windowMinimised)
                    RsEventHandler(rsFRONTENDIDLE, NULL);
                // a test run (no input): $GTASA_PORT_PLAY leaves the menu at once, as "start game" does. The menu
                // also ends the user pause its opening started (CMenuManager's exit, Frontend.cpp), or the game's
                // timer stays paused: no fade in (DoFade returns), and a dark screen over the last loading screen.
                // The exit also sets the brightness's gamma ramp
                if (getenv("GTASA_PORT_PLAY") && FrontEndMenuManager.m_field5c) {
                    FrontEndMenuManager.m_field5c = false;
                    CTimer::EndUserPause();
                    gamma.setGamma(FrontEndMenuManager.m_field3c / BRIGHTNESS_GAMMA_SCALE, true);
                }
                if (FrontEndMenuManager.m_field5c && !FrontEndMenuManager.WantsToLoad)
                    break;
                gGameState = GS_INIT_PLAYING_GAME;
                if (!FrontEndMenuManager.WantsToLoad)
                    break;
                // fall through, as osw.cpp's does
            case GS_INIT_PLAYING_GAME:
                PortLogInfo("game", "GS_INIT_PLAYING_GAME: AudioEngine.StartLoadingTune begin");
                AudioEngine.StartLoadingTune();
                PortLogInfo("game", "GS_INIT_PLAYING_GAME: InitialiseGame begin");
                InitialiseGame();
                PortLogInfo("game", "GS_INIT_PLAYING_GAME: InitialiseGame done, multiplayer=%d player=%p",
                            multiplayer ? 1 : 0, (void *)FindPlayerPed(0));
                if (multiplayer)
                    StartMultiplayerPlayer();
                PortLogInfo("game", "GS_INIT_PLAYING_GAME: setting GS_PLAYING_GAME");
                gGameState = GS_PLAYING_GAME;
                FrontEndMenuManager.m_MainMenu = false;
                PortLogInfo("game", "GS_INIT_PLAYING_GAME: AudioEngine.InitialisePostLoading begin");
                AudioEngine.InitialisePostLoading();
                PortLogInfo("game", "GS_INIT_PLAYING_GAME: done");
                // a test run's: $GTASA_PORT_FRAMELIMITER=0 or 1 sets the menu's frame limiter whatever the settings
                // say, to measure with it off (#4654)
                if (const char *limiter = getenv("GTASA_PORT_FRAMELIMITER"))
                    FrontEndMenuManager.m_PrefsFrameLimiter = atoi(limiter) != 0;
                break;
            case GS_PLAYING_GAME: {
#if defined(GTA_FIXES)
                if (bRWInitialised) {  // the frame limit (#4932)
                    WaitForFrameLimit();
                    RsEventHandler(rsIDLE, (void *)TRUE);
                }
#else
                float cycles = (float)CTimer::GetCurrentTimeInCycles();
                float ms = cycles / (float)CTimer::GetCyclesPerMillisecond();
                if (bRWInitialised &&
                    ((!FrontEndMenuManager.m_PrefsFrameLimiter && CReplay::Mode != REPLAY_MODE_PLAYBACK &&
                      !AudioEngine.IsBeatInfoPresent()) ||
                     1000.0f / RsGlobal.maxFPS < ms))
                    RsEventHandler(rsIDLE, (void *)TRUE);
                // the port's: osw.cpp spins through the frame limiter's wait (a core at 100% for the 25 fps of
                // RsGlobal.maxFPS); this sleeps through it but its last millisecond, so the frame starts when it
                // did (#4654)
                else if (bRWInitialised && 1000.0f / RsGlobal.maxFPS - ms > 2.0f)
                    usleep((useconds_t)((1000.0f / RsGlobal.maxFPS - ms - 1.0f) * 1000.0f));
#endif
                if (rateTrace)
                    TraceGameRate();
                // a test pad file's "mode <n>": the menu's resolution change (Frontend_PC.cpp's), for tests of the
                // renderers' mode changes in play (#4719)
                int testMode = PortTakeTestModeRequest();
                if (testMode >= 0 && testMode < RwEngineGetNumVideoModes()) {
                    FrontEndMenuManager.m_PrefsResolution = FrontEndMenuManager.m_PrefsResolutionDisp = testMode;
                    CSettings__SetCurrentVideoMode(testMode);
                    CPostEffects::DoScreenModeDependentInitializations();
                }
                break;
            }
            }
            bWindowActive = TRUE;
        }

        bRWInitialised = FALSE;
        FrontEndMenuManager.UnloadTextures();
        if (!FrontEndMenuManager.m_WantsToRestartGame)
            break;

        CCheat::ResetCheats();
        CPad::StopPadsShaking();
        CTimer::Stop();
        if (FrontEndMenuManager.WantsToLoad) {
            CGame::ShutDownForRestart();
            CGame::InitialiseWhenRestarting();
            FrontEndMenuManager.WantsToLoad = false;
        } else if (firstRun) {
            CTimer::Stop();
            gGameState = FrontEndMenuManager.m_field5e == 1 ? GS_INIT_FRONTEND : GS_INIT_PLAYING_GAME;
        } else {
            CCheat::ResetCheats();
            CGame::ShutDownForRestart();
            CTimer::Stop();
            CGame::InitialiseWhenRestarting();
        }
        firstRun = false;
        FrontEndMenuManager.m_field5e = false;
        FrontEndMenuManager.m_WantsToRestartGame = false;
    }

    if (gGameState == GS_PLAYING_GAME)
        CGame::Shutdown();
    // osw.cpp shuts the audio engine down whatever the state, but it is only initialised in GS_INIT_ONCE
    // (CGame::InitialiseCoreDataAfterRW). Quitting during the start-up movies would reach Shutdown's
    // ReportFrontendAudioEvent, which reads CAEAudioEntity::m_pAudioEventVolumes while it is still NULL: a crash
    // in the original too (AddAudioEvent at 0x4dd5a3). The port skips it until the engine has been set up (#4563).
    if (gGameState > GS_INIT_ONCE)
        AudioEngine.Shutdown();
    FreeVideoModeList();
    RsEventHandler(rsRWTERMINATE, NULL);
    PortWindowDestroy();
    RsEventHandler(rsTERMINATE, NULL);
    PortWindowShutdown();
    CMemoryMgr::Shutdown();
    PortLogInfo("game", "gtasa_main returning 0 (state=%u frame=%u)", (unsigned)gGameState,
                (unsigned)CTimer::m_FrameCounter);
    return 0;
}
