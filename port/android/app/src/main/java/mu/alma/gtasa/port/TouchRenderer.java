package mu.alma.gtasa.port;

import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.RectF;
import android.graphics.Typeface;

/** Draws the flat touch controls. Shared by the game overlay and the layout editor. */
final class TouchRenderer {

    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint border = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Paint text = new Paint(Paint.ANTI_ALIAS_FLAG);

    TouchRenderer() {
        text.setTextAlign(Paint.Align.CENTER);
        text.setTypeface(Typeface.create(Typeface.DEFAULT, Typeface.BOLD));
    }

    static RectF rect(TouchLayout.Item item, int width, int height) {
        float unit = Math.min(width, height);
        float w = Math.max(1f, item.w * unit);
        float h = Math.max(1f, item.h * unit);
        float cx = item.x * width;
        float cy = item.y * height;
        return new RectF(cx - w * 0.5f, cy - h * 0.5f, cx + w * 0.5f, cy + h * 0.5f);
    }

    static float radius(TouchLayout.Item item, int width, int height) {
        float unit = Math.min(width, height);
        return Math.max(1f, Math.min(item.w, item.h) * unit * 0.5f);
    }

    void draw(Canvas canvas, TouchLayout.Item item, RectF bounds, boolean pressed, float alphaScale) {
        float opacity = Math.max(0f, Math.min(1f, item.opacity * alphaScale));
        if (item.isStick()) {
            drawStick(canvas, bounds, opacity, bounds.centerX(), bounds.centerY(), pressed);
        } else {
            drawButton(canvas, item, bounds, pressed, opacity);
        }
    }

    private void drawButton(Canvas canvas, TouchLayout.Item item, RectF bounds,
                            boolean pressed, float opacity) {
        float radius = Math.max(2f, Math.min(bounds.width(), bounds.height()) * 0.035f);
        float borderWidth = Math.max(1.5f, Math.min(bounds.width(), bounds.height()) * 0.018f);

        fill.setStyle(Paint.Style.FILL);
        fill.setColor(Color.argb((int) (255f * opacity * (pressed ? 0.74f : 0.50f)), 12, 14, 16));
        canvas.drawRoundRect(bounds, radius, radius, fill);

        border.setStyle(Paint.Style.STROKE);
        border.setStrokeWidth(borderWidth);
        border.setColor(Color.argb((int) (255f * opacity * (pressed ? 0.98f : 0.62f)),
                232, 236, 238));
        canvas.drawRoundRect(bounds, radius, radius, border);

        String label = item.label;
        float maxTextWidth = bounds.width() * 0.84f;
        float textSize = Math.min(bounds.height() * 0.34f,
                maxTextWidth / (0.60f * Math.max(1, label.length())));
        text.setTextSize(Math.max(8f, textSize));
        text.setColor(Color.argb((int) (255f * opacity * 0.94f), 244, 246, 247));
        Paint.FontMetrics metrics = text.getFontMetrics();
        canvas.drawText(label, bounds.centerX(),
                bounds.centerY() - (metrics.ascent + metrics.descent) * 0.5f, text);
    }

    void drawStick(Canvas canvas, RectF bounds, float opacity, float knobX, float knobY,
                   boolean pressed) {
        float cx = bounds.centerX();
        float cy = bounds.centerY();
        float radius = Math.min(bounds.width(), bounds.height()) * 0.5f;

        fill.setStyle(Paint.Style.FILL);
        fill.setColor(Color.argb((int) (255f * opacity * 0.08f), 10, 12, 14));
        canvas.drawCircle(cx, cy, radius, fill);

        border.setStyle(Paint.Style.STROKE);
        border.setStrokeWidth(Math.max(2f, radius * 0.035f));
        border.setColor(Color.argb((int) (255f * opacity * (pressed ? 0.85f : 0.55f)),
                228, 233, 236));
        canvas.drawCircle(cx, cy, radius, border);

        fill.setColor(Color.argb((int) (255f * opacity * (pressed ? 0.62f : 0.42f)),
                232, 236, 238));
        canvas.drawCircle(knobX, knobY, radius * 0.30f, fill);
    }
}
