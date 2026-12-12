package mu.alma.gtasa.port;

import android.content.SharedPreferences;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.app.AlertDialog;
import android.text.InputType;
import android.text.TextUtils;
import android.util.Log;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.RelativeLayout;
import android.widget.TextView;

import org.libsdl.app.SDLActivity;

/**
 * SDL's activity with the on-screen gamepad on top. The launcher (GateActivity)
 * writes the player's settings to SharedPreferences and to launcher.conf, which
 * the native entry point reads before starting the game.
 */
public class GameActivity extends SDLActivity {

    private static final String TAG = "GTASAPort";

    private TouchControlsView controls;
    private TextView fpsView;
    private AlertDialog missionDialog;
    private boolean missionDialogAnswered;

    private TextView mpStatusView;
    private SampChatView mpChatView;
    private TextView mpChatButton;
    private EditText mpChatInput;
    private SampDialogView dialogView;
    private long lastDialogGeneration = -1;
    private boolean multiplayerConfigured;
    private String lastMultiplayerStatus = "";

    private final Handler fpsHandler = new Handler(Looper.getMainLooper());
    private final Handler mpHandler = new Handler(Looper.getMainLooper());
    private final Runnable fpsTick = new Runnable() {
        @Override
        public void run() {
            if (fpsView != null) {
                int fps = nativeFrameRate();
                if (fps > 0) {
                    String text = fps + " FPS";
                    if (!text.contentEquals(fpsView.getText()))
                        fpsView.setText(text);
                }
            }
            fpsHandler.postDelayed(this, 1000);
        }
    };

    private final Runnable mpTick = new Runnable() {
        @Override
        public void run() {
            if (mpStatusView != null) {
                String status = nativeMultiplayerStatus();
                if (!status.equals(lastMultiplayerStatus)) {
                    lastMultiplayerStatus = status;
                    mpStatusView.setText(describeMultiplayerStatus(status));
                    log("multiplayer status: " + status);
                }
            }
            String events = nativeMultiplayerPoll();
            if (!events.isEmpty()) {
                for (String event : events.split("\n"))
                    handleMultiplayerEvent(event);
            }
            pollMultiplayerDialog();
            mpHandler.postDelayed(this, 500);
        }
    };

    private void log(String message) {
        Log.i(TAG, message);
        try {
            nativeLog("game: " + message);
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
        log("GameActivity.onCreate");
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);

        SharedPreferences prefs = getSharedPreferences(LauncherSettings.PREFS, MODE_PRIVATE);
        if (mLayout != null && prefs.getBoolean(LauncherSettings.KEY_CONTROLS, true)) {
            controls = new TouchControlsView(this, TouchLayout.load(prefs),
                    prefs.getInt(LauncherSettings.KEY_LOOK_SENSITIVITY, 100) / 100f,
                    prefs.getBoolean(LauncherSettings.KEY_LOOK_INVERT_X, false),
                    prefs.getBoolean(LauncherSettings.KEY_LOOK_INVERT_Y, false));
            mLayout.addView(controls,
                    new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT,
                            ViewGroup.LayoutParams.MATCH_PARENT));
        }

        // the frame rate, in the corner the game keeps free (the money is top right,
        // the radar bottom left)
        if (mLayout != null && prefs.getBoolean(LauncherSettings.KEY_FPS, true)) {
            float density = getResources().getDisplayMetrics().density;
            fpsView = new TextView(this);
            fpsView.setText("-- FPS");
            fpsView.setTextColor(0xFFF3D27A);
            fpsView.setTextSize(12);
            fpsView.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
            fpsView.setShadowLayer(2f, 0f, 0f, Color.BLACK);
            fpsView.setPadding((int) (7 * density), (int) (2 * density),
                    (int) (7 * density), (int) (2 * density));
            GradientDrawable fpsBackground = new GradientDrawable();
            fpsBackground.setColor(0x99101418);
            fpsBackground.setCornerRadius(5 * density);
            fpsBackground.setStroke((int) Math.max(1, density), 0x66F3D27A);
            fpsView.setBackground(fpsBackground);
            RelativeLayout.LayoutParams params = new RelativeLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            params.addRule(RelativeLayout.ALIGN_PARENT_TOP);
            params.addRule(RelativeLayout.ALIGN_PARENT_LEFT);
            params.leftMargin = (int) (8 * density);
            params.topMargin = (int) (6 * density);
            fpsView.setGravity(Gravity.START);
            mLayout.addView(fpsView, params);
        }

        setupMultiplayer(prefs);
    }

    private void setupMultiplayer(SharedPreferences prefs) {
        if (mLayout == null)
            return;

        String host = prefs.getString(LauncherSettings.KEY_SERVER_HOST,
                LauncherSettings.DEFAULT_SERVER_HOST).trim();
        if (host.isEmpty())
            return;

        int port = prefs.getInt(LauncherSettings.KEY_SERVER_PORT,
                LauncherSettings.DEFAULT_SERVER_PORT);
        String name = prefs.getString(LauncherSettings.KEY_PLAYER_NAME,
                LauncherSettings.DEFAULT_PLAYER_NAME).trim();
        if (name.isEmpty())
            name = LauncherSettings.DEFAULT_PLAYER_NAME;

        multiplayerConfigured = true;
        log("multiplayer config host=" + host + " port=" + port + " name=" + name);
        float density = getResources().getDisplayMetrics().density;

        mpStatusView = new TextView(this);
        mpStatusView.setText("MP: CONNECTING");
        mpStatusView.setTextColor(0xFFF3D27A);
        mpStatusView.setTextSize(12);
        mpStatusView.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
        mpStatusView.setShadowLayer(2f, 0f, 0f, Color.BLACK);
        mpStatusView.setSingleLine(true);
        mpStatusView.setEllipsize(TextUtils.TruncateAt.END);
        mpStatusView.setMaxWidth((int) (190 * density));
        mpStatusView.setPadding((int) (7 * density), (int) (2 * density),
                (int) (7 * density), (int) (2 * density));
        GradientDrawable statusBackground = new GradientDrawable();
        statusBackground.setColor(0x99101418);
        statusBackground.setCornerRadius(5 * density);
        statusBackground.setStroke((int) Math.max(1, density), 0x66F3D27A);
        mpStatusView.setBackground(statusBackground);
        mpStatusView.setId(View.generateViewId());

        int statusTop = (int) ((fpsView != null ? 34 : 6) * density);
        RelativeLayout.LayoutParams statusParams = new RelativeLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        statusParams.addRule(RelativeLayout.ALIGN_PARENT_TOP);
        statusParams.addRule(RelativeLayout.ALIGN_PARENT_LEFT);
        statusParams.leftMargin = (int) (8 * density);
        statusParams.topMargin = statusTop;
        mLayout.addView(mpStatusView, statusParams);

        mpChatButton = new TextView(this);
        mpChatButton.setText("CHAT");
        mpChatButton.setTextColor(0xFFF3D27A);
        mpChatButton.setTextSize(12);
        mpChatButton.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
        mpChatButton.setGravity(Gravity.CENTER);
        mpChatButton.setMinHeight((int) (44 * density));
        mpChatButton.setPadding((int) (10 * density), 0, (int) (10 * density), 0);
        mpChatButton.setContentDescription("Open multiplayer chat");
        GradientDrawable chatButtonBackground = new GradientDrawable();
        chatButtonBackground.setColor(0x99101418);
        chatButtonBackground.setCornerRadius(5 * density);
        chatButtonBackground.setStroke((int) Math.max(1, density), 0x99F3D27A);
        mpChatButton.setBackground(chatButtonBackground);
        mpChatButton.setOnClickListener(view -> toggleChatInput());
        RelativeLayout.LayoutParams buttonParams = new RelativeLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, (int) (44 * density));
        buttonParams.addRule(RelativeLayout.ALIGN_PARENT_TOP);
        buttonParams.addRule(RelativeLayout.RIGHT_OF, mpStatusView.getId());
        buttonParams.leftMargin = (int) (6 * density);
        buttonParams.topMargin = statusTop;
        mLayout.addView(mpChatButton, buttonParams);

        mpChatView = new SampChatView(this);
        mpChatView.setPadding((int) (6 * density), 0, (int) (6 * density), 0);
        RelativeLayout.LayoutParams chatParams = new RelativeLayout.LayoutParams(
                (int) (getResources().getDisplayMetrics().widthPixels * 0.72f),
                ViewGroup.LayoutParams.WRAP_CONTENT);
        chatParams.addRule(RelativeLayout.ALIGN_PARENT_BOTTOM);
        chatParams.addRule(RelativeLayout.ALIGN_PARENT_LEFT);
        chatParams.leftMargin = (int) (8 * density);
        chatParams.bottomMargin = (int) (126 * density);
        mLayout.addView(mpChatView, chatParams);

        mpChatInput = new EditText(this);
        mpChatInput.setSingleLine(true);
        mpChatInput.setHint("Say something...");
        mpChatInput.setHintTextColor(0x99F3D27A);
        mpChatInput.setTextColor(0xFFE8ECEE);
        mpChatInput.setTextSize(14);
        mpChatInput.setBackgroundColor(0xCC101418);
        mpChatInput.setInputType(InputType.TYPE_CLASS_TEXT);
        mpChatInput.setImeOptions(EditorInfo.IME_ACTION_SEND);
        mpChatInput.setVisibility(View.GONE);
        mpChatInput.setOnEditorActionListener((view, actionId, event) -> {
            if (actionId == EditorInfo.IME_ACTION_SEND ||
                    (event != null && event.getKeyCode() == KeyEvent.KEYCODE_ENTER)) {
                sendChatInput();
                return true;
            }
            return false;
        });
        RelativeLayout.LayoutParams inputParams = new RelativeLayout.LayoutParams(
                (int) (getResources().getDisplayMetrics().widthPixels * 0.72f),
                (int) (44 * density));
        inputParams.addRule(RelativeLayout.ALIGN_PARENT_BOTTOM);
        inputParams.addRule(RelativeLayout.ALIGN_PARENT_LEFT);
        inputParams.leftMargin = (int) (8 * density);
        inputParams.bottomMargin = (int) (70 * density);
        mLayout.addView(mpChatInput, inputParams);

        nativeStartMultiplayer(host, port, name);
        log("nativeStartMultiplayer called");
    }

    private String describeMultiplayerStatus(String status) {
        if (status.equals("connecting"))
            return "MP: CONNECTING";
        if (status.startsWith("joined:"))
            return "MP: PLAYER " + status.substring(7);
        if (status.startsWith("spawned:"))
            return "MP: PLAYER " + status.substring(8);
        if (status.startsWith("error:"))
            return "MP: " + status.substring(6);
        if (status.equals("offline"))
            return "MP: OFFLINE";
        return "MP: " + status;
    }

    private void handleMultiplayerEvent(String event) {
        log("event: " + event);
        if (event.startsWith("chat:")) {
            int tab = event.indexOf('\t');
            if (tab >= 0)
                appendMultiplayerChat("[" + event.substring(5, tab) + "] " +
                        event.substring(tab + 1));
        } else if (event.startsWith("system:")) {
            appendMultiplayerChat(event.substring(7));
        }
    }

    private void appendMultiplayerChat(String line) {
        if (mpChatView == null || line.isEmpty())
            return;
        mpChatView.addLine(line);
    }

    private void toggleChatInput() {
        if (!multiplayerConfigured || mpChatInput == null)
            return;
        if (mpChatInput.getVisibility() == View.VISIBLE) {
            closeChatInput();
            return;
        }
        mpChatInput.setText("");
        mpChatInput.setVisibility(View.VISIBLE);
        mpChatInput.bringToFront();
        mpChatInput.requestFocus();
        InputMethodManager imm = (InputMethodManager) getSystemService(INPUT_METHOD_SERVICE);
        if (imm != null)
            imm.showSoftInput(mpChatInput, InputMethodManager.SHOW_IMPLICIT);
    }

    private void sendChatInput() {
        if (mpChatInput == null)
            return;
        String message = mpChatInput.getText().toString().trim();
        if (!message.isEmpty()) {
            log("chat send: " + message);
            nativeSendChat(message);
        }
        closeChatInput();
    }

    private void closeChatInput() {
        if (mpChatInput == null)
            return;
        mpChatInput.setText("");
        mpChatInput.clearFocus();
        mpChatInput.setVisibility(View.GONE);
        InputMethodManager imm = (InputMethodManager) getSystemService(INPUT_METHOD_SERVICE);
        if (imm != null)
            imm.hideSoftInputFromWindow(mpChatInput.getWindowToken(), 0);
    }

    private void pollMultiplayerDialog() {
        String[] dialog = nativeMultiplayerDialog();
        if (dialog == null || dialog.length < 7 || mLayout == null)
            return;
        long generation;
        try {
            generation = Long.parseLong(dialog[0]);
        } catch (NumberFormatException ignored) {
            return;
        }
        if (generation == lastDialogGeneration)
            return;
        lastDialogGeneration = generation;
        if (dialogView != null) {
            SampDialogView old = dialogView;
            dialogView = null;
            old.dismiss();
        }
        final int id;
        final int style;
        try {
            id = Integer.parseInt(dialog[1]);
            style = Integer.parseInt(dialog[2]);
        } catch (NumberFormatException ignored) {
            return;
        }
        closeChatInput();
        dialogView = new SampDialogView(this, id, style, dialog[3], dialog[4], dialog[5], dialog[6],
                (response, listItem, text) -> {
                    log("dialog response id=" + id + " response=" + response +
                            " item=" + listItem + " text=" + text.length());
                    nativeSubmitDialog(id, response, listItem, text);
                    if (dialogView != null) {
                        mLayout.removeView(dialogView);
                        dialogView = null;
                    }
                });
        mLayout.addView(dialogView, new RelativeLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
        dialogView.bringToFront();
    }

    @Override
    protected void onPause() {
        log("GameActivity.onPause");
        if (controls != null)
            controls.releaseAll();
        // Before Android destroys the window's surface: the render thread lets go of
        // the GL context here, and takes the new surface back in onResume. A context
        // still bound to the destroyed surface is what made the game come back black.
        nativeSetPaused(true);
        fpsHandler.removeCallbacks(fpsTick);
        mpHandler.removeCallbacks(mpTick);
        super.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        log("GameActivity.onResume");
        nativeSetPaused(false);
        if (fpsView != null) {
            fpsHandler.removeCallbacks(fpsTick);
            fpsHandler.postDelayed(fpsTick, 1000);
        }
        if (multiplayerConfigured) {
            mpHandler.removeCallbacks(mpTick);
            mpHandler.postDelayed(mpTick, 500);
        }
    }

    @Override
    protected void onDestroy() {
        log("GameActivity.onDestroy");
        fpsHandler.removeCallbacks(fpsTick);
        mpHandler.removeCallbacks(mpTick);
        nativeStopMultiplayer();
        super.onDestroy();
    }

    /**
     * The game reports where the player is (on foot, driving, in a menu) through
     * SDL_AndroidSendMessage from the port's frame loop, so the on-screen pad can
     * change with it. The constant is SDLActivity's COMMAND_USER + 1.
     */
    @Override
    protected boolean onUnhandledMessage(int command, Object param) {
        if (command == COMMAND_USER + 1 && param instanceof Integer) {
            int state = (Integer) param;
            if (controls != null)
                controls.setGameState((state & 1) != 0, (state & 2) != 0, (state & 4) != 0,
                        (state & 8) != 0);
            return true;
        }
        // The game reports a failed mission: (failures << 1) | skipAvailable, or
        // 0 when the prompt must go away. See platform/mission_tools.cpp.
        if (command == COMMAND_USER + 2 && param instanceof Integer) {
            int value = (Integer) param;
            if (value == 0)
                dismissMissionDialog();
            else
                showMissionDialog(value >> 1, (value & 1) != 0);
            return true;
        }
        return super.onUnhandledMessage(command, param);
    }

    private void showMissionDialog(int failures, boolean canSkip) {
        dismissMissionDialog();
        if (isFinishing() || isDestroyed())
            return;

        missionDialogAnswered = false;
        String message = failures <= 1
                ? "Retry the mission from its start?"
                : "Failed " + failures + " times. Retry the mission from its start?";

        AlertDialog.Builder builder = new AlertDialog.Builder(this)
                .setTitle("Mission failed")
                .setMessage(message)
                .setCancelable(true)
                .setPositiveButton("Retry", (dialog, which) -> {
                    missionDialogAnswered = true;
                    nativeMissionRetry();
                })
                .setNegativeButton("Not now", (dialog, which) -> {
                    missionDialogAnswered = true;
                    nativeMissionDismiss();
                });
        if (canSkip)
            builder.setNeutralButton("Skip mission", (dialog, which) -> {
                missionDialogAnswered = true;
                nativeMissionSkip();
            });

        missionDialog = builder.create();
        missionDialog.setOnDismissListener(dialog -> {
            if (!missionDialogAnswered)
                nativeMissionDismiss();
            missionDialog = null;
        });
        missionDialog.show();
    }

    private void dismissMissionDialog() {
        if (missionDialog != null) {
            missionDialogAnswered = true;
            missionDialog.dismiss();
            missionDialog = null;
        }
    }

    private static native void nativeLog(String message);

    private static native void nativeSetPaused(boolean paused);

    private static native int nativeFrameRate();

    private static native void nativeMissionRetry();

    private static native void nativeMissionSkip();

    private static native void nativeMissionDismiss();

    private static native void nativeStartMultiplayer(String host, int port, String name);

    private static native void nativeStopMultiplayer();

    private static native String nativeMultiplayerStatus();

    private static native String nativeMultiplayerPoll();

    private static native void nativeSendChat(String message);

    private static native String[] nativeMultiplayerDialog();

    private static native void nativeSubmitDialog(int id, int response, int listItem, String text);

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (!hasFocus && controls != null)
            controls.releaseAll();
    }

    /**
     * Back pauses the game (Escape, as on the PC) instead of killing it on a
     * stray press; the game's own menu quits it.
     */
    @Override
    public void onBackPressed() {
        if (mpChatInput != null && mpChatInput.getVisibility() == View.VISIBLE) {
            closeChatInput();
            return;
        }
        if (dialogView != null) {
            dialogView.dismiss();
            dialogView = null;
            return;
        }
        SDLActivity.onNativeKeyDown(KeyEvent.KEYCODE_ESCAPE);
        SDLActivity.onNativeKeyUp(KeyEvent.KEYCODE_ESCAPE);
    }
}
