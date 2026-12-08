package mu.alma.gtasa.port;

import android.content.SharedPreferences;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.app.AlertDialog;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.ViewGroup;
import android.view.WindowManager;
import android.widget.RelativeLayout;
import android.widget.TextView;

import org.libsdl.app.SDLActivity;

/**
 * SDL's activity with the on-screen gamepad on top. The launcher (GateActivity)
 * writes the player's settings to SharedPreferences and to launcher.conf, which
 * the native entry point reads before starting the game.
 */
public class GameActivity extends SDLActivity {

    private TouchControlsView controls;
    private TextView fpsView;
    private AlertDialog missionDialog;
    private boolean missionDialogAnswered;

    private final Handler fpsHandler = new Handler(Looper.getMainLooper());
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

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);

        SharedPreferences prefs = getSharedPreferences(LauncherSettings.PREFS, MODE_PRIVATE);
        if (mLayout != null && prefs.getBoolean(LauncherSettings.KEY_CONTROLS, true)) {
            controls = new TouchControlsView(this,
                    prefs.getInt(LauncherSettings.KEY_CONTROL_SCALE, 100) / 100f,
                    prefs.getInt(LauncherSettings.KEY_CONTROL_OPACITY, 55) / 100f,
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
    }

    @Override
    protected void onPause() {
        if (controls != null)
            controls.releaseAll();
        // Before Android destroys the window's surface: the render thread lets go of
        // the GL context here, and takes the new surface back in onResume. A context
        // still bound to the destroyed surface is what made the game come back black.
        nativeSetPaused(true);
        fpsHandler.removeCallbacks(fpsTick);
        super.onPause();
    }

    @Override
    protected void onResume() {
        super.onResume();
        nativeSetPaused(false);
        if (fpsView != null) {
            fpsHandler.removeCallbacks(fpsTick);
            fpsHandler.postDelayed(fpsTick, 1000);
        }
    }

    @Override
    protected void onDestroy() {
        fpsHandler.removeCallbacks(fpsTick);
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

    private static native void nativeSetPaused(boolean paused);

    private static native int nativeFrameRate();

    private static native void nativeMissionRetry();

    private static native void nativeMissionSkip();

    private static native void nativeMissionDismiss();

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
        SDLActivity.onNativeKeyDown(KeyEvent.KEYCODE_ESCAPE);
        SDLActivity.onNativeKeyUp(KeyEvent.KEYCODE_ESCAPE);
    }
}
