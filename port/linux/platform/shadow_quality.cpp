// The launcher's Shadows setting, for Android: GateActivity writes "shadows=off|low|high" to launcher.conf and main.c
// passes it on as GTASA_PORT_SHADOWS. Desktop builds keep PC's full path.
//
// 0 off: neither the map's baked shadows nor the stored ones (object, tree, pole, light) are drawn, and no real-time
// shadow camera is rendered.
// 1 low (Android's default): the baked map shadows are skipped, the real-time shadow pool is 8 instead of 16, the
// resample is 32 x 32 with one blur pass and each shadow's camera updates every other frame.
// 2 high: PC's own path: baked shadows, 16 real-time shadows, 64 x 64 resample, four blur passes, every frame.
#include <stdlib.h>
#include <string.h>

extern "C" int PortShadowQuality()
{
#if defined(__ANDROID__)
    const char *setting = getenv("GTASA_PORT_SHADOWS");
    if (setting != NULL) {
        if (strcmp(setting, "off") == 0)
            return 0;
        if (strcmp(setting, "high") == 0)
            return 2;
    }
    return 1;
#else
    return 2;
#endif
}
