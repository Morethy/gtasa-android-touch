package mu.alma.gtasa.port;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.os.SystemClock;
import android.text.Layout;
import android.text.StaticLayout;
import android.text.TextPaint;
import android.util.TypedValue;
import android.view.View;

import java.util.ArrayList;
import java.util.Iterator;

public class SampChatView extends View {
    private static final long LINE_LIFETIME_MS = 10000;
    private static final long FADE_MS = 1500;
    private static final int MAX_LINES = 10;

    private static final class Line {
        final String text;
        final long expires;
        final StaticLayout layout;

        Line(String text, long expires, StaticLayout layout) {
            this.text = text;
            this.expires = expires;
            this.layout = layout;
        }
    }

    private final ArrayList<Line> lines = new ArrayList<Line>();
    private final TextPaint paint = new TextPaint(TextPaint.ANTI_ALIAS_FLAG);
    private final float density;
    private int builtWidth = -1;

    public SampChatView(Context context) {
        super(context);
        density = getResources().getDisplayMetrics().density;
        paint.setColor(Color.WHITE);
        paint.setTextSize(TypedValue.applyDimension(TypedValue.COMPLEX_UNIT_SP, 13,
                getResources().getDisplayMetrics()));
        paint.setTypeface(Typeface.create(Typeface.DEFAULT, Typeface.BOLD));
        paint.setStyle(Paint.Style.FILL);
        setWillNotDraw(false);
    }

    public void addLine(String text) {
        if (text == null)
            return;
        String clean = text.replaceAll("\\{[0-9A-Fa-f]{6}\\}", "");
        if (clean.isEmpty())
            return;
        lines.add(new Line(clean, SystemClock.uptimeMillis() + LINE_LIFETIME_MS,
                buildLayout(clean, builtWidth > 0 ? builtWidth : fallbackWidth())));
        while (lines.size() > MAX_LINES)
            lines.remove(0);
        requestLayout();
        invalidate();
    }

    private int fallbackWidth() {
        int width = (int) (getResources().getDisplayMetrics().widthPixels * 0.72f);
        width -= getPaddingLeft() + getPaddingRight();
        return width > 0 ? width : 1;
    }

    private StaticLayout buildLayout(String text, int width) {
        if (width <= 0)
            width = 1;
        return StaticLayout.Builder.obtain(text, 0, text.length(), paint, width)
                .setAlignment(Layout.Alignment.ALIGN_NORMAL)
                .setIncludePad(false)
                .setLineSpacing(0.0f, 1.0f)
                .build();
    }

    private void rebuild(int width) {
        ArrayList<Line> rebuilt = new ArrayList<Line>(lines.size());
        for (Line line : lines)
            rebuilt.add(new Line(line.text, line.expires, buildLayout(line.text, width)));
        lines.clear();
        lines.addAll(rebuilt);
        builtWidth = width;
    }

    @Override
    protected void onMeasure(int widthSpec, int heightSpec) {
        int width = MeasureSpec.getSize(widthSpec);
        int contentWidth = width - getPaddingLeft() - getPaddingRight();
        if (contentWidth <= 0)
            contentWidth = fallbackWidth();
        if (contentWidth != builtWidth)
            rebuild(contentWidth);
        int height = getPaddingTop() + getPaddingBottom();
        for (Line line : lines)
            height += line.layout.getHeight() + (int) (density * 2.0f);
        setMeasuredDimension(width, resolveSize(height, heightSpec));
    }

    @Override
    protected void onSizeChanged(int width, int height, int oldWidth, int oldHeight) {
        super.onSizeChanged(width, height, oldWidth, oldHeight);
        int contentWidth = width - getPaddingLeft() - getPaddingRight();
        if (contentWidth > 0 && contentWidth != builtWidth)
            rebuild(contentWidth);
    }

    @Override
    protected void onDraw(Canvas canvas) {
        super.onDraw(canvas);
        final long now = SystemClock.uptimeMillis();
        final float left = getPaddingLeft();
        final float bottom = getHeight() - getPaddingBottom();
        final int save = canvas.save();
        float y = bottom;
        boolean removed = false;
        for (int index = lines.size() - 1; index >= 0; --index) {
            Line line = lines.get(index);
            float alpha = 1.0f;
            if (now >= line.expires)
                alpha = 0.0f;
            else if (now > line.expires - FADE_MS)
                alpha = (line.expires - now) / (float) FADE_MS;
            if (alpha <= 0.0f) {
                lines.remove(index);
                removed = true;
                continue;
            }
            y -= line.layout.getHeight();
            canvas.save();
            canvas.translate(left, y);
            paint.setStyle(Paint.Style.STROKE);
            paint.setStrokeWidth(Math.max(2.0f, density * 2.0f));
            paint.setColor(Color.BLACK);
            paint.setAlpha((int) (alpha * 255.0f));
            line.layout.draw(canvas);
            paint.setStyle(Paint.Style.FILL);
            paint.setColor(Color.WHITE);
            paint.setAlpha((int) (alpha * 255.0f));
            line.layout.draw(canvas);
            canvas.restore();
            y -= density * 2.0f;
        }
        canvas.restoreToCount(save);
        if (removed)
            requestLayout();
        if (!lines.isEmpty())
            postInvalidateDelayed(100);
    }
}
