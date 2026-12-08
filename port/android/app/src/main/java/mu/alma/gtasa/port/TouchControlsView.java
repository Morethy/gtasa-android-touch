package mu.alma.gtasa.port;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;

import org.libsdl.app.SDLActivity;

import java.util.ArrayList;
import java.util.List;

/**
 * The on-screen PlayStation pad, drawn over SDL's surface.
 *
 * The port attaches a virtual SDL game controller at start ("Phone Controls"), so GTA San
 * Andreas runs in its console (joypad) mode even with no controller in the phone. This view
 * feeds that controller:
 *
 *  - the left stick is the pad's left stick (analog movement; the value is scaled by where
 *    the thumb is, so a small push walks and a full push sprints),
 *  - the right stick is the pad's right stick: the camera turns while it is held off centre,
 *    exactly as on a PlayStation,
 *  - the face buttons are the PlayStation diamond: Triangle (jump / handbrake), Circle
 *    (enter / exit a vehicle), Cross (fire / accelerate) and Square (sprint / brake),
 *  - L1/R1 and L2/R2 sit where a DualShock's shoulders do: L2/R2 cycle weapons on foot and
 *    look left/right in a vehicle, R1 aims or pulls the handbrake, L1 answers the phone or
 *    fires the alternate weapon,
 *  - Start pauses, Select changes the camera, L3 ducks or sounds the horn, R3 looks behind.
 *
 * The game's own Controller Setup menu therefore works, and the pad changes only its labels
 * between foot and vehicle. In a menu the overlay sends the arrow keys and Enter/Escape that
 * the PC front-end already understands, so navigation is the same as before.
 *
 * The pad follows the game: in a vehicle Cross accelerates, Square brakes, Triangle pulls the
 * handbrake, Circle exits and R1 is the handbrake, while L2/R2 look sideways. In a menu the
 * shoulder and stick buttons disappear so a stray tap can't press a game control. A new
 * touch, a lost pointer, the activity pausing, losing focus or being hidden all release every
 * button and centre every stick, so a missed ACTION_UP can't leave CJ walking.
 */
public class TouchControlsView extends View implements Runnable {

    // SDL_GameControllerAxis: the pads a game controller has
    private static final int AXIS_LEFT_X = 0, AXIS_LEFT_Y = 1, AXIS_RIGHT_X = 2, AXIS_RIGHT_Y = 3;
    private static final int AXIS_TRIGGER_LEFT = 4, AXIS_TRIGGER_RIGHT = 5;

    // SDL_GameControllerButton: the buttons a game controller has
    private static final int PAD_A = 0, PAD_B = 1, PAD_X = 2, PAD_Y = 3;
    private static final int PAD_BACK = 4, PAD_START = 6, PAD_LEFT_STICK = 7, PAD_RIGHT_STICK = 8;
    private static final int PAD_LEFT_SHOULDER = 9, PAD_RIGHT_SHOULDER = 10;
    private static final int PAD_DPAD_UP = 11, PAD_DPAD_RIGHT = 12, PAD_DPAD_DOWN = 13, PAD_DPAD_LEFT = 14;

    // SDL's virtual pad keeps a released trigger at the bottom of its travel (-32768); 0 is
    // the middle. The game treats the middle of the travel as a press, and both triggers
    // held at once mean "look behind" in a vehicle, so a release must go all the way down.
    private static final int TRIGGER_RELEASED = -32768;
    private static final int TRIGGER_PRESSED = 32767;

    // the PlayStation symbols drawn inside the face buttons, and the D-pad's arrows
    private static final int SYMBOL_NONE = 0, SYMBOL_TRIANGLE = 1, SYMBOL_CIRCLE = 2,
            SYMBOL_CROSS = 3, SYMBOL_SQUARE = 4, SYMBOL_UP = 5, SYMBOL_RIGHT = 6,
            SYMBOL_DOWN = 7, SYMBOL_LEFT = 8;

    // what the game's default pad configuration makes of each (ControllerConfig.cpp's
    // InitDefaultControlConfigJoyPad): Cross fires, Square sprints/accelerates, Triangle
    // jumps/brakes, Circle enters and exits, R1 aims/handbrakes, L2 and R2 cycle weapons and
    // look left and right, Select changes the camera, Start pauses, L3 ducks/honks and R3
    // looks behind.
    private static final float STICK_DEAD = 0.30f;   // the game's own pad dead zone
    private static final float MENU_ON = 0.34f;
    private static final float MENU_OFF = 0.22f;

    private static final int FORWARD = 0, BACK = 1, LEFT = 2, RIGHT = 3;
    private static final int[][] MENU_KEYS = {
            {KeyEvent.KEYCODE_DPAD_UP},
            {KeyEvent.KEYCODE_DPAD_DOWN},
            {KeyEvent.KEYCODE_DPAD_LEFT},
            {KeyEvent.KEYCODE_DPAD_RIGHT},
    };

    private static final class Control {
        final String label;
        String menuLabel;          // what the front-end calls it, or null for the same label
        final int padButton;       // -1 for a trigger axis
        final int triggerAxis;     // -1 for a button
        final int menuKey;         // 0: not used in the front-end
        final float nx, ny, nr;    // position and radius, as fractions of the screen
        final int symbol;          // a PlayStation face symbol, or SYMBOL_NONE
        final boolean pill;        // shoulders and Start/Select are rounded bars

        boolean showInVehicle = true;
        boolean showOnFoot = true;
        boolean showInMenu = false;
        boolean alwaysKey = false;  // a front-end key in play too (the pause button)

        float x, y, r;
        int pointerId = -1;
        boolean pressed;

        Control(String label, int padButton, int triggerAxis, int menuKey, float nx, float ny, float nr,
                int symbol, boolean pill) {
            this.label = label;
            this.padButton = padButton;
            this.triggerAxis = triggerAxis;
            this.menuKey = menuKey;
            this.nx = nx;
            this.ny = ny;
            this.nr = nr;
            this.symbol = symbol;
            this.pill = pill;
        }

        boolean visible(boolean inVehicle, boolean frontend) {
            return frontend ? showInMenu : (inVehicle ? showInVehicle : showOnFoot);
        }

        String label(boolean frontend) {
            return frontend && menuLabel != null ? menuLabel : label;
        }
    }

    private final float scale;
    private final float opacity;
    private final float lookSensitivity;
    private final boolean invertLookX;
    private final boolean invertLookY;

    private final List<Control> controls = new ArrayList<Control>();
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint border = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint labelPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint symbolPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path symbolPath = new Path();
    private final RectF pillRect = new RectF();

    // the left stick: it appears where the thumb lands, inside the screen
    private float stickX, stickY, stickRadius, knobX, knobY;
    private float stickHomeX, stickHomeY;
    private float stickOriginX, stickOriginY;
    private int stickPointer = -1;
    private int leftAxisX, leftAxisY;
    private final boolean[] directionHeld = new boolean[4];

    // the camera: a drag anywhere in the look half of the screen. The ring appears
    // under the thumb, and the distance dragged each frame becomes right-stick travel.
    private float lookHomeX, lookHomeY, lookRadius, lookKnobX, lookKnobY;
    private float lookBaseX, lookBaseY, lookLastX, lookLastY, lookAccX, lookAccY;
    private int lookPointer = -1;
    private int rightAxisX, rightAxisY;
    private boolean lookTicking;

    private int leftTrigger = TRIGGER_RELEASED, rightTrigger = TRIGGER_RELEASED;

    private boolean inVehicle;
    private boolean frontend;
    private boolean mapScreen;
    // a conversation is waiting for a yes/no answer (the pad's D-pad right/left)
    private boolean conversation;

    // a tap that may be the minimap's waypoint: where it landed and when
    private int tapPointer = -1;
    private float tapDownX, tapDownY;
    private long tapDownTime;

    /** Drawn on the overlay so a screenshot tells this build from an older one. */
    private static final String BUILD_TAG = "PS PAD 1.0.4";

    public TouchControlsView(Context context, float scale, float opacity, float lookSensitivity,
                             boolean invertLookX, boolean invertLookY) {
        super(context);
        this.scale = scale;
        this.opacity = opacity;
        this.lookSensitivity = lookSensitivity;
        this.invertLookX = invertLookX;
        this.invertLookY = invertLookY;

        setClickable(true);
        setFocusable(false);

        // the face buttons, bottom right, in the PlayStation diamond. Their position is set in
        // onSizeChanged so the four stay an even diamond on every screen shape.
        Control cross = add("CROSS", PAD_A, -1, KeyEvent.KEYCODE_ENTER, 0f, 0f, 0.070f,
                SYMBOL_CROSS, false);
        cross.showInMenu = true;
        cross.menuLabel = "OK";
        Control circle = add("CIRCLE", PAD_B, -1, KeyEvent.KEYCODE_ESCAPE, 0f, 0f, 0.060f,
                SYMBOL_CIRCLE, false);
        circle.showInMenu = true;
        circle.menuLabel = "BACK";
        add("SQUARE", PAD_X, -1, 0, 0f, 0f, 0.060f, SYMBOL_SQUARE, false);
        add("TRIANGLE", PAD_Y, -1, 0, 0f, 0f, 0.060f, SYMBOL_TRIANGLE, false);

        // shoulders and triggers, at the top corners where index fingers rest: L1/R1 are
        // the upper bumpers, L2/R2 the triggers below them, as on a DualShock
        add("L1", PAD_LEFT_SHOULDER, -1, 0, 0.075f, 0.105f, 0.040f, SYMBOL_NONE, true);
        add("L2", -1, AXIS_TRIGGER_LEFT, 0, 0.075f, 0.220f, 0.040f, SYMBOL_NONE, true);
        add("R2", -1, AXIS_TRIGGER_RIGHT, 0, 0.925f, 0.220f, 0.040f, SYMBOL_NONE, true);
        add("R1", PAD_RIGHT_SHOULDER, -1, 0, 0.925f, 0.105f, 0.040f, SYMBOL_NONE, true);

        // Select and Start, in the middle, as on the pad
        add("SELECT", PAD_BACK, -1, 0, 0.455f, 0.085f, 0.034f, SYMBOL_NONE, true);
        Control start = add("START", PAD_START, -1, KeyEvent.KEYCODE_ESCAPE, 0.545f, 0.085f,
                0.034f, SYMBOL_NONE, true);
        start.showInMenu = true;
        start.alwaysKey = true;
        start.menuLabel = "PAUSE";

        // The D-pad is what the PC game uses for conversations (right = yes, left = no),
        // group commands, and its front-end. It also gives the menus touch navigation.
        Control dup = add("UP", PAD_DPAD_UP, -1, KeyEvent.KEYCODE_DPAD_UP, 0f, 0f, 0.050f,
                SYMBOL_UP, false);
        Control dright = add("RIGHT", PAD_DPAD_RIGHT, -1, KeyEvent.KEYCODE_DPAD_RIGHT, 0f, 0f, 0.050f,
                SYMBOL_RIGHT, false);
        Control ddown = add("DOWN", PAD_DPAD_DOWN, -1, KeyEvent.KEYCODE_DPAD_DOWN, 0f, 0f, 0.050f,
                SYMBOL_DOWN, false);
        Control dleft = add("LEFT", PAD_DPAD_LEFT, -1, KeyEvent.KEYCODE_DPAD_LEFT, 0f, 0f, 0.050f,
                SYMBOL_LEFT, false);
        dup.showInMenu = dright.showInMenu = ddown.showInMenu = dleft.showInMenu = true;

        // pressing a stick: L3 ducks on foot and sounds the horn in a vehicle, R3 looks behind
        add("L3", PAD_LEFT_STICK, -1, 0, 0.285f, 0.600f, 0.040f, SYMBOL_NONE, false);
        add("R3", PAD_RIGHT_STICK, -1, 0, 0.700f, 0.940f, 0.036f, SYMBOL_NONE, false);

        labelPaint.setTextAlign(Paint.Align.CENTER);
        labelPaint.setTypeface(Typeface.create(Typeface.DEFAULT, Typeface.BOLD));
    }

    private Control add(String label, int padButton, int triggerAxis, int menuKey, float nx, float ny, float nr,
                        int symbol, boolean pill) {
        Control control = new Control(label, padButton, triggerAxis, menuKey, nx, ny, nr, symbol, pill);
        controls.add(control);
        return control;
    }

    private static native void nativePadAxis(int axis, int value);

    private static native void nativePadButton(int button, boolean down);

    /** A tap on the minimap: 0 to 1 across the screen, placed by the game. */
    private static native void nativeRadarTap(float x, float y);

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        float unit = Math.min(w, h);

        stickRadius = unit * 0.140f * scale;
        stickHomeX = w * 0.165f;
        stickHomeY = h * 0.725f;
        if (stickPointer == -1) {
            stickX = stickHomeX;
            stickY = stickHomeY;
            knobX = stickX;
            knobY = stickY;
        }

        lookRadius = unit * 0.115f * scale;
        lookHomeX = w * 0.665f;
        lookHomeY = h * 0.775f;
        if (lookPointer == -1) {
            lookKnobX = lookHomeX;
            lookKnobY = lookHomeY;
        }

        // the D-pad, low and a little right of the movement stick: the radar keeps the
        // bottom-left corner, and it is easy to reach without covering the stick
        float dpadCx = w * 0.360f;
        float dpadCy = h * 0.830f;
        float dpadOffset = unit * 0.075f;
        for (Control c : controls) {
            if (c.padButton >= PAD_DPAD_UP && c.padButton <= PAD_DPAD_LEFT) {
                c.x = dpadCx;
                c.y = dpadCy;
                if (c.padButton == PAD_DPAD_UP)
                    c.y -= dpadOffset;
                else if (c.padButton == PAD_DPAD_RIGHT)
                    c.x += dpadOffset;
                else if (c.padButton == PAD_DPAD_DOWN)
                    c.y += dpadOffset;
                else
                    c.x -= dpadOffset;
                c.r = unit * 0.050f * scale;
            }
        }

        // the PlayStation diamond: Triangle top, Circle right, Cross bottom, Square left
        float faceCx = w * 0.850f;
        float faceCy = h * 0.700f;
        float faceOffset = unit * 0.124f;

        for (Control c : controls) {
            if (c.padButton >= PAD_DPAD_UP && c.padButton <= PAD_DPAD_LEFT)
                continue;
            if (c.symbol != SYMBOL_NONE) {
                c.x = faceCx;
                c.y = faceCy;
                if (c.symbol == SYMBOL_TRIANGLE)
                    c.y -= faceOffset;
                else if (c.symbol == SYMBOL_CIRCLE)
                    c.x += faceOffset;
                else if (c.symbol == SYMBOL_CROSS)
                    c.y += faceOffset;
                else if (c.symbol == SYMBOL_SQUARE)
                    c.x -= faceOffset;
            } else {
                c.x = w * c.nx;
                c.y = h * c.ny;
            }
            c.r = unit * c.nr * scale;
        }
    }

    // A touch can end without an ACTION_UP: the system takes the gesture, the activity goes
    // away, or the window is hidden. Releasing here is the safety net that keeps a held stick
    // or button from moving CJ while nobody is touching.
    @Override
    protected void onDetachedFromWindow() {
        releaseAll();
        super.onDetachedFromWindow();
    }

    @Override
    protected void onWindowVisibilityChanged(int visibility) {
        if (visibility != VISIBLE)
            releaseAll();
        super.onWindowVisibilityChanged(visibility);
    }

    // ---- drawing ---------------------------------------------------------

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        int a = (int) (opacity * 255f);

        // the left stick
        drawStick(canvas, stickX, stickY, stickRadius, knobX, knobY, 0.42f, a);
        // the camera ring appears under the thumb while it is dragging; with no finger
        // there is nothing to cover the view
        if (!frontend && lookPointer != -1)
            drawStick(canvas, lookBaseX, lookBaseY, lookRadius, lookKnobX, lookKnobY, 0.42f, a);

        // the buttons
        for (Control c : controls) {
            if (!c.visible(inVehicle, frontend))
                continue;
            int accent = accentColor(c);
            int ar = Color.red(accent), ag = Color.green(accent), ab = Color.blue(accent);

            // dark buttons with the PlayStation colour on the rim and the symbol, as on the pad
            int fillAlpha = (int) (a * (c.pressed ? 0.62f : 0.38f));
            fill.setStyle(Paint.Style.FILL);
            fill.setColor(Color.argb(fillAlpha, 16, 18, 22));
            drawShape(canvas, c, fill);

            border.setStyle(Paint.Style.STROKE);
            border.setStrokeWidth(Math.max(2f, c.r * 0.075f));
            border.setColor(Color.argb(c.pressed ? a : (int) (a * 0.88f), ar, ag, ab));
            drawShape(canvas, c, border);

            if (c.symbol != SYMBOL_NONE && (!frontend || isDpad(c))) {
                drawSymbol(canvas, c, accent, a);
            } else {
                String label = c.label(frontend);
                if (frontend && mapScreen && c.padButton == PAD_B)
                    label = "MARK";
                drawLabel(canvas, c, label, a);
            }
        }

        // A conversation asks the pad for yes (right) or no (left). Say so on the D-pad,
        // since that is the one moment its arrows are not movement.
        if (conversation && !frontend) {
            drawConversationLabel(canvas, PAD_DPAD_RIGHT, "YES", 0xFF9BE59B, a);
            drawConversationLabel(canvas, PAD_DPAD_LEFT, "NO", 0xFFFF9B9B, a);
        }

        // a small build tag, so a screenshot shows which controls are running
        labelPaint.setTextAlign(Paint.Align.LEFT);
        labelPaint.setTextSize(Math.max(16f, getWidth() * 0.020f));
        labelPaint.setColor(Color.argb((int) (a * 0.62f), 156, 204, 101));
        canvas.drawText(BUILD_TAG, getWidth() * 0.022f, getHeight() * 0.985f, labelPaint);
        labelPaint.setTextAlign(Paint.Align.CENTER);
    }

    private void drawStick(Canvas canvas, float cx, float cy, float radius, float kx, float ky,
                           float knobScale, int a) {
        fill.setStyle(Paint.Style.FILL);
        fill.setColor(Color.argb((int) (a * 0.26f), 10, 12, 14));
        canvas.drawCircle(cx, cy, radius, fill);
        border.setStyle(Paint.Style.STROKE);
        border.setStrokeWidth(Math.max(2f, radius * 0.045f));
        border.setColor(Color.argb((int) (a * 0.52f), 235, 238, 240));
        canvas.drawCircle(cx, cy, radius, border);
        fill.setColor(Color.argb((int) (a * 0.62f), 240, 243, 245));
        canvas.drawCircle(kx, ky, radius * knobScale, fill);
    }

    private void drawShape(Canvas canvas, Control c, Paint paint) {
        if (c.pill) {
            float halfW = c.r * 1.45f;
            pillRect.set(c.x - halfW, c.y - c.r, c.x + halfW, c.y + c.r);
            canvas.drawRoundRect(pillRect, c.r, c.r, paint);
        } else {
            canvas.drawCircle(c.x, c.y, c.r, paint);
        }
    }

    private static boolean isDpad(Control c) {
        return c.padButton >= PAD_DPAD_UP && c.padButton <= PAD_DPAD_LEFT;
    }

    private Control controlForButton(int padButton) {
        for (Control c : controls) {
            if (c.padButton == padButton)
                return c;
        }
        return null;
    }

    private void drawConversationLabel(Canvas canvas, int padButton, String text, int color, int a) {
        Control c = controlForButton(padButton);
        if (c == null)
            return;
        labelPaint.setTextSize(Math.max(20f, c.r * 0.82f));
        labelPaint.setColor(color);
        labelPaint.setAlpha(a);
        canvas.drawText(text, c.x, c.y + c.r * 2.05f, labelPaint);
        labelPaint.setAlpha(255);
    }

    /** Draws the PlayStation symbol: Triangle, Circle, Cross or Square. */
    private void drawSymbol(Canvas canvas, Control c, int color, int a) {
        symbolPaint.setStyle(Paint.Style.STROKE);
        symbolPaint.setStrokeWidth(Math.max(2f, c.r * (isDpad(c) ? 0.17f : 0.105f)));
        symbolPaint.setStrokeCap(Paint.Cap.ROUND);
        symbolPaint.setStrokeJoin(Paint.Join.ROUND);
        symbolPaint.setColor(Color.argb(a, Color.red(color), Color.green(color), Color.blue(color)));

        float s = c.r * (isDpad(c) ? 0.60f : 0.50f);
        switch (c.symbol) {
            case SYMBOL_TRIANGLE:
                symbolPath.reset();
                symbolPath.moveTo(c.x, c.y - s * 1.05f);
                symbolPath.lineTo(c.x + s * 0.95f, c.y + s * 0.62f);
                symbolPath.lineTo(c.x - s * 0.95f, c.y + s * 0.62f);
                symbolPath.close();
                canvas.drawPath(symbolPath, symbolPaint);
                break;
            case SYMBOL_CIRCLE:
                canvas.drawCircle(c.x, c.y, s * 0.92f, symbolPaint);
                break;
            case SYMBOL_CROSS:
                canvas.drawLine(c.x - s * 0.72f, c.y - s * 0.72f, c.x + s * 0.72f, c.y + s * 0.72f,
                        symbolPaint);
                canvas.drawLine(c.x + s * 0.72f, c.y - s * 0.72f, c.x - s * 0.72f, c.y + s * 0.72f,
                        symbolPaint);
                break;
            case SYMBOL_SQUARE:
                canvas.drawRect(c.x - s * 0.70f, c.y - s * 0.70f, c.x + s * 0.70f, c.y + s * 0.70f,
                        symbolPaint);
                break;
            case SYMBOL_UP:
                canvas.drawLine(c.x - s * 0.78f, c.y + s * 0.32f, c.x, c.y - s * 0.42f, symbolPaint);
                canvas.drawLine(c.x, c.y - s * 0.42f, c.x + s * 0.78f, c.y + s * 0.32f, symbolPaint);
                break;
            case SYMBOL_RIGHT:
                canvas.drawLine(c.x - s * 0.32f, c.y - s * 0.78f, c.x + s * 0.42f, c.y, symbolPaint);
                canvas.drawLine(c.x + s * 0.42f, c.y, c.x - s * 0.32f, c.y + s * 0.78f, symbolPaint);
                break;
            case SYMBOL_DOWN:
                canvas.drawLine(c.x - s * 0.78f, c.y - s * 0.32f, c.x, c.y + s * 0.42f, symbolPaint);
                canvas.drawLine(c.x, c.y + s * 0.42f, c.x + s * 0.78f, c.y - s * 0.32f, symbolPaint);
                break;
            case SYMBOL_LEFT:
                canvas.drawLine(c.x + s * 0.32f, c.y - s * 0.78f, c.x - s * 0.42f, c.y, symbolPaint);
                canvas.drawLine(c.x - s * 0.42f, c.y, c.x + s * 0.32f, c.y + s * 0.78f, symbolPaint);
                break;
            default:
                break;
        }
    }

    private void drawLabel(Canvas canvas, Control c, String label, int a) {
        float maxWidth = c.pill ? c.r * 2.55f : c.r * 1.55f;
        float textSize = Math.min(c.r * 1.05f, maxWidth / (0.60f * Math.max(1, label.length())));
        textSize = Math.max(c.r * 0.42f, textSize);
        labelPaint.setTextSize(textSize);
        labelPaint.setColor(Color.argb(a, 245, 247, 248));
        Paint.FontMetrics f = labelPaint.getFontMetrics();
        canvas.drawText(label, c.x, c.y - (f.ascent + f.descent) * 0.5f, labelPaint);
    }

    /**
     * Mobile San Andreas' buttons are one colour: a white ring and a white symbol on a
     * dark translucent disc. The shoulders, Start and Select stay a little dimmer.
     */
    private int accentColor(Control c) {
        switch (c.symbol) {
            case SYMBOL_TRIANGLE:
            case SYMBOL_CIRCLE:
            case SYMBOL_CROSS:
            case SYMBOL_SQUARE:
                return 0xFFF3F5F6;
            default:
                break;
        }
        switch (c.padButton) {
            case PAD_DPAD_UP:
            case PAD_DPAD_RIGHT:
            case PAD_DPAD_DOWN:
            case PAD_DPAD_LEFT:
                return 0xFFD7DEE2;
            case PAD_LEFT_SHOULDER:
            case PAD_RIGHT_SHOULDER:
                return 0xFFB8C0C6;
            case PAD_START:
                return 0xFFE8ECEE;
            case PAD_BACK:
                return 0xFFA9B4BB;
            default:
                return 0xFF8FA0AC;
        }
    }

    // ---- the game's state ------------------------------------------------

    /**
     * Called when the game starts or stops a vehicle and when a menu opens or closes.
     * The pad changes with it, and a menu releases everything so a direction held when the
     * menu opened cannot move CJ behind it.
     */
    public void setGameState(boolean vehicle, boolean menu, boolean map, boolean talk) {
        if (vehicle != inVehicle) {
            for (Control c : controls) {
                if (c.pressed && !c.visible(vehicle, frontend)) {
                    release(c);
                    c.pointerId = -1;
                }
            }
            inVehicle = vehicle;
            invalidate();
        }
        if (menu != frontend) {
            releaseAll();
            frontend = menu;
            invalidate();
        }
        if (map != mapScreen) {
            mapScreen = map;
            invalidate();
        }
        if (talk != conversation) {
            conversation = talk;
            invalidate();
        }
    }

    // ---- touch -----------------------------------------------------------

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                // A down starts a gesture. Anything still marked held is a touch Android never
                // sent the end of: let it go before this one starts, or a lost up leaves CJ
                // walking on his own.
                releaseAll();
                pointerDown(event, event.getActionIndex());
                break;
            case MotionEvent.ACTION_POINTER_DOWN:
                pointerDown(event, event.getActionIndex());
                break;
            case MotionEvent.ACTION_MOVE:
                pointerMove(event);
                releaseLostPointers(event);
                break;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP:
                pointerUp(event, event.getActionIndex());
                break;
            case MotionEvent.ACTION_CANCEL:
            case MotionEvent.ACTION_OUTSIDE:
                releaseAll();
                break;
            default:
                break;
        }
        invalidate();
        return true;
    }

    private void pointerDown(MotionEvent event, int index) {
        int id = event.getPointerId(index);
        float x = event.getX(index);
        float y = event.getY(index);

        // a button under the finger, nearest first
        Control hit = null;
        float best = Float.MAX_VALUE;
        for (Control c : controls) {
            if (!c.visible(inVehicle, frontend))
                continue;
            float distance = hitDistance(c, x, y);
            if (distance <= 1.15f && distance < best) {
                hit = c;
                best = distance;
            }
        }
        if (hit != null) {
            if (hit.pointerId == -1 && press(hit))
                hit.pointerId = id;
            return;
        }

        // the left part of the screen is the movement stick: it appears where the thumb lands,
        // so it can be kept off the radar at the bottom left
        if (x < getWidth() * 0.45f) {
            // a touch that does not move is also the minimap's waypoint tap; the game
            // takes it only on the radar itself
            if (!frontend) {
                tapPointer = id;
                tapDownX = x;
                tapDownY = y;
                tapDownTime = event.getEventTime();
            }
            if (stickPointer == -1) {
                stickPointer = id;
                stickX = Math.max(stickRadius * 0.7f,
                        Math.min(x, getWidth() * 0.45f - stickRadius * 0.3f));
                stickY = Math.max(stickRadius * 0.7f,
                        Math.min(y, getHeight() - stickRadius * 0.7f));
                // directions count from the ring the thumb can see, not from a clamped point
                stickOriginX = stickX;
                stickOriginY = stickY;
                knobX = stickX;
                knobY = stickY;
                // a direction a lost touch left held goes with the new one
                for (int d = 0; d < 4; d++)
                    setMenuDirection(d, false);
            }
            return;
        }

        // everything else in the right part of the screen is the camera: drag anywhere,
        // as on mobile San Andreas. The ring is drawn under the thumb while it is down.
        if (!frontend && lookPointer == -1) {
            lookPointer = id;
            lookBaseX = Math.max(lookRadius, Math.min(x, getWidth() - lookRadius));
            lookBaseY = Math.max(lookRadius, Math.min(y, getHeight() - lookRadius));
            lookKnobX = x;
            lookKnobY = y;
            beginLook(x, y);
        }
    }

    /** How far a thumb may drift and still be a tap rather than a stick push. */
    private float tapSlop() {
        return Math.min(getWidth(), getHeight()) * 0.035f;
    }

    private static float hitDistance(Control c, float x, float y) {
        float dx = x - c.x;
        float dy = y - c.y;
        if (c.pill) {
            float halfW = c.r * 1.45f;
            return Math.max(Math.abs(dx) / halfW, Math.abs(dy) / c.r);
        }
        return (float) Math.hypot(dx, dy) / c.r;
    }

    private void pointerMove(MotionEvent event) {
        for (int i = 0; i < event.getPointerCount(); i++) {
            int id = event.getPointerId(i);
            float x = event.getX(i);
            float y = event.getY(i);
            if (id == stickPointer) {
                updateStick(x, y);
                if (id == tapPointer && Math.hypot(x - tapDownX, y - tapDownY) > tapSlop())
                    tapPointer = -1;
            } else if (id == lookPointer) {
                updateLook(x, y);
            }
        }
    }

    private void pointerUp(MotionEvent event, int index) {
        int id = event.getPointerId(index);
        for (Control c : controls) {
            if (c.pointerId == id) {
                release(c);
                c.pointerId = -1;
            }
        }
        if (id == tapPointer) {
            tapPointer = -1;
            float x = event.getX(index);
            float y = event.getY(index);
            if (event.getEventTime() - tapDownTime < 350 &&
                Math.hypot(x - tapDownX, y - tapDownY) <= tapSlop() &&
                getWidth() > 0 && getHeight() > 0)
                nativeRadarTap(x / getWidth(), y / getHeight());
        }
        if (id == stickPointer)
            releaseStick();
        if (id == lookPointer)
            releaseLook();
    }

    /**
     * A pointer we were tracking is gone from the event, though no ACTION_UP named it:
     * Android can lose one when a system gesture or a second window takes over. Releasing
     * it here keeps a direction or a button from staying held forever.
     */
    private void releaseLostPointers(MotionEvent event) {
        for (Control c : controls) {
            if (c.pointerId != -1 && event.findPointerIndex(c.pointerId) == -1) {
                release(c);
                c.pointerId = -1;
            }
        }
        if (stickPointer != -1 && event.findPointerIndex(stickPointer) == -1)
            releaseStick();
        if (lookPointer != -1 && event.findPointerIndex(lookPointer) == -1)
            releaseLook();
    }

    private void releaseStick() {
        stickPointer = -1;
        stickX = stickHomeX;
        stickY = stickHomeY;
        knobX = stickX;
        knobY = stickY;
        if (frontend) {
            for (int d = 0; d < 4; d++)
                setMenuDirection(d, false);
        } else {
            setAxis(AXIS_LEFT_X, 0);
            setAxis(AXIS_LEFT_Y, 0);
        }
    }

    private void releaseLook() {
        lookPointer = -1;
        lookKnobX = lookBaseX = lookHomeX;
        lookKnobY = lookBaseY = lookHomeY;
        // Let run() send a last flick's travel (it may have arrived between two frames)
        // and then settle the axis back to the centre. Without that last zero the game
        // would keep reading the axis the last frame set, and the camera would drift.
        if (!lookTicking) {
            lookTicking = true;
            postOnAnimation(this);
        }
    }

    private boolean press(Control c) {
        c.pressed = true;
        if (c.alwaysKey) {
            SDLActivity.onNativeKeyDown(c.menuKey);
        } else if (frontend) {
            // on the map screen Circle marks the waypoint, as the pad's does there;
            // Start still backs out of the map
            if (mapScreen && c.padButton == PAD_B)
                nativePadButton(PAD_B, true);
            else if (c.menuKey != 0)
                SDLActivity.onNativeKeyDown(c.menuKey);
        } else if (c.triggerAxis != -1) {
            setAxis(c.triggerAxis, TRIGGER_PRESSED);
        } else {
            nativePadButton(c.padButton, true);
        }
        return true;
    }

    private void release(Control c) {
        if (!c.pressed)
            return;
        if (c.alwaysKey) {
            SDLActivity.onNativeKeyUp(c.menuKey);
        } else if (frontend) {
            if (mapScreen && c.padButton == PAD_B)
                nativePadButton(PAD_B, false);
            else if (c.menuKey != 0)
                SDLActivity.onNativeKeyUp(c.menuKey);
        } else if (c.triggerAxis != -1) {
            setAxis(c.triggerAxis, TRIGGER_RELEASED);
        } else {
            nativePadButton(c.padButton, false);
        }
        c.pressed = false;
    }

    private void updateStick(float x, float y) {
        // travel from where the thumb landed, not from the drawn ring's centre
        float dx = (x - stickOriginX) / stickRadius;
        float dy = (y - stickOriginY) / stickRadius;
        float length = (float) Math.hypot(dx, dy);

        float shownX = dx, shownY = dy;
        if (length > 1f) {
            shownX /= length;
            shownY /= length;
            length = 1f;
        }
        knobX = stickX + shownX * stickRadius * 0.62f;
        knobY = stickY + shownY * stickRadius * 0.62f;

        if (frontend) {
            updateMenuDirection(FORWARD, -dy);
            updateMenuDirection(BACK, dy);
            updateMenuDirection(LEFT, -dx);
            updateMenuDirection(RIGHT, dx);
            return;
        }

        // the pad's own dead zone is 0.3 of the radius in CapturePad; below it the stick is
        // centred, and the knob still follows the thumb so the pad feels alive
        if (length < STICK_DEAD) {
            setAxis(AXIS_LEFT_X, 0);
            setAxis(AXIS_LEFT_Y, 0);
            return;
        }
        setAxis(AXIS_LEFT_X, (int) (shownX * 32767f));
        setAxis(AXIS_LEFT_Y, (int) (shownY * 32767f));
    }

    private void updateLook(float x, float y) {
        // Drag-to-look: only the distance moved since the last event is the camera's
        // travel. run() turns it into right-stick values once an animation frame, so a
        // quick swipe turns further than a slow one and a resting thumb stops the camera.
        float dx = x - lookLastX;
        float dy = y - lookLastY;
        lookLastX = x;
        lookLastY = y;
        if (invertLookX)
            dx = -dx;
        if (invertLookY)
            dy = -dy;
        lookAccX += dx;
        lookAccY += dy;

        // the ring's knob follows the thumb, capped at the ring's edge
        float shownX = (x - lookBaseX) / lookRadius;
        float shownY = (y - lookBaseY) / lookRadius;
        float length = (float) Math.hypot(shownX, shownY);
        if (length > 1f) {
            shownX /= length;
            shownY /= length;
        }
        lookKnobX = lookBaseX + shownX * lookRadius * 0.70f;
        lookKnobY = lookBaseY + shownY * lookRadius * 0.70f;
    }

    private void beginLook(float x, float y) {
        lookLastX = x;
        lookLastY = y;
        lookAccX = lookAccY = 0f;
        if (!lookTicking) {
            lookTicking = true;
            postOnAnimation(this);
        }
    }

    /** One animation frame of the camera drag. */
    @Override
    public void run() {
        if (lookPointer == -1) {
            // The finger is up. Send whatever travel had not been sent yet (a quick
            // flick), then settle the axis on the next frame.
            if (lookAccX != 0f || lookAccY != 0f) {
                setAxis(AXIS_RIGHT_X, clampAxis(lookAccX * 1100f * lookSensitivity));
                setAxis(AXIS_RIGHT_Y, clampAxis(lookAccY * 1100f * lookSensitivity));
                lookAccX = lookAccY = 0f;
                postOnAnimation(this);
                return;
            }
            lookTicking = false;
            setAxis(AXIS_RIGHT_X, 0);
            setAxis(AXIS_RIGHT_Y, 0);
            return;
        }
        // one pixel of drag is a few percent of the stick; 12 px in a frame is a
        // comfortable turn at the launcher's default sensitivity
        int vx = clampAxis(lookAccX * 1100f * lookSensitivity);
        int vy = clampAxis(lookAccY * 1100f * lookSensitivity);
        setAxis(AXIS_RIGHT_X, vx);
        setAxis(AXIS_RIGHT_Y, vy);
        lookAccX = lookAccY = 0f;
        postOnAnimation(this);
    }

    private static int clampAxis(float value) {
        if (value > 32767f)
            return 32767;
        if (value < -32767f)
            return -32767;
        return (int) value;
    }

    private void setAxis(int axis, int value) {
        // only send a change: SDL's event queue and the game's pad code both read these, and
        // a stream of identical values would keep the event thread busy
        if (axis == AXIS_LEFT_X) {
            if (leftAxisX == value)
                return;
            leftAxisX = value;
        } else if (axis == AXIS_LEFT_Y) {
            if (leftAxisY == value)
                return;
            leftAxisY = value;
        } else if (axis == AXIS_RIGHT_X) {
            if (rightAxisX == value)
                return;
            rightAxisX = value;
        } else if (axis == AXIS_RIGHT_Y) {
            if (rightAxisY == value)
                return;
            rightAxisY = value;
        } else if (axis == AXIS_TRIGGER_LEFT) {
            if (leftTrigger == value)
                return;
            leftTrigger = value;
        } else if (axis == AXIS_TRIGGER_RIGHT) {
            if (rightTrigger == value)
                return;
            rightTrigger = value;
        }
        nativePadAxis(axis, value);
    }

    private void updateMenuDirection(int direction, float amount) {
        // hysteresis, so a thumb resting on a threshold doesn't scroll a menu forever
        float threshold = directionHeld[direction] ? MENU_OFF : MENU_ON;
        setMenuDirection(direction, amount > threshold);
    }

    private void setMenuDirection(int direction, boolean on) {
        if (directionHeld[direction] == on)
            return;
        directionHeld[direction] = on;
        for (int key : MENU_KEYS[direction]) {
            if (on)
                SDLActivity.onNativeKeyDown(key);
            else
                SDLActivity.onNativeKeyUp(key);
        }
    }

    /** Releases everything: called when the game pauses, loses focus, or opens a menu. */
    public void releaseAll() {
        for (Control c : controls) {
            if (c.pointerId != -1 || c.pressed) {
                release(c);
                c.pointerId = -1;
            }
        }
        releaseStick();
        releaseLook();
        tapPointer = -1;
        for (int d = 0; d < 4; d++)
            setMenuDirection(d, false);
        setAxis(AXIS_TRIGGER_LEFT, TRIGGER_RELEASED);
        setAxis(AXIS_TRIGGER_RIGHT, TRIGGER_RELEASED);
        invalidate();
    }
}
