package mu.alma.gtasa.port;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.text.InputFilter;
import android.text.InputType;
import android.util.DisplayMetrics;
import android.util.Log;
import android.view.Display;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.Spinner;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.FileReader;
import java.io.FileWriter;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * The launcher. It checks the player's own game files and storage access, and
 * offers the settings the game cannot show before it starts: the game folder,
 * the resolution, fullscreen, the graphics driver and the on-screen controls.
 * JOIN SERVER writes those settings to launcher.conf and starts SDLActivity.
 */
public class GateActivity extends Activity {

    private static final String TAG = "GTASAPort";

    private static final int REQUEST_STORAGE = 1;
    private static final int REQUEST_IMPORT_SAVES = 2;
    private static final int REQUEST_ADD_MUSIC = 3;
    private static final String DISCORD_URL = "https://discord.gg/q7F2nTwqey";

    static {
        System.loadLibrary("sampnet");
    }

    private static native String nativeTestServer(String host, int port, String name);

    private static native void nativeLog(String message);

    private SharedPreferences prefs;
    private ExecutorService serverExecutor;

    private TextView status;
    private EditText dirField;
    private EditText serverHostField;
    private EditText serverPortField;
    private EditText playerNameField;
    private TextView serverStatus;
    private Button testServerButton;
    private boolean serverTestRunning;
    private Spinner resolutionSpinner;
    private Spinner rendererSpinner;
    private Spinner shadowsSpinner;
    private Switch fullscreenSwitch;
    private Switch fpsSwitch;
    private Switch controlsSwitch;
    private Switch soundSwitch;
    private Switch invertXSwitch, invertYSwitch;
    private SliderRow lookRow;

    private FrameLayout rootFrame;
    private TouchLayoutEditorView layoutEditor;
    private LinearLayout editorToolbar;
    private Button undoButton, redoButton, propsButton;

    private final List<int[]> resolutions = new ArrayList<int[]>();
    private final List<String> resolutionLabels = new ArrayList<String>();
    private int nativeWidth, nativeHeight;

    private AlertDialog dialog;

    // a label on the left, its value on the right, and a seek bar under them
    private static final class SliderRow {
        SeekBar bar;
        TextView value;
        int min, max;

        int get() {
            return min + bar.getProgress();
        }

        void set(int v) {
            bar.setProgress(Math.max(0, Math.min(max - min, v - min)));
        }
    }

    private void log(String message) {
        Log.i(TAG, message);
        try {
            nativeLog("launcher: " + message);
        } catch (UnsatisfiedLinkError ignored) {
        }
    }

    private void installCrashLogger() {
        final Thread.UncaughtExceptionHandler previous =
                Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler(new Thread.UncaughtExceptionHandler() {
            @Override
            public void uncaughtException(Thread thread, Throwable throwable) {
                log("UNCAUGHT EXCEPTION in " + thread.getName() + "\n"
                        + Log.getStackTraceString(throwable));
                if (previous != null)
                    previous.uncaughtException(thread, throwable);
            }
        });
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        installCrashLogger();
        log("GateActivity.onCreate");
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        prefs = getSharedPreferences(LauncherSettings.PREFS, MODE_PRIVATE);
        serverExecutor = Executors.newSingleThreadExecutor();
        rootFrame = new FrameLayout(this);
        rootFrame.addView(buildUi(), new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        setContentView(rootFrame);
        autoDetectGameFolder();
        updateStatus();
        log("GateActivity.onCreate done");
    }

    @Override
    protected void onResume() {
        super.onResume();
        log("GateActivity.onResume");
        updateStatus();
    }

    @Override
    protected void onPause() {
        log("GateActivity.onPause");
        super.onPause();
        saveSettings();
        if (layoutEditor != null)
            layoutEditor.layout().save(prefs);
        dismissDialog();
    }

    @Override
    protected void onDestroy() {
        log("GateActivity.onDestroy");
        if (serverExecutor != null)
            serverExecutor.shutdownNow();
        super.onDestroy();
    }

    @Override
    public void onBackPressed() {
        if (layoutEditor != null) {
            saveLayoutAndClose();
            return;
        }
        super.onBackPressed();
    }

    // ---- the launcher's screen -------------------------------------------

    private View buildUi() {
        ScrollView scroll = new ScrollView(this);
        GradientDrawable background = new GradientDrawable(
                GradientDrawable.Orientation.TL_BR,
                new int[]{0xFF07090A, 0xFF101716, 0xFF07090A});
        scroll.setBackground(background);
        scroll.setFillViewport(true);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(dp(30), dp(22), dp(30), dp(30));
        scroll.addView(root, new ScrollView.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        TextView eyebrow = text("GTA", 13, 0xFFF0C15A, true);
        eyebrow.setLetterSpacing(0.34f);
        root.addView(eyebrow);

        TextView title = text("SAN ANDREAS", 34, 0xFFF7F8F8, true);
        title.setLetterSpacing(0.045f);
        title.setPadding(0, dp(-4), 0, 0);
        root.addView(title);

        TextView tagline = text("ANDROID PORT  \u00b7  PC ENGINE", 11, 0xFFF0C15A, true);
        tagline.setLetterSpacing(0.26f);
        tagline.setPadding(0, dp(5), 0, dp(2));
        root.addView(tagline);

        TextView buildLabel = text("Build " + installedVersion() + "  \u00b7  private test",
                12, 0xFF8B969B, false);
        buildLabel.setPadding(0, dp(6), 0, 0);
        root.addView(buildLabel);

        View rule = new View(this);
        GradientDrawable ruleBackground = new GradientDrawable(
                GradientDrawable.Orientation.LEFT_RIGHT,
                new int[]{0xFFF0C15A, 0x00F0C15A});
        rule.setBackground(ruleBackground);
        LinearLayout.LayoutParams ruleParams = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(2));
        ruleParams.topMargin = dp(12);
        ruleParams.bottomMargin = dp(12);
        root.addView(rule, ruleParams);

        TextView subtitle = text(
                "Your own copy of GTA San Andreas v1.0, running natively. "
                        + "The APK ships no game files.", 13, 0xFFA7B0B4, false);
        subtitle.setPadding(0, 0, 0, dp(16));
        root.addView(subtitle);

        status = text("", 14, 0xFFF3F5F6, false);
        status.setPadding(dp(16), dp(13), dp(16), dp(13));
        GradientDrawable statusBackground = new GradientDrawable();
        statusBackground.setColor(0xFF131A1B);
        statusBackground.setCornerRadius(dp(8));
        statusBackground.setStroke(dp(1), 0x33F0C15A);
        status.setBackground(statusBackground);
        root.addView(status, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

        LinearLayout accessButtons = new LinearLayout(this);
        accessButtons.setOrientation(LinearLayout.HORIZONTAL);
        accessButtons.setPadding(0, dp(10), 0, dp(4));
        Button grant = new Button(this);
        grant.setText("Grant storage access");
        grant.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                requestStorageAccess();
            }
        });
        Button recheck = new Button(this);
        recheck.setText("Recheck files");
        recheck.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                updateStatus();
            }
        });
        LinearLayout.LayoutParams buttonParams = new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        buttonParams.setMargins(0, 0, dp(8), 0);
        accessButtons.addView(grant, buttonParams);
        accessButtons.addView(recheck, new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        root.addView(accessButtons);

        Button logButton = new Button(this);
        logButton.setText("Copy log (port.log)");
        logButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                copyLog();
            }
        });
        root.addView(logButton, matchWrap());

        // game folder
        addSection(root, "GAME FILES");
        dirField = new EditText(this);
        dirField.setSingleLine(true);
        dirField.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        dirField.setText(prefs.getString(LauncherSettings.KEY_DIR, LauncherSettings.DEFAULT_DIR));
        dirField.setTextColor(0xFFE8ECEE);
        dirField.setHintTextColor(0xFF6B747A);
        root.addView(dirField, matchWrap());

        LinearLayout folderButtons = new LinearLayout(this);
        folderButtons.setOrientation(LinearLayout.HORIZONTAL);
        Button chooseFolder = new Button(this);
        chooseFolder.setText("Choose folder");
        chooseFolder.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                showFolderPicker();
            }
        });
        Button findFolder = new Button(this);
        findFolder.setText("Find automatically");
        findFolder.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                if (!autoDetectGameFolder())
                    Toast.makeText(GateActivity.this,
                            "No game folder found. Tap Choose folder and pick the folder "
                                    + "that contains models/ and data/.",
                            Toast.LENGTH_LONG).show();
                updateStatus();
            }
        });
        LinearLayout.LayoutParams folderButtonParams = new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        folderButtonParams.setMargins(0, 0, dp(8), 0);
        folderButtons.addView(chooseFolder, folderButtonParams);
        folderButtons.addView(findFolder, new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        root.addView(folderButtons, matchWrap());

        TextView folderNote = text(
                "The game files can live in any folder. Pick the one that contains models/ "
                        + "and data/ \u2014 for example Download/GTA San Andreas. The default is "
                        + LauncherSettings.DEFAULT_DIR + ".",
                12, 0xFF7D878D, false);
        folderNote.setPadding(0, dp(2), 0, dp(4));
        root.addView(folderNote);

        addSection(root, "MULTIPLAYER");
        TextView serverNote = text(
                "JOIN SERVER connects straight to this server: no single-player, no story. "
                        + "The check performs the SA-MP handshake, authentication and join, "
                        + "then disconnects, leaving the game untouched.",
                12, 0xFF7D878D, false);
        serverNote.setPadding(0, 0, 0, dp(6));
        root.addView(serverNote);

        serverHostField = new EditText(this);
        serverHostField.setSingleLine(true);
        serverHostField.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        serverHostField.setHint("Server address or IP");
        serverHostField.setText(prefs.getString(LauncherSettings.KEY_SERVER_HOST,
                LauncherSettings.DEFAULT_SERVER_HOST));
        serverHostField.setTextColor(0xFFE8ECEE);
        serverHostField.setHintTextColor(0xFF6B747A);
        root.addView(serverHostField, matchWrap());

        serverPortField = new EditText(this);
        serverPortField.setSingleLine(true);
        serverPortField.setInputType(InputType.TYPE_CLASS_NUMBER);
        serverPortField.setFilters(new InputFilter[]{new InputFilter.LengthFilter(5)});
        serverPortField.setHint("Port");
        serverPortField.setText(String.valueOf(prefs.getInt(LauncherSettings.KEY_SERVER_PORT,
                LauncherSettings.DEFAULT_SERVER_PORT)));
        serverPortField.setTextColor(0xFFE8ECEE);
        serverPortField.setHintTextColor(0xFF6B747A);
        root.addView(serverPortField, matchWrap());

        playerNameField = new EditText(this);
        playerNameField.setSingleLine(true);
        playerNameField.setInputType(InputType.TYPE_CLASS_TEXT);
        playerNameField.setFilters(new InputFilter[]{new InputFilter.LengthFilter(24)});
        playerNameField.setHint("Player name");
        playerNameField.setText(prefs.getString(LauncherSettings.KEY_PLAYER_NAME,
                LauncherSettings.DEFAULT_PLAYER_NAME));
        playerNameField.setTextColor(0xFFE8ECEE);
        playerNameField.setHintTextColor(0xFF6B747A);
        root.addView(playerNameField, matchWrap());

        testServerButton = new Button(this);
        testServerButton.setText("Test server join");
        testServerButton.setTextSize(15);
        testServerButton.setTypeface(testServerButton.getTypeface(),
                android.graphics.Typeface.BOLD);
        testServerButton.setAllCaps(false);
        testServerButton.setTextColor(0xFFF0C15A);
        GradientDrawable testServerBackground = new GradientDrawable();
        testServerBackground.setColor(0xFF171D1E);
        testServerBackground.setCornerRadius(dp(6));
        testServerBackground.setStroke(dp(1), 0x66F0C15A);
        testServerButton.setBackground(testServerBackground);
        testServerButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                testServer();
            }
        });
        LinearLayout.LayoutParams testServerParams = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(48));
        testServerParams.topMargin = dp(8);
        root.addView(testServerButton, testServerParams);

        serverStatus = text("Not tested.", 13, 0xFFA7B0B4, false);
        serverStatus.setPadding(dp(16), dp(13), dp(16), dp(13));
        GradientDrawable serverStatusBackground = new GradientDrawable();
        serverStatusBackground.setColor(0xFF131A1B);
        serverStatusBackground.setCornerRadius(dp(8));
        serverStatusBackground.setStroke(dp(1), 0x33F0C15A);
        serverStatus.setBackground(serverStatusBackground);
        root.addView(serverStatus, matchWrap());

        // save files: the game reads and writes them in <game folder>/user, where a file manager can reach them
        addSection(root, "SAVE FILES");
        TextView saveNote = text(
                "Saves live in <game folder>/user as GTASAsf1.b \u2026 GTASAsf8.b, so a downloaded "
                        + "PC save can be copied there with any file manager. Saves made before this "
                        + "build are moved over the first time the game starts.",
                12, 0xFF7D878D, false);
        saveNote.setPadding(0, 0, 0, dp(6));
        root.addView(saveNote);

        LinearLayout saveButtons = new LinearLayout(this);
        saveButtons.setOrientation(LinearLayout.HORIZONTAL);
        Button saveFolder = new Button(this);
        saveFolder.setText("Save folder");
        saveFolder.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                showSaveFolder();
            }
        });
        Button importButton = new Button(this);
        importButton.setText("Import saves");
        importButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                importSaves();
            }
        });
        Button exportSaves = new Button(this);
        exportSaves.setText("Export saves");
        exportSaves.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                exportSaves();
            }
        });
        LinearLayout.LayoutParams saveButtonParams = new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        saveButtonParams.setMargins(0, 0, dp(6), 0);
        saveButtons.addView(saveFolder, saveButtonParams);
        saveButtons.addView(importButton, saveButtonParams);
        saveButtons.addView(exportSaves, new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        root.addView(saveButtons, matchWrap());

        // music: the PC's User Track Player reads <game folder>/user/User Tracks, so this only drops
        // the player's own files there; the game rescans the folder on every start
        addSection(root, "MUSIC (USER TRACKS)");
        TextView musicNote = text(
                "Add MP3, OGG or WAV files here and choose User Track Player on the radio. "
                        + "The game rescans this folder each time it starts, so new songs appear "
                        + "without a restart. Files are copied to <game folder>/user/User Tracks.",
                12, 0xFF7D878D, false);
        musicNote.setPadding(0, 0, 0, dp(6));
        root.addView(musicNote);

        LinearLayout musicButtons = new LinearLayout(this);
        musicButtons.setOrientation(LinearLayout.HORIZONTAL);
        Button addMusic = new Button(this);
        addMusic.setText("Add music");
        addMusic.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                addMusic();
            }
        });
        Button musicFolder = new Button(this);
        musicFolder.setText("Music folder");
        musicFolder.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                showMusicFolder();
            }
        });
        LinearLayout.LayoutParams musicButtonParams = new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        musicButtonParams.setMargins(0, 0, dp(8), 0);
        musicButtons.addView(addMusic, musicButtonParams);
        musicButtons.addView(musicFolder, new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        root.addView(musicButtons, matchWrap());

        // display
        addSection(root, "DISPLAY");
        buildResolutions();
        resolutionSpinner = new Spinner(this);
        ArrayAdapter<String> resolutionAdapter = new ArrayAdapter<String>(this,
                android.R.layout.simple_spinner_item, resolutionLabels);
        resolutionAdapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        resolutionSpinner.setAdapter(resolutionAdapter);
        resolutionSpinner.setSelection(savedResolutionIndex());
        addRow(root, "Resolution", resolutionSpinner, true);

        fullscreenSwitch = new Switch(this);
        fullscreenSwitch.setChecked(prefs.getBoolean(LauncherSettings.KEY_FULLSCREEN, true));
        addRow(root, "Fullscreen", fullscreenSwitch, false);

        fpsSwitch = new Switch(this);
        fpsSwitch.setChecked(prefs.getBoolean(LauncherSettings.KEY_FPS, true));
        addRow(root, "FPS counter", fpsSwitch, false);

        // graphics
        addSection(root, "GRAPHICS");
        rendererSpinner = new Spinner(this);
        ArrayAdapter<String> rendererAdapter = new ArrayAdapter<String>(this,
                android.R.layout.simple_spinner_item,
                new String[]{"OpenGL ES 2 (system driver)"});
        rendererAdapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        rendererSpinner.setAdapter(rendererAdapter);
        addRow(root, "Driver", rendererSpinner, true);
        TextView rendererNote = text(
                "This build carries the GL ES 2 renderer. Vulkan is not compiled in.",
                12, 0xFF7D878D, false);
        rendererNote.setPadding(0, dp(2), 0, dp(4));
        root.addView(rendererNote);

        // the game has no shadow option of its own: this is the only place it is set
        shadowsSpinner = new Spinner(this);
        ArrayAdapter<String> shadowsAdapter = new ArrayAdapter<String>(this,
                android.R.layout.simple_spinner_item,
                new String[]{"Low (default)", "Off", "High"});
        shadowsAdapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        shadowsSpinner.setAdapter(shadowsAdapter);
        shadowsSpinner.setSelection(shadowsIndex(prefs.getString(LauncherSettings.KEY_SHADOWS,
                LauncherSettings.DEFAULT_SHADOWS)));
        addRow(root, "Shadows", shadowsSpinner, true);
        TextView shadowsNote = text(
                "Low draws the object, tree and light shadows but skips the map's baked ones, keeps 8 real-time "
                        + "casters instead of 16 and updates them every other frame. Off removes ground shadows "
                        + "entirely for the most frames; High is the PC path.",
                12, 0xFF7D878D, false);
        shadowsNote.setPadding(0, dp(2), 0, dp(4));
        root.addView(shadowsNote);

        // audio: a switch for a device whose OpenSL output misbehaves
        addSection(root, "AUDIO");
        soundSwitch = new Switch(this);
        soundSwitch.setChecked(prefs.getBoolean(LauncherSettings.KEY_AUDIO, true));
        addRow(root, "Sound", soundSwitch, false);
        TextView audioNote = text(
                "Turn Sound off if the game freezes while a cutscene or the radio loads: "
                        + "the audio engine then runs silently instead of waiting on the output.",
                12, 0xFF7D878D, false);
        audioNote.setPadding(0, dp(2), 0, dp(4));
        root.addView(audioNote);

        // touch controls
        addSection(root, "TOUCH CONTROLS");
        controlsSwitch = new Switch(this);
        controlsSwitch.setChecked(prefs.getBoolean(LauncherSettings.KEY_CONTROLS, true));
        addRow(root, "On-screen controls", controlsSwitch, false);

        lookRow = addSlider(root, "Screen touch sensitivity", 30, 250,
                prefs.getInt(LauncherSettings.KEY_LOOK_SENSITIVITY, 100));

        invertXSwitch = new Switch(this);
        invertXSwitch.setChecked(prefs.getBoolean(LauncherSettings.KEY_LOOK_INVERT_X, false));
        addRow(root, "Invert camera left/right", invertXSwitch, false);

        invertYSwitch = new Switch(this);
        invertYSwitch.setChecked(prefs.getBoolean(LauncherSettings.KEY_LOOK_INVERT_Y, false));
        addRow(root, "Invert camera up/down", invertYSwitch, false);

        Button editLayout = new Button(this);
        editLayout.setText("Edit Layout");
        editLayout.setTextSize(15);
        editLayout.setTypeface(editLayout.getTypeface(), android.graphics.Typeface.BOLD);
        editLayout.setAllCaps(false);
        editLayout.setTextColor(0xFFF0C15A);
        GradientDrawable editBackground = new GradientDrawable();
        editBackground.setColor(0xFF171D1E);
        editBackground.setCornerRadius(dp(6));
        editBackground.setStroke(dp(1), 0x66F0C15A);
        editLayout.setBackground(editBackground);
        editLayout.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                showLayoutEditor();
            }
        });
        LinearLayout.LayoutParams editParams = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(48));
        editParams.topMargin = dp(8);
        root.addView(editLayout, editParams);

        TextView layoutNote = text(
                "Open the layout editor to drag, resize, fade or hide each control, "
                        + "and to add the optional D-pad. The saved layout is used by the game "
                        + "the next time it starts.",
                12, 0xFF7D878D, false);
        layoutNote.setPadding(0, dp(4), 0, dp(4));
        root.addView(layoutNote);

        // community
        addSection(root, "COMMUNITY");
        Button discord = new Button(this);
        discord.setText("Join the official Discord");
        discord.setTextSize(16);
        discord.setTypeface(discord.getTypeface(), android.graphics.Typeface.BOLD);
        discord.setLetterSpacing(0.03f);
        discord.setTextColor(0xFFFFFFFF);
        GradientDrawable discordBackground = new GradientDrawable();
        discordBackground.setColor(0xFF5865F2);
        discordBackground.setCornerRadius(dp(6));
        discordBackground.setStroke(dp(1), 0x66FFFFFF);
        discord.setBackground(discordBackground);
        LinearLayout.LayoutParams discordParams = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(54));
        discordParams.topMargin = dp(6);
        discord.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                openDiscord();
            }
        });
        root.addView(discord, discordParams);

        TextView discordNote = text(
                "Updates, new builds and support: discord.gg/q7F2nTwqey",
                12, 0xFF8B969B, false);
        discordNote.setPadding(0, dp(6), 0, dp(4));
        discordNote.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                openDiscord();
            }
        });
        root.addView(discordNote);

        // play
        Button play = new Button(this);
        play.setText("JOIN SERVER");
        play.setTextSize(20);
        play.setTypeface(play.getTypeface(), android.graphics.Typeface.BOLD);
        play.setLetterSpacing(0.18f);
        play.setTextColor(0xFF0B0D0E);
        GradientDrawable playBackground = new GradientDrawable(
                GradientDrawable.Orientation.LEFT_RIGHT,
                new int[]{0xFFF7D887, 0xFFE0A93C});
        playBackground.setCornerRadius(dp(6));
        playBackground.setStroke(dp(1), 0x66FFFFFF);
        play.setBackground(playBackground);
        LinearLayout.LayoutParams playParams = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(64));
        playParams.topMargin = dp(24);
        play.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                startGame();
            }
        });
        root.addView(play, playParams);

        TextView footer = text(
                "CONTROLS\n"
                        + "Touch the joystick's half of the screen to move. Drag on the other half to turn the camera. "
                        + "Cross fires or accelerates, Square sprints or brakes, Triangle jumps or "
                        + "pulls the handbrake, Circle enters or exits. L1/L2 and R1/R2 are the "
                        + "shoulders, Start pauses, Select changes the camera. The joystick also "
                        + "navigates menus and answers conversations (right = yes, left = no). "
                        + "Move buttons with Edit Layout; the optional D-pad can be added there. "
                        + "A paired controller works too.",
                12, 0xFF7F8A8F, false);
        footer.setPadding(0, dp(14), 0, 0);
        root.addView(footer);

        return scroll;
    }

    private void buildResolutions() {
        Display display = getWindowManager().getDefaultDisplay();
        DisplayMetrics metrics = new DisplayMetrics();
        display.getRealMetrics(metrics);
        nativeWidth = Math.max(metrics.widthPixels, metrics.heightPixels);
        nativeHeight = Math.min(metrics.widthPixels, metrics.heightPixels);

        Set<String> seen = new HashSet<String>();
        addResolution(nativeWidth, nativeHeight, "Native", seen);

        List<int[]> extra = new ArrayList<int[]>();
        if (Build.VERSION.SDK_INT >= 23) {
            try {
                for (Display.Mode mode : display.getSupportedModes()) {
                    int w = Math.max(mode.getPhysicalWidth(), mode.getPhysicalHeight());
                    int h = Math.min(mode.getPhysicalWidth(), mode.getPhysicalHeight());
                    extra.add(new int[]{w, h});
                }
            } catch (Exception ignored) {
                // some drivers report none
            }
        }
        int[][] common = {
                {1920, 1080}, {1600, 900}, {1366, 768}, {1280, 720}, {1280, 800},
                {1024, 768}, {960, 540}, {800, 600},
        };
        for (int[] size : common)
            extra.add(size);

        Collections.sort(extra, new Comparator<int[]>() {
            @Override
            public int compare(int[] a, int[] b) {
                if (a[0] != b[0])
                    return b[0] - a[0];
                return b[1] - a[1];
            }
        });
        for (int[] size : extra)
            addResolution(size[0], size[1], null, seen);

        // a screen smaller than the game's smallest mode still gets an entry; the
        // port then takes the display's largest mode by itself
        if (resolutions.isEmpty()) {
            resolutions.add(new int[]{nativeWidth, nativeHeight});
            resolutionLabels.add("Native (" + nativeWidth + " x " + nativeHeight + ")");
        }
    }

    private void addResolution(int w, int h, String prefix, Set<String> seen) {
        if (w < 640 || h < 480 || w > nativeWidth || h > nativeHeight)
            return;
        String value = w + "x" + h;
        if (!seen.add(value))
            return;
        resolutions.add(new int[]{w, h});
        resolutionLabels.add(prefix == null ? w + " x " + h : prefix + " (" + w + " x " + h + ")");
    }

    private int savedResolutionIndex() {
        String saved = prefs.getString(LauncherSettings.KEY_RESOLUTION, "");
        for (int i = 0; i < resolutions.size(); i++) {
            int[] size = resolutions.get(i);
            if (saved.equals(size[0] + "x" + size[1]))
                return i;
        }
        return 0;
    }

    private void addSection(LinearLayout root, String title) {
        TextView section = text(title, 12, 0xFFF0C15A, true);
        section.setLetterSpacing(0.22f);
        section.setPadding(0, dp(24), 0, dp(7));
        root.addView(section);
    }

    private GradientDrawable card() {
        GradientDrawable background = new GradientDrawable();
        background.setColor(0xFF141A1B);
        background.setCornerRadius(dp(7));
        background.setStroke(dp(1), 0x1FFFFFFF);
        return background;
    }

    private void addRow(LinearLayout root, String label, View control, boolean wide) {
        LinearLayout row = new LinearLayout(this);
        row.setOrientation(LinearLayout.HORIZONTAL);
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setPadding(dp(12), dp(8), dp(12), dp(8));
        row.setBackground(card());
        TextView name = text(label, 15, 0xFFE8ECEE, false);
        row.addView(name, new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        if (wide) {
            row.addView(control, new LinearLayout.LayoutParams(0,
                    ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        } else {
            row.addView(control, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        }
        LinearLayout.LayoutParams params = matchWrap();
        params.bottomMargin = dp(4);
        root.addView(row, params);
    }

    private SliderRow addSlider(LinearLayout root, String label, final int min, final int max, int initial) {
        final SliderRow row = new SliderRow();
        row.min = min;
        row.max = max;

        LinearLayout header = new LinearLayout(this);
        header.setOrientation(LinearLayout.HORIZONTAL);
        header.setGravity(Gravity.CENTER_VERTICAL);
        header.setPadding(dp(12), dp(8), dp(12), dp(2));
        TextView name = text(label, 15, 0xFFE8ECEE, false);
        row.value = text("", 15, 0xFFF0C15A, true);
        row.value.setGravity(Gravity.RIGHT);
        header.addView(name, new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        header.addView(row.value);
        root.addView(header, matchWrap());

        row.bar = new SeekBar(this);
        row.bar.setMax(max - min);
        row.bar.setProgress(Math.max(0, Math.min(max - min, initial - min)));
        row.bar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override
            public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                row.value.setText(row.get() + "%");
            }

            @Override
            public void onStartTrackingTouch(SeekBar seekBar) {
            }

            @Override
            public void onStopTrackingTouch(SeekBar seekBar) {
            }
        });
        row.value.setText(row.get() + "%");
        root.addView(row.bar, matchWrap());
        return row;
    }

    private LinearLayout.LayoutParams matchWrap() {
        return new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
    }

    private TextView text(String value, float size, int color, boolean bold) {
        TextView view = new TextView(this);
        view.setText(value);
        view.setTextSize(size);
        view.setTextColor(color);
        if (bold)
            view.setTypeface(view.getTypeface(), android.graphics.Typeface.BOLD);
        return view;
    }

    private int dp(float value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }

    // ---- touch layout editor ---------------------------------------------

    private void showLayoutEditor() {
        if (layoutEditor != null)
            return;
        saveSettings();
        final TouchLayoutEditorView editor =
                new TouchLayoutEditorView(this, TouchLayout.load(prefs));
        layoutEditor = editor;
        editor.setListener(new TouchLayoutEditorView.Listener() {
            @Override
            public void onEditorChanged() {
                updateEditorButtons();
            }
        });
        rootFrame.addView(editor, new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

        editorToolbar = new LinearLayout(this);
        editorToolbar.setOrientation(LinearLayout.HORIZONTAL);
        editorToolbar.setGravity(Gravity.CENTER_VERTICAL);
        editorToolbar.setPadding(dp(4), dp(4), dp(4), dp(4));
        GradientDrawable toolbarBackground = new GradientDrawable();
        toolbarBackground.setColor(0xF20D0F10);
        toolbarBackground.setStroke(dp(1), 0x24FFFFFF);
        editorToolbar.setBackground(toolbarBackground);

        undoButton = editorButton("Undo", new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                editor.undo();
            }
        });
        redoButton = editorButton("Redo", new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                editor.redo();
            }
        });
        final Button gridButton = editorButton("Grid on", null);
        gridButton.setOnClickListener(new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                boolean enabled = !editor.isSnapEnabled();
                editor.setSnap(enabled);
                gridButton.setText(enabled ? "Grid on" : "Grid off");
            }
        });
        propsButton = editorButton("Props", new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                showPropsDialog();
            }
        });
        Button addButton = editorButton("+ Add", new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                showAddDialog();
            }
        });
        Button saveButton = editorButton("Save", new View.OnClickListener() {
            @Override
            public void onClick(View v) {
                saveLayoutAndClose();
            }
        });
        saveButton.setTextColor(0xFFF0C15A);

        addToolbarButton(editorToolbar, undoButton);
        addToolbarButton(editorToolbar, redoButton);
        addToolbarButton(editorToolbar, gridButton);
        addToolbarButton(editorToolbar, propsButton);
        addToolbarButton(editorToolbar, addButton);
        addToolbarButton(editorToolbar, saveButton);

        FrameLayout.LayoutParams toolbarParams = new FrameLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, dp(44));
        toolbarParams.gravity = Gravity.TOP;
        rootFrame.addView(editorToolbar, toolbarParams);
        updateEditorButtons();
        editor.requestFocus();
    }

    private Button editorButton(String label, View.OnClickListener listener) {
        Button button = new Button(this);
        button.setText(label);
        button.setTextSize(11);
        button.setAllCaps(false);
        button.setTextColor(0xFFE8ECEE);
        button.setMinWidth(0);
        button.setMinimumWidth(0);
        button.setMinHeight(0);
        button.setMinimumHeight(0);
        button.setPadding(dp(2), 0, dp(2), 0);
        StateListDrawable background = new StateListDrawable();
        background.addState(new int[]{-android.R.attr.state_enabled},
                flatButton(0xFF141719, 0x1AFFFFFF));
        background.addState(new int[]{android.R.attr.state_pressed},
                flatButton(0xFF2A3033, 0x66FFFFFF));
        background.addState(new int[]{}, flatButton(0x1FFFFFFF, 0x33FFFFFF));
        button.setBackground(background);
        button.setOnClickListener(listener);
        return button;
    }

    private GradientDrawable flatButton(int fill, int stroke) {
        GradientDrawable background = new GradientDrawable();
        background.setColor(fill);
        background.setCornerRadius(dp(3));
        background.setStroke(dp(1), stroke);
        return background;
    }

    private void addToolbarButton(LinearLayout bar, Button button) {
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.MATCH_PARENT, 1f);
        params.setMargins(dp(2), 0, dp(2), 0);
        bar.addView(button, params);
    }

    private void updateEditorButtons() {
        if (layoutEditor == null)
            return;
        if (undoButton != null)
            undoButton.setEnabled(layoutEditor.canUndo());
        if (redoButton != null)
            redoButton.setEnabled(layoutEditor.canRedo());
        if (propsButton != null)
            propsButton.setEnabled(layoutEditor.hasSelection());
    }

    private void saveLayoutAndClose() {
        if (layoutEditor == null)
            return;
        layoutEditor.layout().save(prefs);
        closeLayoutEditor();
        Toast.makeText(this, "Touch layout saved", Toast.LENGTH_SHORT).show();
    }

    private void closeLayoutEditor() {
        if (layoutEditor == null)
            return;
        if (editorToolbar != null)
            rootFrame.removeView(editorToolbar);
        rootFrame.removeView(layoutEditor);
        layoutEditor = null;
        editorToolbar = null;
        undoButton = null;
        redoButton = null;
        propsButton = null;
    }

    private void showAddDialog() {
        if (layoutEditor == null)
            return;
        final List<String> ids = new ArrayList<String>();
        final List<String> labels = new ArrayList<String>();
        for (String id : TouchLayoutEditorView.ALL_IDS) {
            if (layoutEditor.layout().find(id) != null)
                continue;
            TouchLayout.Item item = TouchLayout.defaultItem(id);
            if (item == null)
                continue;
            ids.add(id);
            labels.add(item.isStick() ? "Joystick" : item.label);
        }
        if (ids.isEmpty()) {
            Toast.makeText(this, "Every control is already on the layout", Toast.LENGTH_SHORT).show();
            return;
        }
        new AlertDialog.Builder(this)
                .setTitle("Add control")
                .setItems(labels.toArray(new String[0]), new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface dialog, int which) {
                        if (layoutEditor != null && layoutEditor.addItem(ids.get(which)))
                            updateEditorButtons();
                    }
                })
                .setNegativeButton("Cancel", null)
                .show();
    }

    private void showPropsDialog() {
        if (layoutEditor == null)
            return;
        final TouchLayout.Item item = layoutEditor.selectedItem();
        if (item == null) {
            Toast.makeText(this, "Select a control first", Toast.LENGTH_SHORT).show();
            return;
        }

        LinearLayout content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setPadding(dp(20), dp(8), dp(20), dp(4));

        final TextView opacityLabel = text("Opacity  " + Math.round(item.opacity * 100f) + "%",
                13, 0xFFE8ECEE, false);
        content.addView(opacityLabel);
        SeekBar opacityBar = new SeekBar(this);
        opacityBar.setMax(90);
        opacityBar.setProgress(Math.max(0, Math.round(item.opacity * 100f) - 10));
        opacityBar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override
            public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                opacityLabel.setText("Opacity  " + (progress + 10) + "%");
            }

            @Override
            public void onStartTrackingTouch(SeekBar seekBar) {
            }

            @Override
            public void onStopTrackingTouch(SeekBar seekBar) {
            }
        });
        content.addView(opacityBar);

        final boolean stick = item.isStick();
        final TextView widthLabel = text(stick
                        ? "Size  " + Math.round(item.w * 100f) + "%"
                        : "Width  " + Math.round(item.w * 100f) + "%",
                13, 0xFFE8ECEE, false);
        content.addView(widthLabel);
        SeekBar widthBar = new SeekBar(this);
        widthBar.setMax(56);
        widthBar.setProgress(Math.max(0, Math.round(item.w * 100f) - 4));
        final SeekBar heightBar = new SeekBar(this);
        heightBar.setMax(56);
        heightBar.setProgress(Math.max(0, Math.round(item.h * 100f) - 4));
        widthBar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override
            public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                if (stick)
                    widthLabel.setText("Size  " + (progress + 4) + "%");
                else
                    widthLabel.setText("Width  " + (progress + 4) + "%");
            }

            @Override
            public void onStartTrackingTouch(SeekBar seekBar) {
            }

            @Override
            public void onStopTrackingTouch(SeekBar seekBar) {
            }
        });
        content.addView(widthBar);

        final TextView heightLabel = text("Height  " + Math.round(item.h * 100f) + "%",
                13, 0xFFE8ECEE, false);
        if (!stick) {
            content.addView(heightLabel);
            heightBar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
                @Override
                public void onProgressChanged(SeekBar seekBar, int progress, boolean fromUser) {
                    heightLabel.setText("Height  " + (progress + 4) + "%");
                }

                @Override
                public void onStartTrackingTouch(SeekBar seekBar) {
                }

                @Override
                public void onStopTrackingTouch(SeekBar seekBar) {
                }
            });
            content.addView(heightBar);
        }

        LinearLayout visibleRow = new LinearLayout(this);
        visibleRow.setOrientation(LinearLayout.HORIZONTAL);
        visibleRow.setGravity(Gravity.CENTER_VERTICAL);
        TextView visibleLabel = text("Visible", 13, 0xFFE8ECEE, false);
        final Switch visibleSwitch = new Switch(this);
        visibleSwitch.setChecked(item.visible);
        visibleRow.addView(visibleLabel, new LinearLayout.LayoutParams(0,
                ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        visibleRow.addView(visibleSwitch);
        content.addView(visibleRow);

        new AlertDialog.Builder(this)
                .setTitle(item.label)
                .setView(content)
                .setPositiveButton("Apply", new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface dialog, int which) {
                        int width = widthBar.getProgress() + 4;
                        int height = stick ? width : heightBar.getProgress() + 4;
                        layoutEditor.updateSelected(opacityBar.getProgress() + 10,
                                width, height, visibleSwitch.isChecked());
                        updateEditorButtons();
                    }
                })
                .setNeutralButton("Remove", new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface dialog, int which) {
                        layoutEditor.removeSelected();
                        updateEditorButtons();
                    }
                })
                .setNegativeButton("Cancel", null)
                .show();
    }

    // ---- game files and access -------------------------------------------

    private File currentDir() {
        String path = dirField != null ? dirField.getText().toString().trim() : "";
        if (path.isEmpty())
            path = LauncherSettings.DEFAULT_DIR;
        return new File(path);
    }

    private boolean gameFilesPresent(File dir) {
        return new File(dir, "models/gta3.img").isFile()
                && new File(dir, "data/gta.dat").isFile();
    }

    private boolean hasStorageAccess() {
        if (Build.VERSION.SDK_INT >= 30)
            return Environment.isExternalStorageManager();
        return checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE)
                == PackageManager.PERMISSION_GRANTED;
    }

    private void updateStatus() {
        if (status == null)
            return;
        File dir = currentDir();
        boolean files = gameFilesPresent(dir);
        boolean access = hasStorageAccess();
        StringBuilder out = new StringBuilder();
        out.append(files ? "Game files found \u2713" : "Game files not found");
        out.append('\n').append(dir.getAbsolutePath());
        out.append('\n').append(access ? "Storage access: granted" : "Storage access: needed");
        out.append('\n').append("Unmodded build \u00b7 modloader removed");
        status.setText(out.toString());
        status.setTextColor(files && access ? 0xFF9BE59B : 0xFFFFC777);
    }

    private void startGame() {
        String host = serverHostField.getText().toString().trim();
        int port = parseServerPort();
        String name = playerNameField.getText().toString().trim();
        if (host.isEmpty()) {
            showServerStatus("Enter a server address or IP.", 0xFFFF9B9B);
            serverHostField.requestFocus();
            return;
        }
        if (port < 0) {
            showServerStatus("Enter a port from 1 to 65535.", 0xFFFF9B9B);
            serverPortField.requestFocus();
            return;
        }
        if (name.isEmpty()) {
            showServerStatus("Enter a player name.", 0xFFFF9B9B);
            playerNameField.requestFocus();
            return;
        }

        saveSettings();
        File dir = currentDir();
        log("startGame host=" + host + " port=" + port + " name=" + name
                + " dir=" + dir.getAbsolutePath());
        if (!hasStorageAccess()) {
            log("startGame blocked: no storage access");
            showStorageDialog();
            return;
        }
        if (!gameFilesPresent(dir)) {
            log("startGame blocked: game files missing in " + dir.getAbsolutePath());
            showFilesDialog(dir);
            return;
        }
        if (!writeLauncherConf(dir))
            return;
        showServerStatus("Joining " + host + ":" + port + " as " + name + "...", 0xFFA7B0B4);
        log("startGame launching GameActivity");
        startActivity(new Intent(this, GameActivity.class));
    }

    private void saveSettings() {
        if (prefs == null || dirField == null)
            return;
        int[] size = selectedResolution();
        int port = parseServerPort();
        if (port < 0)
            port = LauncherSettings.DEFAULT_SERVER_PORT;
        prefs.edit()
                .putString(LauncherSettings.KEY_DIR, dirField.getText().toString().trim())
                .putString(LauncherSettings.KEY_RESOLUTION, size[0] + "x" + size[1])
                .putBoolean(LauncherSettings.KEY_FULLSCREEN, fullscreenSwitch.isChecked())
                .putString(LauncherSettings.KEY_RENDERER, LauncherSettings.RENDERER)
                .putBoolean(LauncherSettings.KEY_FPS, fpsSwitch.isChecked())
                .putBoolean(LauncherSettings.KEY_CONTROLS, controlsSwitch.isChecked())
                .putBoolean(LauncherSettings.KEY_AUDIO, soundSwitch.isChecked())
                .putInt(LauncherSettings.KEY_LOOK_SENSITIVITY, lookRow.get())
                .putBoolean(LauncherSettings.KEY_LOOK_INVERT_X, invertXSwitch.isChecked())
                .putBoolean(LauncherSettings.KEY_LOOK_INVERT_Y, invertYSwitch.isChecked())
                .putString(LauncherSettings.KEY_SHADOWS, selectedShadows())
                .putString(LauncherSettings.KEY_SERVER_HOST,
                        serverHostField.getText().toString().trim())
                .putInt(LauncherSettings.KEY_SERVER_PORT, port)
                .putString(LauncherSettings.KEY_PLAYER_NAME,
                        playerNameField.getText().toString().trim())
                .putBoolean(LauncherSettings.KEY_MULTIPLAYER, true)
                .apply();
    }

    private int parseServerPort() {
        try {
            int port = Integer.parseInt(serverPortField.getText().toString().trim());
            return port >= 1 && port <= 65535 ? port : -1;
        } catch (NumberFormatException ignored) {
            return -1;
        }
    }

    private void testServer() {
        if (serverTestRunning)
            return;
        final String host = serverHostField.getText().toString().trim();
        final int port = parseServerPort();
        final String name = playerNameField.getText().toString().trim();
        if (host.isEmpty()) {
            showServerStatus("Enter a server address or IP.", 0xFFFF9B9B);
            return;
        }
        if (port < 0) {
            showServerStatus("Enter a port from 1 to 65535.", 0xFFFF9B9B);
            return;
        }
        if (name.isEmpty()) {
            showServerStatus("Enter a player name.", 0xFFFF9B9B);
            return;
        }

        saveSettings();
        serverTestRunning = true;
        testServerButton.setEnabled(false);
        log("testServer host=" + host + " port=" + port + " name=" + name);
        showServerStatus("Contacting " + host + ":" + port + "...", 0xFFA7B0B4);
        serverExecutor.execute(new Runnable() {
            @Override
            public void run() {
                final String result = nativeTestServer(host, port, name);
                log("testServer result=" + result);
                runOnUiThread(new Runnable() {
                    @Override
                    public void run() {
                        serverTestRunning = false;
                        if (isFinishing())
                            return;
                        testServerButton.setEnabled(true);
                        if (result != null && result.startsWith("JOIN_OK ")) {
                            String payload = result.substring(8);
                            int space = payload.indexOf(' ');
                            String player = space >= 0 ? payload.substring(0, space) : payload;
                            showServerStatus("Join accepted as player " + player + ".",
                                    0xFF9BE59B);
                        } else {
                            String reason = result != null && result.startsWith("JOIN_FAILED ")
                                    ? result.substring(12)
                                    : (result == null ? "No response." : result);
                            showServerStatus("Could not join. " + reason, 0xFFFF9B9B);
                        }
                    }
                });
            }
        });
    }

    private void showServerStatus(String message, int color) {
        if (serverStatus == null)
            return;
        log("server status: " + message);
        serverStatus.setText(message);
        serverStatus.setTextColor(color);
    }

    private int[] selectedResolution() {
        int index = resolutionSpinner.getSelectedItemPosition();
        if (resolutions.isEmpty() || index < 0)
            return new int[]{nativeWidth, nativeHeight};
        return resolutions.get(Math.min(resolutions.size() - 1, index));
    }

    /** The Shadows spinner's rows: Low (the default), Off, High. */
    private static int shadowsIndex(String value) {
        if ("off".equals(value))
            return 1;
        if ("high".equals(value))
            return 2;
        return 0;
    }

    private String selectedShadows() {
        int index = shadowsSpinner.getSelectedItemPosition();
        if (index == 1)
            return "off";
        if (index == 2)
            return "high";
        return "low";
    }

    /** The native entry point (main.c) reads these before starting the game. */
    private boolean writeLauncherConf(File dir) {
        int[] size = selectedResolution();
        StringBuilder out = new StringBuilder();
        out.append("datadir=").append(dir.getAbsolutePath()).append('\n');
        out.append("resolution=").append(size[0]).append('x').append(size[1]).append('\n');
        out.append("fullscreen=").append(fullscreenSwitch.isChecked() ? 1 : 0).append('\n');
        out.append("renderer=").append(LauncherSettings.RENDERER).append('\n');
        out.append("audio=").append(soundSwitch.isChecked() ? "on" : "off").append('\n');
        out.append("shadows=").append(selectedShadows()).append('\n');
        out.append("mode=multiplayer\n");
        try {
            FileWriter writer = new FileWriter(new File(getFilesDir(), "launcher.conf"));
            writer.write(out.toString());
            writer.close();
            log("launcher.conf written:\n" + out);
            return true;
        } catch (IOException e) {
            log("launcher.conf write failed: " + e);
            Toast.makeText(this, "Could not write the launcher settings: " + e.getMessage(),
                    Toast.LENGTH_LONG).show();
            return false;
        }
    }

    // ---- the community server ---------------------------------------------

    private void openDiscord() {
        try {
            startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(DISCORD_URL)));
        } catch (ActivityNotFoundException e) {
            Toast.makeText(this,
                    "No browser or Discord app found. The invite is discord.gg/q7F2nTwqey",
                    Toast.LENGTH_LONG).show();
        }
    }

    // ---- save files ---------------------------------------------------------

    /** The game's save folder: <game folder>/user (main.c creates and uses the same one). */
    private File saveFolder() {
        return new File(currentDir(), "user");
    }

    private void showSaveFolder() {
        final String path = saveFolder().getAbsolutePath();
        new AlertDialog.Builder(this)
                .setTitle("Save files")
                .setMessage(path + "\n\n"
                        + "The game reads GTASAsf1.b \u2026 GTASAsf8.b from this folder when LOAD GAME "
                        + "opens, and writes your saves here. Copy a PC save into it with any file "
                        + "manager, or tap Import saves.")
                .setPositiveButton("Copy path", new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface dialog, int which) {
                        ClipboardManager clipboard =
                                (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
                        clipboard.setPrimaryClip(ClipData.newPlainText("GTA SA Port saves", path));
                        Toast.makeText(GateActivity.this, "Save folder path copied",
                                Toast.LENGTH_SHORT).show();
                    }
                })
                .setNeutralButton("Import", new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface dialog, int which) {
                        importSaves();
                    }
                })
                .setNegativeButton("Close", null)
                .show();
    }

    private void importSaves() {
        if (!hasStorageAccess()) {
            showStorageDialog();
            return;
        }
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        try {
            startActivityForResult(intent, REQUEST_IMPORT_SAVES);
        } catch (ActivityNotFoundException e) {
            Toast.makeText(this, "No file picker found on this device", Toast.LENGTH_LONG).show();
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if ((requestCode != REQUEST_IMPORT_SAVES && requestCode != REQUEST_ADD_MUSIC)
                || resultCode != RESULT_OK || data == null)
            return;
        List<Uri> uris = new ArrayList<Uri>();
        ClipData clip = data.getClipData();
        if (clip != null) {
            for (int i = 0; i < clip.getItemCount(); i++)
                uris.add(clip.getItemAt(i).getUri());
        } else if (data.getData() != null) {
            uris.add(data.getData());
        }
        if (requestCode == REQUEST_IMPORT_SAVES) {
            int copied = copySaves(uris);
            if (copied > 0)
                Toast.makeText(this, "Imported " + copied + " save" + (copied == 1 ? "" : "s")
                        + " into " + saveFolder().getAbsolutePath(), Toast.LENGTH_LONG).show();
        } else {
            int[] copied = copyMusic(uris);
            String text = copied[0] == 0 ? "No music added"
                    : "Added " + copied[0] + " track" + (copied[0] == 1 ? "" : "s");
            if (copied[1] > 0)
                text += " \u00b7 skipped " + copied[1] + " file"
                        + (copied[1] == 1 ? "" : "s") + " (only MP3, OGG and WAV play)";
            Toast.makeText(this, text, Toast.LENGTH_LONG).show();
        }
    }

    /** Copies picked files into the save folder as GTASAsf1.b … GTASAsf8.b. Returns how many were copied. */
    private int copySaves(List<Uri> uris) {
        File folder = saveFolder();
        if (!folder.isDirectory() && !folder.mkdirs()) {
            Toast.makeText(this, "Could not create " + folder.getAbsolutePath()
                    + ". Grant storage access.", Toast.LENGTH_LONG).show();
            return 0;
        }
        int copied = 0;
        for (Uri uri : uris) {
            String name = displayName(uri);
            int slot = saveSlot(name);
            if (slot < 0)
                slot = firstFreeSlot(folder);
            if (slot < 0) {
                Toast.makeText(this, "All eight save slots are full. Delete one first.",
                        Toast.LENGTH_LONG).show();
                break;
            }
            File target = new File(folder, "GTASAsf" + slot + ".b");
            InputStream in = null;
            OutputStream out = null;
            try {
                in = getContentResolver().openInputStream(uri);
                if (in == null)
                    throw new IOException("no stream");
                out = new FileOutputStream(target);
                byte[] buffer = new byte[16384];
                int count;
                while ((count = in.read(buffer)) > 0)
                    out.write(buffer, 0, count);
                copied++;
            } catch (IOException e) {
                Toast.makeText(this, "Could not read " + name + ": " + e.getMessage(),
                        Toast.LENGTH_LONG).show();
            } finally {
                closeQuietly(in);
                closeQuietly(out);
            }
        }
        return copied;
    }

    private void exportSaves() {
        File folder = saveFolder();
        File outDir = new File(Environment.getExternalStoragePublicDirectory(
                Environment.DIRECTORY_DOWNLOADS), "GTA-SA-Port/saves");
        if (!outDir.isDirectory() && !outDir.mkdirs()) {
            Toast.makeText(this, "Could not create " + outDir.getAbsolutePath(),
                    Toast.LENGTH_LONG).show();
            return;
        }
        File[] files = folder.listFiles();
        int copied = 0;
        if (files != null) {
            for (File file : files) {
                if (!file.isFile() || saveSlot(file.getName()) < 0)
                    continue;
                InputStream in = null;
                OutputStream out = null;
                try {
                    in = new FileInputStream(file);
                    out = new FileOutputStream(new File(outDir, file.getName()));
                    byte[] buffer = new byte[16384];
                    int count;
                    while ((count = in.read(buffer)) > 0)
                        out.write(buffer, 0, count);
                    copied++;
                } catch (IOException e) {
                    // one unreadable save must not stop the rest
                } finally {
                    closeQuietly(in);
                    closeQuietly(out);
                }
            }
        }
        Toast.makeText(this, copied == 0 ? "No saves to export yet"
                : "Exported " + copied + " save" + (copied == 1 ? "" : "s") + " to "
                        + outDir.getAbsolutePath(), Toast.LENGTH_LONG).show();
    }

    // ---- music (the PC's User Track Player) ---------------------------------

    /** The player's music folder: <game folder>/user/User Tracks (InitUserDirectories makes it too). */
    private File musicFolder() {
        return new File(saveFolder(), "User Tracks");
    }

    private void addMusic() {
        if (!hasStorageAccess()) {
            showStorageDialog();
            return;
        }
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("audio/*");
        intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        intent.putExtra(Intent.EXTRA_MIME_TYPES, new String[]{
                "audio/mpeg", "audio/mp3", "audio/ogg", "application/ogg",
                "audio/wav", "audio/wave", "audio/x-wav"});
        try {
            startActivityForResult(intent, REQUEST_ADD_MUSIC);
        } catch (ActivityNotFoundException e) {
            Toast.makeText(this, "No file picker found on this device", Toast.LENGTH_LONG).show();
        }
    }

    private void showMusicFolder() {
        final String path = musicFolder().getAbsolutePath();
        new AlertDialog.Builder(this)
                .setTitle("User tracks")
                .setMessage(path + "\n\n"
                        + "Put MP3, OGG or WAV files here (or tap Add music). In the game, choose "
                        + "the User Track Player radio station. The list is rebuilt every time the "
                        + "game starts.")
                .setPositiveButton("Copy path", new DialogInterface.OnClickListener() {
                    @Override
                    public void onClick(DialogInterface dialog, int which) {
                        ClipboardManager clipboard =
                                (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
                        clipboard.setPrimaryClip(ClipData.newPlainText("GTA SA Port user tracks", path));
                        Toast.makeText(GateActivity.this, "Music folder path copied",
                                Toast.LENGTH_SHORT).show();
                    }
                })
                .setNegativeButton("Close", null)
                .show();
    }

    /** Copies picked audio files into User Tracks: {added, skipped}. */
    private int[] copyMusic(List<Uri> uris) {
        File folder = musicFolder();
        if (!folder.isDirectory() && !folder.mkdirs()) {
            Toast.makeText(this, "Could not create " + folder.getAbsolutePath()
                    + ". Grant storage access.", Toast.LENGTH_LONG).show();
            return new int[]{0, uris.size()};
        }
        int copied = 0;
        int skipped = 0;
        for (Uri uri : uris) {
            String name = displayName(uri);
            if (!isMusicFile(name)) {
                skipped++;
                continue;
            }
            // the scan writes backslash-separated paths, so a backslash in the name would break it
            String clean = new File(name).getName().replace('\\', '_');
            if (clean.isEmpty() || clean.equals(".") || clean.equals(".."))
                clean = "track" + (copied + 1) + ".mp3";
            File target = uniqueMusicFile(folder, clean);
            InputStream in = null;
            OutputStream out = null;
            try {
                in = getContentResolver().openInputStream(uri);
                if (in == null)
                    throw new IOException("no stream");
                out = new FileOutputStream(target);
                byte[] buffer = new byte[16384];
                int count;
                while ((count = in.read(buffer)) > 0)
                    out.write(buffer, 0, count);
                copied++;
            } catch (IOException e) {
                skipped++;
                if (target.isFile())
                    target.delete();
                Toast.makeText(this, "Could not read " + name + ": " + e.getMessage(),
                        Toast.LENGTH_LONG).show();
            } finally {
                closeQuietly(in);
                closeQuietly(out);
            }
        }
        return new int[]{copied, skipped};
    }

    private static boolean isMusicFile(String name) {
        if (name == null)
            return false;
        String lower = name.toLowerCase(java.util.Locale.US);
        return lower.endsWith(".mp3") || lower.endsWith(".ogg") || lower.endsWith(".wav");
    }

    /** "song.mp3", then "song (2).mp3" if it is already there. */
    private static File uniqueMusicFile(File folder, String name) {
        File target = new File(folder, name);
        if (!target.exists())
            return target;
        int dot = name.lastIndexOf('.');
        String base = dot > 0 ? name.substring(0, dot) : name;
        String extension = dot > 0 ? name.substring(dot) : "";
        for (int i = 2; i < 1000; i++) {
            target = new File(folder, base + " (" + i + ")" + extension);
            if (!target.exists())
                return target;
        }
        return new File(folder, base + " (new)" + extension);
    }

    /** GTASAsfN.b (any case) -> N, though GTASA's own are 1…8; -1 for anything else. */
    private static int saveSlot(String name) {
        if (name == null)
            return -1;
        String lower = name.toLowerCase(java.util.Locale.US);
        if (!lower.startsWith("gtasasf") || !lower.endsWith(".b"))
            return -1;
        String digits = lower.substring(7, lower.length() - 2);
        if (digits.length() != 1)
            return -1;
        char digit = digits.charAt(0);
        if (digit < '1' || digit > '8')
            return -1;
        return digit - '0';
    }

    private static int firstFreeSlot(File folder) {
        for (int slot = 1; slot <= 8; slot++) {
            if (!new File(folder, "GTASAsf" + slot + ".b").exists())
                return slot;
        }
        return -1;
    }

    private String displayName(Uri uri) {
        String name = null;
        android.database.Cursor cursor = null;
        try {
            cursor = getContentResolver().query(uri, null, null, null, null);
            if (cursor != null && cursor.moveToFirst()) {
                int column = cursor.getColumnIndex(android.provider.OpenableColumns.DISPLAY_NAME);
                if (column >= 0)
                    name = cursor.getString(column);
            }
        } catch (Exception e) {
            // fall through to the URI's own name
        } finally {
            if (cursor != null)
                cursor.close();
        }
        return name != null ? name : uri.getLastPathSegment();
    }

    private static void closeQuietly(java.io.Closeable stream) {
        if (stream != null) {
            try {
                stream.close();
            } catch (IOException e) {
                // nothing to do
            }
        }
    }

    // ---- the installed build and the log ----------------------------------

    private String installedVersion() {
        try {
            PackageInfo info = getPackageManager().getPackageInfo(getPackageName(), 0);
            return info.versionName + " (" + info.versionCode + ")";
        } catch (Exception e) {
            return "unknown";
        }
    }

    /** The log the native entry point writes: in the game folder, or the default one. */
    private File logFile() {
        File inGame = new File(currentDir(), "port.log");
        File fallback = new File(LauncherSettings.DEFAULT_DIR, "port.log");
        if (inGame.isFile() && (!fallback.isFile() || inGame.length() >= fallback.length()))
            return inGame;
        return fallback.isFile() ? fallback : inGame;
    }

    private void copyLog() {
        File file = logFile();
        if (!file.isFile() || file.length() == 0) {
            Toast.makeText(this, "No log yet. Start the game once, then copy it.", Toast.LENGTH_LONG).show();
            return;
        }
        StringBuilder out = new StringBuilder();
        try (BufferedReader reader = new BufferedReader(new FileReader(file))) {
            char[] buffer = new char[8192];
            int n;
            while ((n = reader.read(buffer)) > 0)
                out.append(buffer, 0, n);
        } catch (IOException e) {
            Toast.makeText(this, "Could not read " + file + ": " + e.getMessage(), Toast.LENGTH_LONG).show();
            return;
        }
        // the end is what matters, and the clipboard has a size limit
        if (out.length() > 200000)
            out.delete(0, out.length() - 200000);
        ClipboardManager clipboard = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);
        clipboard.setPrimaryClip(ClipData.newPlainText("GTA SA Port log", out.toString()));
        Toast.makeText(this, "Log copied (" + out.length() + " chars) from " + file.getAbsolutePath(),
                Toast.LENGTH_LONG).show();
    }

    // ---- storage access --------------------------------------------------

    private void requestStorageAccess() {
        if (Build.VERSION.SDK_INT >= 30) {
            Intent intent = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION);
            intent.setData(Uri.parse("package:" + getPackageName()));
            try {
                startActivity(intent);
            } catch (Exception e) {
                startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            }
        } else {
            requestPermissions(new String[]{Manifest.permission.READ_EXTERNAL_STORAGE}, REQUEST_STORAGE);
        }
    }

    private void showStorageDialog() {
        dismissDialog();
        dialog = new AlertDialog.Builder(this)
                .setTitle("Storage access")
                .setMessage("GTA SA Port reads your own game files from:\n\n" + currentDir().getAbsolutePath()
                        + "\n\nAndroid needs \"All files access\" for that folder.")
                .setPositiveButton("Grant", (d, w) -> {
                    dialog = null;
                    requestStorageAccess();
                })
                .setNegativeButton("Not now", (d, w) -> dialog = null)
                .setCancelable(true)
                .show();
    }

    private void showFilesDialog(File dir) {
        dismissDialog();
        dialog = new AlertDialog.Builder(this)
                .setTitle("Game files needed")
                .setMessage("GTA SA Port does not include the game.\n\n"
                        + "Copy your own GTA San Andreas PC v1.0 files into any folder you like, "
                        + "then point the port at it. The default is:\n\n"
                        + dir.getAbsolutePath()
                        + "\n\nThe folder must contain models/, data/, audio/, anim/, text/ and movies/ "
                        + "(at least models/gta3.img and data/gta.dat).\n\n"
                        + "Use a USB cable from a PC or a file manager to copy them, then tap Recheck. "
                        + "If you already put them somewhere else, tap Choose folder.")
                .setPositiveButton("Recheck", (d, w) -> {
                    dialog = null;
                    updateStatus();
                })
                .setNeutralButton("Choose folder", (d, w) -> {
                    dialog = null;
                    showFolderPicker();
                })
                .setNegativeButton("Close", (d, w) -> dialog = null)
                .setCancelable(true)
                .show();
    }

    private void dismissDialog() {
        if (dialog != null) {
            dialog.dismiss();
            dialog = null;
        }
    }

    // ---- choosing the game folder ----------------------------------------

    /** Where the picker opens: the current folder, its nearest existing parent, or storage. */
    private File pickerStart() {
        File dir = currentDir();
        while (dir != null && !dir.isDirectory())
            dir = dir.getParentFile();
        if (dir == null)
            dir = Environment.getExternalStorageDirectory();
        return dir;
    }

    private void showFolderPicker() {
        dismissDialog();
        new FolderPicker().show(pickerStart());
    }

    /**
     * The game folder if it is already somewhere obvious, so a player who
     * extracted the files into Download or made "GTA San Andreas" does not have
     * to type the path. Looks at the usual names first, then one level deep.
     */
    private File findGameFolder() {
        File ext = Environment.getExternalStorageDirectory();
        String[] names = {"GTA-SA", "GTA SA", "GTA San Andreas", "GTASA", "gta-sa",
                "gta sa", "GTA_SA", "San Andreas", "GTA", "gtasa"};
        List<File> candidates = new ArrayList<File>();
        candidates.add(ext);
        for (String name : names)
            candidates.add(new File(ext, name));
        for (String parent : new String[]{"Download", "Documents", "Games", "GTA"}) {
            File dir = new File(ext, parent);
            candidates.add(dir);
            for (String name : names)
                candidates.add(new File(dir, name));
        }
        for (File dir : candidates) {
            if (dir.isDirectory() && gameFilesPresent(dir))
                return dir;
        }
        int[] budget = {300};
        for (String parent : new String[]{"", "Download", "Documents"}) {
            File found = scanForGameFolder(parent.isEmpty() ? ext : new File(ext, parent), 1, budget);
            if (found != null)
                return found;
        }
        return null;
    }

    private static boolean skipWhenScanning(String name) {
        return name.startsWith(".") || name.equals("Android") || name.equals("DCIM")
                || name.equals("Music") || name.equals("Movies") || name.equals("Pictures")
                || name.equals("Podcasts") || name.equals("Ringtones") || name.equals("Alarms")
                || name.equals("Notifications") || name.equals("Recordings");
    }

    private File scanForGameFolder(File dir, int depth, int[] budget) {
        File[] entries = dir.listFiles();
        if (entries == null)
            return null;
        for (File entry : entries) {
            if (budget[0]-- <= 0)
                return null;
            String name = entry.getName();
            if (!entry.isDirectory() || skipWhenScanning(name))
                continue;
            if (gameFilesPresent(entry))
                return entry;
            if (depth > 0) {
                File found = scanForGameFolder(entry, depth - 1, budget);
                if (found != null)
                    return found;
            }
        }
        return null;
    }

    /** Prefills the field when the saved folder is wrong but the files are somewhere obvious. */
    private boolean autoDetectGameFolder() {
        if (dirField == null)
            return false;
        if (gameFilesPresent(currentDir()))
            return true;
        File found = findGameFolder();
        if (found == null)
            return false;
        dirField.setText(found.getAbsolutePath());
        Toast.makeText(this, "Found the game files in " + found.getAbsolutePath(),
                Toast.LENGTH_LONG).show();
        return true;
    }

    /** A simple in-app folder browser, so nobody has to type a path by hand. */
    private final class FolderPicker {
        private final File[] dir = new File[1];
        private final List<File> children = new ArrayList<File>();
        private TextView pathView;
        private TextView stateView;
        private ArrayAdapter<String> adapter;

        void show(File start) {
            dir[0] = start;

            LinearLayout layout = new LinearLayout(GateActivity.this);
            layout.setOrientation(LinearLayout.VERTICAL);
            layout.setPadding(dp(20), dp(10), dp(20), dp(0));

            pathView = text("", 14, 0xFFE8ECEE, true);
            stateView = text("", 12, 0xFF9AA4AA, false);
            stateView.setPadding(0, dp(2), 0, dp(8));

            LinearLayout nav = new LinearLayout(GateActivity.this);
            nav.setOrientation(LinearLayout.HORIZONTAL);
            Button up = new Button(GateActivity.this);
            up.setText("Up");
            up.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    File parent = dir[0].getParentFile();
                    if (parent != null) {
                        dir[0] = parent;
                        refresh();
                    }
                }
            });
            Button newFolder = new Button(GateActivity.this);
            newFolder.setText("New folder");
            newFolder.setOnClickListener(new View.OnClickListener() {
                @Override
                public void onClick(View v) {
                    newFolderDialog();
                }
            });
            LinearLayout.LayoutParams half = new LinearLayout.LayoutParams(0,
                    ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
            half.setMargins(0, 0, dp(8), 0);
            nav.addView(up, half);
            nav.addView(newFolder, new LinearLayout.LayoutParams(0,
                    ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

            adapter = new ArrayAdapter<String>(GateActivity.this,
                    android.R.layout.simple_list_item_1);
            ListView list = new ListView(GateActivity.this);
            list.setAdapter(adapter);
            list.setOnItemClickListener((parent, view, position, id) -> {
                if (position >= 0 && position < children.size()) {
                    dir[0] = children.get(position);
                    refresh();
                }
            });

            layout.addView(pathView, matchWrap());
            layout.addView(stateView, matchWrap());
            layout.addView(nav, matchWrap());
            layout.addView(list, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, dp(250)));

            dialog = new AlertDialog.Builder(GateActivity.this)
                    .setTitle("Choose the game folder")
                    .setView(layout)
                    .setPositiveButton("Use this folder", (d, w) -> {
                        dialog = null;
                        dirField.setText(dir[0].getAbsolutePath());
                        updateStatus();
                    })
                    .setNegativeButton("Cancel", (d, w) -> dialog = null)
                    .setCancelable(true)
                    .create();
            dialog.show();
            refresh();
        }

        void refresh() {
            pathView.setText(dir[0].getAbsolutePath());
            boolean valid = gameFilesPresent(dir[0]);
            stateView.setText(valid
                    ? "Game files found here \u2713"
                    : "No models/gta3.img and data/gta.dat here yet");
            stateView.setTextColor(valid ? 0xFF9BE59B : 0xFF9AA4AA);

            children.clear();
            adapter.clear();
            File[] entries = dir[0].listFiles();
            if (entries == null) {
                adapter.add("Cannot read this folder \u2014 grant storage access first");
                adapter.notifyDataSetChanged();
                return;
            }
            List<File> dirs = new ArrayList<File>();
            for (File entry : entries) {
                if (entry.isDirectory() && !entry.getName().startsWith("."))
                    dirs.add(entry);
            }
            Collections.sort(dirs, new Comparator<File>() {
                @Override
                public int compare(File a, File b) {
                    return a.getName().compareToIgnoreCase(b.getName());
                }
            });
            if (dirs.size() > 300)
                dirs = dirs.subList(0, 300);
            children.addAll(dirs);
            for (File d : children) {
                adapter.add(d.getName()
                        + (gameFilesPresent(d) ? "    \u2713 game files" : ""));
            }
            adapter.notifyDataSetChanged();
        }

        void newFolderDialog() {
            final EditText input = new EditText(GateActivity.this);
            input.setSingleLine(true);
            input.setHint("Folder name, e.g. GTA-SA");
            new AlertDialog.Builder(GateActivity.this)
                    .setTitle("New folder in " + dir[0].getName())
                    .setView(input)
                    .setPositiveButton("Create", (d, w) -> {
                        String name = input.getText().toString().trim();
                        if (name.isEmpty())
                            return;
                        File created = new File(dir[0], name);
                        if (created.isDirectory() || created.mkdir()) {
                            dir[0] = created;
                            refresh();
                        } else {
                            Toast.makeText(GateActivity.this,
                                    "Could not create the folder here. Grant storage access "
                                            + "or pick another place.",
                                    Toast.LENGTH_LONG).show();
                        }
                    })
                    .setNegativeButton("Cancel", null)
                    .show();
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] results) {
        super.onRequestPermissionsResult(requestCode, permissions, results);
        if (requestCode == REQUEST_STORAGE)
            updateStatus();
    }
}
