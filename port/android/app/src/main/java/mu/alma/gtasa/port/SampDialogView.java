package mu.alma.gtasa.port;

import android.content.Context;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.text.InputType;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ArrayAdapter;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.ScrollView;
import android.widget.TextView;

import java.util.ArrayList;
import java.util.List;

public class SampDialogView extends FrameLayout {
    public interface Listener {
        void onRespond(int response, int listItem, String text);
    }

    private final float density;
    private final Listener listener;
    private final int dialogId;
    private final int style;
    private EditText input;
    private ListView list;
    private boolean responded;

    public SampDialogView(Context context, int dialogId, int style, String title,
                          String button1, String button2, String body, Listener listener) {
        super(context);
        this.density = getResources().getDisplayMetrics().density;
        this.dialogId = dialogId;
        this.style = style;
        this.listener = listener;
        setBackgroundColor(0xB3000000);
        setClickable(true);
        build(title, button1, button2, body);
    }

    private static String stripColours(String text) {
        return text == null ? null : text.replaceAll("\\{[0-9A-Fa-f]{6}\\}", "");
    }

    private void build(String title, String button1, String button2, String body) {
        title = stripColours(title);
        button1 = stripColours(button1);
        button2 = stripColours(button2);
        body = stripColours(body);
        LinearLayout panel = new LinearLayout(getContext());
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setPadding((int) (18 * density), (int) (14 * density),
                (int) (18 * density), (int) (12 * density));
        GradientDrawable background = new GradientDrawable();
        background.setColor(0xF0101418);
        background.setCornerRadius(7 * density);
        background.setStroke((int) Math.max(1, density), 0xFFF3D27A);
        panel.setBackground(background);

        if (title != null && !title.isEmpty()) {
            TextView heading = new TextView(getContext());
            heading.setText(title);
            heading.setTextColor(0xFFF3D27A);
            heading.setTextSize(17);
            heading.setTypeface(Typeface.DEFAULT_BOLD);
            heading.setPadding(0, 0, 0, (int) (8 * density));
            panel.addView(heading);
        }

        View content = buildContent(body);
        int screenHeight = getResources().getDisplayMetrics().heightPixels;
        int contentHeight = Math.min((int) (260 * density), (int) (screenHeight * 0.45f));
        if (contentHeight < (int) (120 * density))
            contentHeight = (int) (120 * density);
        LinearLayout.LayoutParams contentParams = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, contentHeight);
        panel.addView(content, contentParams);

        LinearLayout buttons = new LinearLayout(getContext());
        buttons.setOrientation(LinearLayout.HORIZONTAL);
        buttons.setGravity(Gravity.END);
        buttons.setPadding(0, (int) (10 * density), 0, 0);
        if (button2 != null && !button2.isEmpty())
            buttons.addView(makeButton(button2, 0));
        String positive = button1 == null || button1.isEmpty() ? "OK" : button1;
        buttons.addView(makeButton(positive, 1));
        panel.addView(buttons);

        FrameLayout.LayoutParams panelParams = new FrameLayout.LayoutParams(
                (int) (getResources().getDisplayMetrics().widthPixels * 0.86f),
                ViewGroup.LayoutParams.WRAP_CONTENT);
        panelParams.gravity = Gravity.CENTER;
        addView(panel, panelParams);
    }

    private View buildContent(String body) {
        if (style == 2 || style == 4 || style == 5) {
            list = new ListView(getContext());
            List<String> items = new ArrayList<String>();
            if (body != null) {
                for (String line : body.split("\n")) {
                    if (!line.isEmpty())
                        items.add(line);
                }
            }
            ArrayAdapter<String> adapter = new ArrayAdapter<String>(getContext(),
                    android.R.layout.simple_list_item_1, items) {
                @Override
                public View getView(int position, View convertView, ViewGroup parent) {
                    TextView view = (TextView) super.getView(position, convertView, parent);
                    view.setTextColor(Color.WHITE);
                    view.setTextSize(15);
                    view.setTypeface(Typeface.MONOSPACE);
                    return view;
                }
            };
            list.setAdapter(adapter);
            list.setBackgroundColor(0x00000000);
            return list;
        }

        LinearLayout column = new LinearLayout(getContext());
        column.setOrientation(LinearLayout.VERTICAL);
        ScrollView scroll = new ScrollView(getContext());
        TextView text = new TextView(getContext());
        text.setText(body == null ? "" : body);
        text.setTextColor(0xFFE8ECEE);
        text.setTextSize(15);
        text.setTypeface(Typeface.MONOSPACE);
        text.setLineSpacing(0, 1.1f);
        scroll.addView(text);
        column.addView(scroll, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, 0, 1.0f));
        if (style == 1 || style == 3) {
            input = new EditText(getContext());
            input.setSingleLine(true);
            input.setTextColor(Color.WHITE);
            input.setHintTextColor(0xFF889096);
            input.setTextSize(15);
            input.setInputType(style == 3
                    ? InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD
                    : InputType.TYPE_CLASS_TEXT);
            column.addView(input, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        }
        return column;
    }

    private TextView makeButton(String label, final int response) {
        TextView button = new TextView(getContext());
        button.setText(label);
        button.setTextColor(0xFFF3D27A);
        button.setTextSize(14);
        button.setTypeface(Typeface.MONOSPACE, Typeface.BOLD);
        button.setGravity(Gravity.CENTER);
        button.setMinWidth((int) (76 * density));
        button.setMinHeight((int) (44 * density));
        button.setPadding((int) (14 * density), 0, (int) (14 * density), 0);
        GradientDrawable background = new GradientDrawable();
        background.setColor(0x33101418);
        background.setCornerRadius(5 * density);
        background.setStroke((int) Math.max(1, density), 0x99F3D27A);
        button.setBackground(background);
        LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.WRAP_CONTENT, (int) (44 * density));
        params.leftMargin = (int) (8 * density);
        button.setLayoutParams(params);
        button.setOnClickListener(new OnClickListener() {
            @Override
            public void onClick(View view) {
                submit(response);
            }
        });
        return button;
    }

    private void submit(int response) {
        if (responded || listener == null)
            return;
        responded = true;
        int listItem = 0;
        String text = "";
        if (response != 0) {
            if (list != null && list.getSelectedItemPosition() >= 0)
                listItem = list.getSelectedItemPosition();
            if (input != null)
                text = input.getText().toString();
        }
        listener.onRespond(response, listItem, text);
        removeSelf();
    }

    public void dismiss() {
        if (responded)
            return;
        if (listener != null)
            listener.onRespond(0, 0, "");
        removeSelf();
    }

    private void removeSelf() {
        responded = true;
        if (getParent() instanceof ViewGroup)
            ((ViewGroup) getParent()).removeView(this);
    }

    public int getDialogId() {
        return dialogId;
    }
}
