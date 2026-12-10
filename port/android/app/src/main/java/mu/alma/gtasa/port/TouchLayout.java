package mu.alma.gtasa.port;

import android.content.SharedPreferences;
import android.view.KeyEvent;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.util.ArrayList;
import java.util.List;

/** The touch layout: control positions, sizes, opacity and SDL bindings. */
final class TouchLayout {

    static final int TYPE_STICK = 0;
    static final int TYPE_BUTTON = 1;

    static final class Item {
        String id;
        String label;
        String menuLabel;
        int type;
        float x, y;
        float w, h;
        float opacity;
        boolean visible;
        int padButton;
        int triggerAxis;
        int menuKey;
        boolean alwaysKey;

        Item(String id, String label, String menuLabel, int type, int padButton,
             int triggerAxis, int menuKey, boolean alwaysKey,
             float x, float y, float w, float h) {
            this.id = id;
            this.label = label;
            this.menuLabel = menuLabel;
            this.type = type;
            this.padButton = padButton;
            this.triggerAxis = triggerAxis;
            this.menuKey = menuKey;
            this.alwaysKey = alwaysKey;
            this.x = x;
            this.y = y;
            this.w = w;
            this.h = h;
            this.opacity = 0.84f;
            this.visible = true;
        }

        Item copy() {
            Item item = new Item(id, label, menuLabel, type, padButton, triggerAxis, menuKey,
                    alwaysKey, x, y, w, h);
            item.opacity = opacity;
            item.visible = visible;
            return item;
        }

        boolean isStick() {
            return type == TYPE_STICK;
        }
    }

    private final List<Item> items = new ArrayList<Item>();

    List<Item> items() {
        return items;
    }

    Item find(String id) {
        for (Item item : items) {
            if (item.id.equals(id))
                return item;
        }
        return null;
    }

    TouchLayout copy() {
        TouchLayout layout = new TouchLayout();
        for (Item item : items)
            layout.items.add(item.copy());
        return layout;
    }

    String toJson() {
        try {
            JSONObject root = new JSONObject();
            root.put("version", 2);
            JSONArray array = new JSONArray();
            for (Item item : items) {
                JSONObject entry = new JSONObject();
                entry.put("id", item.id);
                entry.put("label", item.label);
                if (item.menuLabel != null)
                    entry.put("menuLabel", item.menuLabel);
                entry.put("type", item.type);
                entry.put("x", item.x);
                entry.put("y", item.y);
                entry.put("w", item.w);
                entry.put("h", item.h);
                entry.put("opacity", item.opacity);
                entry.put("visible", item.visible);
                entry.put("pad", item.padButton);
                entry.put("trigger", item.triggerAxis);
                entry.put("key", item.menuKey);
                entry.put("alwaysKey", item.alwaysKey);
                array.put(entry);
            }
            root.put("items", array);
            return root.toString();
        } catch (JSONException e) {
            return "";
        }
    }

    static TouchLayout fromJson(String json) {
        if (json == null || json.isEmpty())
            return null;
        try {
            JSONObject root = new JSONObject(json);
            JSONArray array = root.optJSONArray("items");
            if (array == null)
                return null;
            TouchLayout layout = new TouchLayout();
            for (int i = 0; i < array.length(); i++) {
                JSONObject entry = array.getJSONObject(i);
                String id = entry.optString("id", "");
                if (id.isEmpty())
                    continue;
                Item item = new Item(id,
                        entry.optString("label", id),
                        entry.has("menuLabel") ? entry.optString("menuLabel") : null,
                        entry.optInt("type", TYPE_BUTTON),
                        entry.optInt("pad", -1),
                        entry.optInt("trigger", -1),
                        entry.optInt("key", 0),
                        entry.optBoolean("alwaysKey", false),
                        (float) entry.optDouble("x", 0.5),
                        (float) entry.optDouble("y", 0.5),
                        (float) entry.optDouble("w", 0.1),
                        (float) entry.optDouble("h", 0.08));
                item.opacity = (float) entry.optDouble("opacity", 0.84);
                item.visible = entry.optBoolean("visible", true);
                layout.items.add(item);
            }
            return layout.items.isEmpty() ? null : layout;
        } catch (JSONException e) {
            return null;
        }
    }

    static TouchLayout load(SharedPreferences prefs) {
        TouchLayout layout = fromJson(prefs.getString(LauncherSettings.KEY_TOUCH_LAYOUT, ""));
        return layout != null ? layout : defaultLayout();
    }

    void save(SharedPreferences prefs) {
        prefs.edit().putString(LauncherSettings.KEY_TOUCH_LAYOUT, toJson()).apply();
    }

    static TouchLayout defaultLayout() {
        TouchLayout layout = new TouchLayout();
        layout.add(new Item("joystick", "MOVE", null, TYPE_STICK, -1, -1, 0, false,
                0.170f, 0.730f, 0.300f, 0.300f));

        layout.add(button("l1", "L1", null, 9, -1, 0, false, 0.075f, 0.190f, 0.100f, 0.070f));
        layout.add(button("l2", "L2", null, -1, 4, 0, false, 0.075f, 0.275f, 0.100f, 0.070f));
        layout.add(button("r1", "R1", null, 10, -1, 0, false, 0.925f, 0.190f, 0.100f, 0.070f));
        layout.add(button("r2", "R2", null, -1, 5, 0, false, 0.925f, 0.275f, 0.100f, 0.070f));

        layout.add(button("select", "SELECT", null, 4, -1, 0, false,
                0.455f, 0.180f, 0.110f, 0.060f));
        layout.add(button("start", "START", "PAUSE", 6, -1, KeyEvent.KEYCODE_ESCAPE, true,
                0.545f, 0.180f, 0.110f, 0.060f));

        layout.add(button("l3", "L3", null, 7, -1, 0, false, 0.315f, 0.625f, 0.090f, 0.065f));
        layout.add(button("r3", "R3", null, 8, -1, 0, false, 0.700f, 0.900f, 0.090f, 0.065f));

        layout.add(button("triangle", "TRIANGLE", null, 3, -1, 0, false,
                0.875f, 0.700f, 0.125f, 0.090f));
        layout.add(button("circle", "CIRCLE", "BACK", 1, -1, KeyEvent.KEYCODE_ESCAPE, false,
                0.930f, 0.790f, 0.125f, 0.090f));
        layout.add(button("cross", "CROSS", "OK", 0, -1, KeyEvent.KEYCODE_ENTER, false,
                0.875f, 0.880f, 0.125f, 0.090f));
        layout.add(button("square", "SQUARE", null, 2, -1, 0, false,
                0.820f, 0.790f, 0.125f, 0.090f));
        return layout;
    }

    static Item defaultItem(String id) {
        for (Item item : defaultLayout().items) {
            if (item.id.equals(id))
                return item;
        }
        switch (id) {
            case "dpad_up":
                return button(id, "UP", null, 11, -1, KeyEvent.KEYCODE_DPAD_UP, false,
                        0.350f, 0.740f, 0.085f, 0.065f);
            case "dpad_down":
                return button(id, "DOWN", null, 13, -1, KeyEvent.KEYCODE_DPAD_DOWN, false,
                        0.350f, 0.900f, 0.085f, 0.065f);
            case "dpad_left":
                return button(id, "LEFT", null, 14, -1, KeyEvent.KEYCODE_DPAD_LEFT, false,
                        0.265f, 0.820f, 0.085f, 0.065f);
            case "dpad_right":
                return button(id, "RIGHT", null, 12, -1, KeyEvent.KEYCODE_DPAD_RIGHT, false,
                        0.435f, 0.820f, 0.085f, 0.065f);
            default:
                return null;
        }
    }

    private static Item button(String id, String label, String menuLabel, int padButton,
                               int triggerAxis, int menuKey, boolean alwaysKey,
                               float x, float y, float w, float h) {
        return new Item(id, label, menuLabel, TYPE_BUTTON, padButton, triggerAxis, menuKey,
                alwaysKey, x, y, w, h);
    }

    private void add(Item item) {
        items.add(item);
    }

    private TouchLayout() {
    }
}
