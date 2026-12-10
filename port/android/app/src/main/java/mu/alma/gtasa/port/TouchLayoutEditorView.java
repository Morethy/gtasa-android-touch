package mu.alma.gtasa.port;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.view.MotionEvent;
import android.view.View;

import java.util.ArrayList;
import java.util.List;

/** Full-screen drag and resize editor for the touch layout. */
final class TouchLayoutEditorView extends View {

    interface Listener {
        void onEditorChanged();
    }

    static final String[] ALL_IDS = {
            "dpad_up", "dpad_down", "dpad_left", "dpad_right",
            "joystick", "l1", "l2", "r1", "r2", "l3", "r3",
            "select", "start", "triangle", "circle", "cross", "square",
    };

    private static final int MODE_NONE = 0, MODE_MOVE = 1, MODE_RESIZE = 2;

    private final TouchRenderer renderer = new TouchRenderer();
    private final Paint gridPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint selectPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint handlePaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint labelPaint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint labelBackground = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final RectF itemRect = new RectF();
    private final RectF selectedRect = new RectF();
    private final RectF labelRect = new RectF();

    private final List<TouchLayout> undo = new ArrayList<TouchLayout>();
    private final List<TouchLayout> redo = new ArrayList<TouchLayout>();

    private TouchLayout layout;
    private Listener listener;
    private String selectedId;
    private boolean snap = true;
    private float gridStep;

    private int mode = MODE_NONE;
    private int pointerId = -1;
    private int handle = -1;
    private float downX, downY;
    private float startX, startY, startW, startH;
    private TouchLayout.Item gestureItem;
    private TouchLayout gestureBefore;

    TouchLayoutEditorView(Context context, TouchLayout layout) {
        super(context);
        this.layout = layout;
        setClickable(true);
        setFocusable(true);
        selectPaint.setStyle(Paint.Style.STROKE);
        selectPaint.setStrokeWidth(dp(1.5f));
        selectPaint.setColor(0xFFFFC24B);
        labelPaint.setTextSize(dp(11));
        labelPaint.setColor(0xFFFFD27A);
        labelPaint.setTypeface(Typeface.create(Typeface.DEFAULT, Typeface.BOLD));
        labelBackground.setColor(0xE6141719);
        labelBackground.setStyle(Paint.Style.FILL);
    }

    void setListener(Listener listener) {
        this.listener = listener;
    }

    TouchLayout layout() {
        return layout;
    }

    boolean isSnapEnabled() {
        return snap;
    }

    void setSnap(boolean enabled) {
        snap = enabled;
        invalidate();
    }

    boolean canUndo() {
        return !undo.isEmpty();
    }

    boolean canRedo() {
        return !redo.isEmpty();
    }

    boolean hasSelection() {
        return selectedId != null && layout.find(selectedId) != null;
    }

    TouchLayout.Item selectedItem() {
        return selectedId == null ? null : layout.find(selectedId);
    }

    void undo() {
        if (undo.isEmpty())
            return;
        redo.add(layout.copy());
        layout = undo.remove(undo.size() - 1);
        selectedId = null;
        mode = MODE_NONE;
        changed();
    }

    void redo() {
        if (redo.isEmpty())
            return;
        undo.add(layout.copy());
        layout = redo.remove(redo.size() - 1);
        selectedId = null;
        mode = MODE_NONE;
        changed();
    }

    boolean addItem(String id) {
        if (layout.find(id) != null)
            return false;
        TouchLayout.Item item = TouchLayout.defaultItem(id);
        if (item == null)
            return false;
        undo.add(layout.copy());
        trimUndo();
        redo.clear();
        layout.items().add(item);
        selectedId = id;
        changed();
        return true;
    }

    void updateSelected(int opacityPercent, int widthPercent, int heightPercent, boolean visible) {
        TouchLayout.Item item = selectedItem();
        if (item == null)
            return;
        undo.add(layout.copy());
        trimUndo();
        redo.clear();
        item.opacity = Math.max(10, Math.min(100, opacityPercent)) / 100f;
        float w = Math.max(4, Math.min(60, widthPercent)) / 100f;
        float h = Math.max(4, Math.min(60, heightPercent)) / 100f;
        if (item.isStick()) {
            float side = Math.max(w, h);
            item.w = side;
            item.h = side;
        } else {
            item.w = w;
            item.h = h;
        }
        item.visible = visible;
        keepInside(item);
        changed();
    }

    void removeSelected() {
        TouchLayout.Item item = selectedItem();
        if (item == null)
            return;
        undo.add(layout.copy());
        trimUndo();
        redo.clear();
        layout.items().remove(item);
        selectedId = null;
        changed();
    }

    private void changed() {
        invalidate();
        if (listener != null)
            listener.onEditorChanged();
    }

    private void trimUndo() {
        while (undo.size() > 40)
            undo.remove(0);
    }

    @Override
    protected void onSizeChanged(int w, int h, int oldw, int oldh) {
        super.onSizeChanged(w, h, oldw, oldh);
        gridStep = Math.max(dp(14), Math.min(w, h) / 24f);
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        canvas.drawColor(0xFF0C0D0E);
        if (snap)
            drawGrid(canvas);

        for (TouchLayout.Item item : layout.items()) {
            RectF rect = TouchRenderer.rect(item, getWidth(), getHeight());
            renderer.draw(canvas, item, rect, false, item.visible ? 1f : 0.32f);
        }

        TouchLayout.Item selected = selectedItem();
        if (selected != null) {
            selectedRect.set(TouchRenderer.rect(selected, getWidth(), getHeight()));
            drawSelection(canvas, selected, selectedRect);
        }
    }

    private void drawGrid(Canvas canvas) {
        gridPaint.setStyle(Paint.Style.STROKE);
        gridPaint.setStrokeWidth(1f);
        for (float x = 0f; x <= getWidth(); x += gridStep) {
            int index = Math.round(x / gridStep);
            gridPaint.setColor(index % 4 == 0 ? 0x18FFFFFF : 0x0CFFFFFF);
            canvas.drawLine(x, 0f, x, getHeight(), gridPaint);
        }
        for (float y = 0f; y <= getHeight(); y += gridStep) {
            int index = Math.round(y / gridStep);
            gridPaint.setColor(index % 4 == 0 ? 0x18FFFFFF : 0x0CFFFFFF);
            canvas.drawLine(0f, y, getWidth(), y, gridPaint);
        }
    }

    private void drawSelection(Canvas canvas, TouchLayout.Item item, RectF rect) {
        canvas.drawRect(rect, selectPaint);

        float size = dp(5);
        for (float[] point : handlePoints(rect)) {
            handlePaint.setStyle(Paint.Style.FILL);
            handlePaint.setColor(0xFFFFC24B);
            canvas.drawRect(point[0] - size, point[1] - size, point[0] + size, point[1] + size,
                    handlePaint);
            handlePaint.setStyle(Paint.Style.STROKE);
            handlePaint.setStrokeWidth(dp(1));
            handlePaint.setColor(0xFF1A1D1F);
            canvas.drawRect(point[0] - size, point[1] - size, point[0] + size, point[1] + size,
                    handlePaint);
        }

        String label = item.label + "  " + Math.round(item.w * 100f) + "% x "
                + Math.round(item.h * 100f) + "%";
        float textWidth = labelPaint.measureText(label);
        float padding = dp(6);
        float textHeight = labelPaint.getFontMetrics().descent
                - labelPaint.getFontMetrics().ascent;
        float labelTop = rect.top - textHeight - padding * 2 - dp(7);
        if (labelTop < 0)
            labelTop = rect.bottom + dp(7);
        if (labelTop + textHeight + padding * 2 > getHeight())
            labelTop = Math.max(0, getHeight() - textHeight - padding * 2);
        float labelLeft = Math.max(0, Math.min(getWidth() - textWidth - padding * 2,
                rect.centerX() - textWidth * 0.5f - padding));
        labelRect.set(labelLeft, labelTop, labelLeft + textWidth + padding * 2,
                labelTop + textHeight + padding * 2);
        canvas.drawRoundRect(labelRect, dp(3), dp(3), labelBackground);
        Paint.FontMetrics metrics = labelPaint.getFontMetrics();
        canvas.drawText(label, labelRect.left + padding,
                labelRect.centerY() - (metrics.ascent + metrics.descent) * 0.5f, labelPaint);
    }

    @Override
    public boolean onTouchEvent(MotionEvent event) {
        float x = event.getX(event.getActionIndex());
        float y = event.getY(event.getActionIndex());
        switch (event.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN:
                if (pointerId != -1)
                    return true;
                pointerId = event.getPointerId(event.getActionIndex());
                downX = x;
                downY = y;
                if (hasSelection()) {
                    selectedRect.set(TouchRenderer.rect(selectedItem(), getWidth(), getHeight()));
                    int hitHandle = handleAt(selectedRect, x, y);
                    if (hitHandle >= 0) {
                        gestureItem = selectedItem();
                        startGesture(hitHandle);
                        return true;
                    }
                }
                TouchLayout.Item hit = itemAt(x, y);
                if (hit != null) {
                    selectedId = hit.id;
                    selectedRect.set(TouchRenderer.rect(hit, getWidth(), getHeight()));
                    gestureItem = hit;
                    startGesture(-1);
                    if (listener != null)
                        listener.onEditorChanged();
                } else {
                    selectedId = null;
                    gestureItem = null;
                    changed();
                }
                invalidate();
                return true;
            case MotionEvent.ACTION_MOVE:
                if (event.findPointerIndex(pointerId) == -1)
                    return true;
                updateGesture(x, y);
                return true;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP:
                if (event.getPointerId(event.getActionIndex()) != pointerId)
                    return true;
                finishGesture();
                return true;
            case MotionEvent.ACTION_CANCEL:
                finishGesture();
                return true;
            default:
                return true;
        }
    }

    private void startGesture(int handleIndex) {
        mode = handleIndex >= 0 ? MODE_RESIZE : MODE_MOVE;
        handle = handleIndex;
        gestureBefore = layout.copy();
        startX = gestureItem.x;
        startY = gestureItem.y;
        startW = gestureItem.w;
        startH = gestureItem.h;
    }

    private void updateGesture(float x, float y) {
        if (gestureItem == null || mode == MODE_NONE)
            return;
        float unit = Math.max(1f, Math.min(getWidth(), getHeight()));
        float dx = (x - downX) / Math.max(1f, getWidth());
        float dy = (y - downY) / Math.max(1f, getHeight());

        if (mode == MODE_MOVE) {
            gestureItem.x = startX + dx;
            gestureItem.y = startY + dy;
            if (snap) {
                gestureItem.x = snapX(gestureItem.x);
                gestureItem.y = snapY(gestureItem.y);
            }
            keepInside(gestureItem);
        } else {
            float left = startX - startW * unit * 0.5f / getWidth();
            float right = startX + startW * unit * 0.5f / getWidth();
            float top = startY - startH * unit * 0.5f / getHeight();
            float bottom = startY + startH * unit * 0.5f / getHeight();
            float minW = 0.05f * unit / getWidth();
            float minH = 0.05f * unit / getHeight();

            if (handle == 0 || handle == 6 || handle == 7)
                left = Math.min(right - minW, Math.max(0f, left + dx));
            if (handle == 2 || handle == 3 || handle == 4)
                right = Math.max(left + minW, Math.min(1f, right + dx));
            if (handle == 0 || handle == 1 || handle == 2)
                top = Math.min(bottom - minH, Math.max(0f, top + dy));
            if (handle == 4 || handle == 5 || handle == 6)
                bottom = Math.max(top + minH, Math.min(1f, bottom + dy));

            float newW = (right - left) * getWidth() / unit;
            float newH = (bottom - top) * getHeight() / unit;
            float cx = (left + right) * 0.5f;
            float cy = (top + bottom) * 0.5f;
            gestureItem.x = cx;
            gestureItem.y = cy;
            gestureItem.w = Math.max(0.05f, newW);
            gestureItem.h = Math.max(0.05f, newH);
            if (snap) {
                gestureItem.w = snapSize(gestureItem.w);
                gestureItem.h = snapSize(gestureItem.h);
                gestureItem.x = snapX(gestureItem.x);
                gestureItem.y = snapY(gestureItem.y);
            }
            if (gestureItem.isStick()) {
                float side = Math.max(gestureItem.w, gestureItem.h);
                gestureItem.w = side;
                gestureItem.h = side;
            }
            keepInside(gestureItem);
        }
        invalidate();
    }

    private void finishGesture() {
        if (gestureItem != null && gestureBefore != null &&
                !gestureBefore.toJson().equals(layout.toJson())) {
            undo.add(gestureBefore);
            trimUndo();
            redo.clear();
        }
        gestureItem = null;
        gestureBefore = null;
        mode = MODE_NONE;
        handle = -1;
        pointerId = -1;
        if (listener != null)
            listener.onEditorChanged();
        invalidate();
    }

    private TouchLayout.Item itemAt(float x, float y) {
        float slop = dp(6);
        for (int i = layout.items().size() - 1; i >= 0; i--) {
            TouchLayout.Item item = layout.items().get(i);
            itemRect.set(TouchRenderer.rect(item, getWidth(), getHeight()));
            itemRect.inset(-slop, -slop);
            if (itemRect.contains(x, y))
                return item;
        }
        return null;
    }

    private int handleAt(RectF rect, float x, float y) {
        float radius = dp(16);
        float[][] points = {
                {rect.left, rect.top}, {rect.centerX(), rect.top}, {rect.right, rect.top},
                {rect.right, rect.centerY()}, {rect.right, rect.bottom},
                {rect.centerX(), rect.bottom}, {rect.left, rect.bottom},
                {rect.left, rect.centerY()},
        };
        for (int i = 0; i < points.length; i++) {
            if (Math.hypot(x - points[i][0], y - points[i][1]) <= radius)
                return i;
        }
        return -1;
    }

    private static float[][] handlePoints(RectF rect) {
        return new float[][]{
                {rect.left, rect.top}, {rect.centerX(), rect.top}, {rect.right, rect.top},
                {rect.right, rect.centerY()}, {rect.right, rect.bottom},
                {rect.centerX(), rect.bottom}, {rect.left, rect.bottom},
                {rect.left, rect.centerY()},
        };
    }

    private void keepInside(TouchLayout.Item item) {
        float unit = Math.max(1f, Math.min(getWidth(), getHeight()));
        float halfW = item.w * unit * 0.5f / Math.max(1f, getWidth());
        float halfH = item.h * unit * 0.5f / Math.max(1f, getHeight());
        item.x = Math.max(halfW, Math.min(1f - halfW, item.x));
        item.y = Math.max(halfH, Math.min(1f - halfH, item.y));
    }

    private float snapX(float value) {
        float step = gridStep / Math.max(1f, getWidth());
        return Math.round(value / step) * step;
    }

    private float snapY(float value) {
        float step = gridStep / Math.max(1f, getHeight());
        return Math.round(value / step) * step;
    }

    private float snapSize(float value) {
        float unit = Math.max(1f, Math.min(getWidth(), getHeight()));
        float step = gridStep / unit;
        return Math.round(value / step) * step;
    }

    private float dp(float value) {
        return value * getResources().getDisplayMetrics().density;
    }
}
