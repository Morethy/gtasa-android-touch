/*
 * The Android entry point.
 *
 * SDLActivity loads libSDL2.so and libmain.so and calls SDL_main (SDL.h renames
 * main() to it). This sets up the folders the game expects, redirects the
 * game's stdout/stderr to logcat, and runs the Linux port's entry point
 * (port/linux/platform/osw_linux.cpp, gtasa_main).
 *
 * The game files are the player's own: /storage/emulated/0/GTA-SA must hold
 * models/, data/, audio/ ... (models/gta3.img and data/gta.dat are checked by
 * PortSelectDataDirectory). Nothing of the game ships in the APK.
 */

#include <SDL.h>

#include <android/log.h>
#include <jni.h>

#include "debug_log.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define LOG_TAG "gtasa-android"

/* Bumped with build.gradle's versionName: the launcher shows the same string, so a
 * report can tell a new build from an old one at a glance. */
#ifndef PORT_VERSION
#define PORT_VERSION "1.1.14-touch"
#endif

/* The folder the player copies the PC game into (GateActivity checks it too). */
#define GAME_DIR "/storage/emulated/0/GTA-SA"

extern int gtasa_main(int argc, char **argv);

/* The touch overlay's virtual game controller (platform/window_sdl2.cpp). The pad is
 * attached when the window starts; these two calls move its sticks and press its
 * buttons, so the game runs in its console mode without a physical controller. */
extern void PortVirtualPadAxis(int axis, int value);
extern void PortVirtualPadButton(int button, int down);

/* The activity's pause and resume (platform/osw_linux.cpp): the render thread lets go
 * of the GL context before Android destroys the surface, and takes it back on return. */
extern void PortAndroidActivityPaused(int paused);

/* The frame rate the game drew in the last second (platform/osw_linux.cpp). */
extern int PortFrameRate(void);

/* A tap on the minimap, 0 to 1 across the screen (platform/osw_linux.cpp). */
extern void PortRadarTap(float x, float y);

/* Mission retry/skip (platform/mission_tools.cpp). The failure dialog calls these. */
extern void PortMissionRetry(void);
extern void PortMissionSkip(void);
extern void PortMissionDismissPrompt(void);

JNIEXPORT void JNICALL Java_mu_alma_gtasa_port_GameActivity_nativeLog(JNIEnv *env, jclass clazz, jstring message)
{
    const char *chars;
    (void)clazz;
    if (!message)
        return;
    chars = (*env)->GetStringUTFChars(env, message, NULL);
    if (!chars)
        return;
    PortLogInfo("java", "%s", chars);
    (*env)->ReleaseStringUTFChars(env, message, chars);
}

JNIEXPORT void JNICALL Java_mu_alma_gtasa_port_GameActivity_nativeSetPaused(JNIEnv *env, jclass clazz, jboolean paused)
{
    (void)env;
    (void)clazz;
    PortAndroidActivityPaused(paused ? 1 : 0);
}

JNIEXPORT jint JNICALL Java_mu_alma_gtasa_port_GameActivity_nativeFrameRate(JNIEnv *env, jclass clazz)
{
    (void)env;
    (void)clazz;
    return PortFrameRate();
}

JNIEXPORT void JNICALL Java_mu_alma_gtasa_port_GameActivity_nativeMissionRetry(JNIEnv *env, jclass clazz)
{
    (void)env;
    (void)clazz;
    PortMissionRetry();
}

JNIEXPORT void JNICALL Java_mu_alma_gtasa_port_GameActivity_nativeMissionSkip(JNIEnv *env, jclass clazz)
{
    (void)env;
    (void)clazz;
    PortMissionSkip();
}

JNIEXPORT void JNICALL Java_mu_alma_gtasa_port_GameActivity_nativeMissionDismiss(JNIEnv *env, jclass clazz)
{
    (void)env;
    (void)clazz;
    PortMissionDismissPrompt();
}

JNIEXPORT void JNICALL Java_mu_alma_gtasa_port_TouchControlsView_nativeRadarTap(JNIEnv *env, jclass clazz, jfloat x,
                                                                                jfloat y)
{
    (void)env;
    (void)clazz;
    PortRadarTap((float)x, (float)y);
}

JNIEXPORT void JNICALL Java_mu_alma_gtasa_port_TouchControlsView_nativePadAxis(JNIEnv *env, jclass clazz, jint axis,
                                                                               jint value)
{
    (void)env;
    (void)clazz;
    PortVirtualPadAxis((int)axis, (int)value);
}

JNIEXPORT void JNICALL Java_mu_alma_gtasa_port_TouchControlsView_nativePadButton(JNIEnv *env, jclass clazz, jint button,
                                                                                 jboolean down)
{
    (void)env;
    (void)clazz;
    PortVirtualPadButton((int)button, down ? 1 : 0);
}

/* ---- the game's stdout/stderr into logcat and a file --------------------- */

/* The same output, in the player's game folder: the launcher's Copy log action
 * reads it, so a freeze or a silent game can be diagnosed without adb. */
static FILE *port_log;

static void port_log_open(const char *dir)
{
    char path[1024];
    time_t now;
    struct tm when;
    char stamp[64];

    if (port_log)
        return;
    snprintf(path, sizeof(path), "%s/port.log", dir);
    port_log = fopen(path, "a");
    if (!port_log)
        return;  /* no storage access, or a folder that is not there: logcat only */
    now = time(NULL);
    localtime_r(&now, &when);
    strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &when);
    fprintf(port_log, "\n==== GTA SA Port %s, %s ====\n", PORT_VERSION, stamp);
    fprintf(port_log, "game folder: %s\n", dir);
    fflush(port_log);
    PortLogInfo("boot", "port.log opened at %s (version %s)", path, PORT_VERSION);
}

/* Written straight to port.log from a signal handler (osw_linux.cpp's CrashHandler):
 * the reader thread below dies with the process, so a line sent through the pipe at
 * crash time can be lost. Async-signal-safe: write and fsync only, no stdio. */
void PortLogDirect(const char *text, int length)
{
    if (port_log) {
        if (write(fileno(port_log), text, (size_t)length) < 0) {
        }
        fsync(fileno(port_log));
    }
    if (write(STDERR_FILENO, text, (size_t)length) < 0) {
    }
}

static void *logcat_reader(void *arg)
{
    int fd = (int)(intptr_t)arg;
    char buffer[1024];

    for (;;) {
        ssize_t n = read(fd, buffer, sizeof(buffer) - 1);
        if (n <= 0)
            break;
        buffer[n] = 0;
        __android_log_write(ANDROID_LOG_INFO, LOG_TAG, buffer);
        if (port_log) {
            fwrite(buffer, 1, (size_t)n, port_log);
            fflush(port_log);
        }
    }
    return NULL;
}

static void logcat_start(void)
{
    int fds[2];
    pthread_t thread;

    if (pipe(fds) != 0)
        return;
    dup2(fds[1], STDOUT_FILENO);
    dup2(fds[1], STDERR_FILENO);
    close(fds[1]);
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    if (pthread_create(&thread, NULL, logcat_reader, (void *)(intptr_t)fds[0]) == 0)
        pthread_detach(thread);
}

/* ---- the folders --------------------------------------------------------- */

static int game_files_at(const char *dir)
{
    char path[1024];

    snprintf(path, sizeof(path), "%s/models/gta3.img", dir);
    if (access(path, R_OK) != 0)
        return 0;
    snprintf(path, sizeof(path), "%s/data/gta.dat", dir);
    return access(path, R_OK) == 0;
}

/* Copies a file when the destination is missing: the saves and settings made while the port
 * kept the user folder in the app's private storage. */
static void copy_if_missing(const char *from, const char *to)
{
    FILE *in;
    FILE *out;
    char buffer[16384];
    size_t count;

    if (access(to, F_OK) == 0 || access(from, R_OK) != 0)
        return;
    in = fopen(from, "rb");
    if (!in)
        return;
    out = fopen(to, "wb");
    if (!out) {
        fclose(in);
        return;
    }
    while ((count = fread(buffer, 1, sizeof(buffer), in)) > 0)
        fwrite(buffer, 1, count, out);
    fclose(out);
    fclose(in);
}

/* One-time move of the saves and settings from the old private user folder to the new visible one. */
static void copy_old_user_files(const char *old_dir, const char *new_dir)
{
    static const char *names[] = {"GTASAsf1.b", "GTASAsf2.b", "GTASAsf3.b", "GTASAsf4.b",
                                  "GTASAsf5.b", "GTASAsf6.b", "GTASAsf7.b", "GTASAsf8.b",
                                  "gta_sa.set", "settings.ini", NULL};
    char from[1200];
    char to[1200];
    char marker[1200];
    FILE *done;
    int i;

    snprintf(marker, sizeof(marker), "%s/.migrated", new_dir);
    if (access(marker, F_OK) == 0)
        return;
    for (i = 0; names[i]; i++) {
        snprintf(from, sizeof(from), "%s/%s", old_dir, names[i]);
        snprintf(to, sizeof(to), "%s/%s", new_dir, names[i]);
        copy_if_missing(from, to);
    }
    done = fopen(marker, "wb");
    if (done)
        fclose(done);
}

/* The user's files (saves, gta_sa.set, settings, gallery) live in <game folder>/user, so a downloaded
 * GTASAsf1.b can be dropped in with a file manager, the way modloader folders used to be dropped into
 * the game folder. If that folder cannot be written (the all-files access was not granted), the app's
 * own private user folder is kept instead. */
static void choose_user_folder(const char *game_dir, const char *internal, char *user, unsigned size)
{
    char candidate[1024];

    snprintf(candidate, sizeof(candidate), "%s/user", game_dir);
    mkdir(candidate, 0770);
    if (access(candidate, W_OK) == 0) {
        if (internal && *internal) {
            char old[1024];
            snprintf(old, sizeof(old), "%s/user", internal);
            copy_old_user_files(old, candidate);
        }
        snprintf(user, size, "%s", candidate);
        return;
    }
    if (internal && *internal)
        snprintf(user, size, "%s/user", internal);
    else
        snprintf(user, size, "/data/data/mu.alma.gtasa.port/files/user");
}

/* The launcher's settings (GateActivity writes launcher.conf into the app's files
 * folder): the game folder, the video mode and fullscreen. The native port reads
 * these as the environment variables it already knows. */
static void read_launcher_conf(const char *internal, char *game_dir, size_t game_size)
{
    char path[1024];
    char line[2048];
    FILE *file;

    /* the process outlives the game (SDL unloads libmain.so, then starts it again for
     * the next session), so a setting the launcher no longer wants must not linger */
    unsetenv("GTASA_PORT_VIDEOMODE");
    unsetenv("GTASA_PORT_WINDOWED");
    unsetenv("GTASA_RENDERER");
    unsetenv("GTASA_PORT_AUDIO");
    unsetenv("GTASA_PORT_SHADOWS");
    unsetenv("GTASA_PORT_MP");

    snprintf(path, sizeof(path), "%s/launcher.conf", internal);
    PortLogInfo("boot", "reading launcher settings from %s", path);
    file = fopen(path, "r");
    if (!file) {
        PortLogInfo("boot", "no launcher.conf; using defaults");
        return;
    }
    while (fgets(line, sizeof(line), file)) {
        char *newline = strchr(line, '\n');
        char *equals;
        char *key;
        char *value;
        size_t length;

        if (newline)
            *newline = 0;
        equals = strchr(line, '=');
        if (!equals)
            continue;
        *equals = 0;
        key = line;
        value = equals + 1;
        length = strlen(value);
        while (length > 0 && (value[length - 1] == '\r' || value[length - 1] == ' '))
            value[--length] = 0;

        PortLogInfo("boot", "launcher.conf: %s=%s", key, value);
        if (!strcmp(key, "datadir") && *value)
            snprintf(game_dir, game_size, "%s", value);
        else if (!strcmp(key, "resolution") && *value)
            setenv("GTASA_PORT_VIDEOMODE", value, 1);
        else if (!strcmp(key, "fullscreen") && strcmp(value, "0") == 0)
            setenv("GTASA_PORT_WINDOWED", "1", 1);
        else if (!strcmp(key, "renderer") && *value)
            setenv("GTASA_RENDERER", value, 1);
        else if (!strcmp(key, "audio") && !strcmp(value, "off"))
            setenv("GTASA_PORT_AUDIO", "off", 1);
        else if (!strcmp(key, "shadows") && *value)
            setenv("GTASA_PORT_SHADOWS", value, 1);
        else if (!strcmp(key, "mode") && !strcmp(value, "multiplayer"))
            setenv("GTASA_PORT_MP", "1", 1);
    }
    fclose(file);
}

int main(int argc, char **argv)
{
    static char game[1024];
    static char fallback[1024];
    static char user[1024];
    const char *dir;
    const char *external, *internal;
    char *args[2];
    int result;

    (void)argc;
    (void)argv;

    port_log_open(GAME_DIR);
    logcat_start();
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "GTA SA Port %s", PORT_VERSION);
    PortLogInfo("boot", "==== GTA SA Port %s starting ====", PORT_VERSION);
    PortLogInfo("boot", "argc=%d argv0=%s", argc, argv && argc > 0 ? argv[0] : "(null)");

    /* the launcher's settings, then the folders the game expects */
    internal = SDL_AndroidGetInternalStoragePath();
    PortLogInfo("boot", "internal storage: %s", internal ? internal : "(null)");
    PortLogInfo("boot", "external storage: %s",
                SDL_AndroidGetExternalStoragePath() ? SDL_AndroidGetExternalStoragePath() : "(null)");
    game[0] = 0;
    if (internal) {
        read_launcher_conf(internal, game, sizeof(game));
        snprintf(user, sizeof(user), "%s/user", internal);
    } else {
        snprintf(user, sizeof(user), "/data/data/mu.alma.gtasa.port/files/user");
    }
    mkdir(user, 0770);
    PortLogInfo("boot", "launcher game folder: %s", game[0] ? game : "(none)");
    PortLogInfo("boot", "user folder: %s", user);

    dir = game[0] ? game : GAME_DIR;
    PortLogInfo("boot", "candidate game folder: %s", dir);
    port_log_open(dir);  /* when the player keeps the game somewhere else */

    /* the player's folder, else the app's own external/internal folders (kept apart from
     * the launcher's path, which a fallback must not overwrite) */
    if (!game_files_at(dir)) {
        PortLogWarn("boot", "models/gta3.img or data/gta.dat missing in %s", dir);
        external = SDL_AndroidGetExternalStoragePath();
        if (external) {
            snprintf(fallback, sizeof(fallback), "%s/game", external);
            PortLogInfo("boot", "checking fallback game folder %s", fallback);
            if (game_files_at(fallback)) {
                dir = fallback;
                __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "no game files at %s, using %s", game[0] ? game : GAME_DIR,
                                    dir);
            }
        }
    }
    if (!game_files_at(dir)) {
        internal = SDL_AndroidGetInternalStoragePath();
        if (internal) {
            snprintf(fallback, sizeof(fallback), "%s/game", internal);
            PortLogInfo("boot", "checking fallback game folder %s", fallback);
            if (game_files_at(fallback)) {
                dir = fallback;
                __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "no game files at %s, using %s", game[0] ? game : GAME_DIR,
                                    dir);
            }
        }
    }

    setenv("GTASA_DATA", dir, 1);
    /* the user's files where a file manager can reach them: <game folder>/user */
    choose_user_folder(dir, internal, user, sizeof(user));
    mkdir(user, 0770);
    setenv("GTASA_USER_DIR", user, 1);

    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "game data %s", dir);
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "user files %s", user);
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "video mode %s%s",
                        getenv("GTASA_PORT_VIDEOMODE") ? getenv("GTASA_PORT_VIDEOMODE") : "native",
                        getenv("GTASA_PORT_WINDOWED") ? " (windowed)" : " (fullscreen)");
    fprintf(stderr, "GTA SA Port %s, audio %s\n", PORT_VERSION,
            getenv("GTASA_PORT_AUDIO") ? getenv("GTASA_PORT_AUDIO") : "on");
    PortLogInfo("boot", "final game data: %s", dir);
    PortLogInfo("boot", "final user files: %s", user);
    PortLogInfo("boot", "video mode: %s%s",
                getenv("GTASA_PORT_VIDEOMODE") ? getenv("GTASA_PORT_VIDEOMODE") : "native",
                getenv("GTASA_PORT_WINDOWED") ? " (windowed)" : " (fullscreen)");
    PortLogInfo("boot", "renderer: %s", getenv("GTASA_RENDERER") ? getenv("GTASA_RENDERER") : "(default)");
    PortLogInfo("boot", "audio: %s", getenv("GTASA_PORT_AUDIO") ? getenv("GTASA_PORT_AUDIO") : "on");
    PortLogInfo("boot", "multiplayer mode env: %s",
                getenv("GTASA_PORT_MP") ? getenv("GTASA_PORT_MP") : "(unset)");

    if (chdir(dir) != 0) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "chdir %s failed", dir);
        PortLogError("boot", "chdir %s failed", dir);
    }

    /* the game reads argc/argv for --data and friends; the folders are set above */
    args[0] = (char *)"gta_sa";
    args[1] = NULL;
    PortLogInfo("boot", "entering gtasa_main");
    result = gtasa_main(1, args);

    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "gtasa_main returned %d", result);
    PortLogInfo("boot", "gtasa_main returned %d", result);
    return result;
}
