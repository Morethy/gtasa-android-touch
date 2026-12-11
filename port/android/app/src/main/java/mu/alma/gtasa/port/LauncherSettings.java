package mu.alma.gtasa.port;

/** Keys and defaults shared by the launcher and the game activity. */
final class LauncherSettings {
    static final String PREFS = "launcher";

    static final String KEY_DIR = "game_dir";
    static final String KEY_RESOLUTION = "resolution";
    static final String KEY_FULLSCREEN = "fullscreen";
    static final String KEY_RENDERER = "renderer";
    static final String KEY_CONTROLS = "show_controls";
    static final String KEY_FPS = "fps_counter";
    static final String KEY_AUDIO = "audio";
    static final String KEY_TOUCH_LAYOUT = "touch_layout_v2";
    static final String KEY_LOOK_SENSITIVITY = "look_sensitivity";
    static final String KEY_LOOK_INVERT_X = "look_invert_x";
    static final String KEY_LOOK_INVERT_Y = "look_invert_y";
    static final String KEY_SHADOWS = "shadows";
    static final String KEY_SERVER_HOST = "server_host";
    static final String KEY_SERVER_PORT = "server_port";
    static final String KEY_PLAYER_NAME = "player_name";
    static final String KEY_MULTIPLAYER = "multiplayer_session";

    static final String DEFAULT_DIR = "/storage/emulated/0/GTA-SA";
    static final String DEFAULT_SHADOWS = "low";
    static final String DEFAULT_SERVER_HOST = "";
    static final int DEFAULT_SERVER_PORT = 7777;
    static final String DEFAULT_PLAYER_NAME = "Player";
    static final String RENDERER = "gles2";

    private LauncherSettings() {
    }
}
