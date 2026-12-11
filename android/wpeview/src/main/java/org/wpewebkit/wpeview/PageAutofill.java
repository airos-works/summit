/*
 * Summit: the page's login forms for Android's Autofill framework (summit#487).
 */

package org.wpewebkit.wpeview;

import android.content.Context;
import android.graphics.Rect;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.text.InputType;
import android.util.Log;
import android.util.SparseArray;
import android.view.View;
import android.view.ViewStructure;
import android.view.autofill.AutofillManager;
import android.view.autofill.AutofillValue;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;
import org.wpewebkit.wpe.WebKitWebView;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;

/**
 * Gives Android's Autofill framework (1Password, Bitwarden, Google Password Manager and other autofill services) the
 * login form of the page a WebView shows, as Chrome and GeckoView do: a virtual structure of the fields of the form
 * that has the focus, with the web domain of the frame that holds it, which the service matches its credentials with.
 * The view reports the field entered and left, the values typed, and commit() when the form is sent, so the service
 * offers to save; it fills what the person picks in the service's own interface.
 *
 * The page's side is a helper script (resources/autofill/summit-autofill.js, as on Linux) in a script world of its own in every frame: the
 * page's scripts cannot see it, call its message handler or read what it fills. Each frame's message about its focused
 * form stays unanswered until the person picks a fill, a later message replaces it, or the page leaves the view: a fill
 * is that answer, so it reaches only the frame (and origin) that the structure described.
 *
 * Pages whose forms may not be saved (private and Tor tabs: {@link WebPage#enableAutofill}) still get fills, but their
 * values are never reported and a sent form cancels the session instead of committing it.
 */
final class PageAutofill {
    private static final String LOGTAG = "WPEAutofill";
    static final String WORLD = "summit-autofill";
    static final String HANDLER = "summitAutofill";
    private static @Nullable String script;
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static final long FRAME_DELAY_MS = 60;

    private static final class Field {
        int index;
        int virtualId;
        String type = "";
        String name = "";
        String id = "";
        String autocomplete = "";
        String label = "";
        String placeholder = "";
        String value = "";
        int maxLength;
        // In the frame's viewport, in logical pixels.
        float[] rect = new float[4];
    }

    private static final class Session {
        WebPage page;
        String token = "";
        String host = "";
        String scheme = "";
        String formName = "";
        String signature = "";
        boolean top;
        int generation;
        List<Field> fields = new ArrayList<>();
        int focusedVirtualId = View.NO_ID;
        @Nullable WebKitWebView.ScriptMessageReply pending;
    }

    private final WebView view;
    private @Nullable Session session;
    // The virtual ids of the fields, by frame token and index, so that a field keeps its id while its frame lives.
    private final HashMap<String, Integer> virtualIds = new HashMap<>();
    private int nextVirtualId = 1;
    // Where the focused frame is in the top frame's visual viewport, and the top frame's pinch zoom.
    private float[] frameOffset = {0, 0};
    private float topScale = 1;
    // Whether the service's list shows for a field of the view, as the framework told, and when a field was entered
    // last: the list takes the window's focus as it shows, at about the same time as the framework tells.
    private boolean listShown;
    private long enteredAt = -1;
    private boolean callbackRegistered;
    private final AutofillManager.AutofillCallback callback = new AutofillManager.AutofillCallback() {
        @Override
        public void onAutofillEvent(@NonNull View eventView, int virtualId, int event) {
            if (eventView != view)
                return;
            boolean wasShown = listShown;
            listShown = event == EVENT_INPUT_SHOWN;
            if (wasShown && !listShown)
                view.autofillListHidden();
        }
    };

    PageAutofill(@NonNull WebView view) { this.view = view; }

    /** The helper script (the repository's resources/autofill), read once from the assets. */
    static @Nullable String script(@NonNull Context context) {
        if (script == null) {
            try (InputStream in = context.getAssets().open("summit-autofill.js")) {
                ByteArrayOutputStream out = new ByteArrayOutputStream();
                byte[] buffer = new byte[8192];
                for (int n; (n = in.read(buffer)) > 0;)
                    out.write(buffer, 0, n);
                script = out.toString(StandardCharsets.UTF_8.name());
            } catch (IOException | RuntimeException e) {
                Log.w(LOGTAG, "cannot read the autofill helper", e);
            }
        }
        return script;
    }

    // ------------------------------------------------------------------ messages of the helper

    /**
     * A message of the helper of one of the frames of {@code root}'s pages: root itself and the windows opened from it,
     * which share its script world and handler. It belongs to the one of them that a WebView shows (preferring the one
     * whose field has the focus); a page out of every view gets nothing.
     */
    static void onMessage(@NonNull WebPage root, @NonNull String body, @NonNull WebKitWebView.ScriptMessageReply reply) {
        JSONObject message;
        try {
            message = new JSONObject(body);
        } catch (JSONException e) {
            reply.reply("");
            return;
        }
        String type = message.optString("t");
        String token = message.optString("token");
        // The field of a frame other than the top one is placed once the top frame told where the frame is, which it
        // does as the focus goes into the frame, at about the same time.
        if (type.equals("focus") && !message.optBoolean("top") && !message.optBoolean("delayed")) {
            try {
                message.put("delayed", true);
            } catch (JSONException e) {
                // Not delayed then.
            }
            MAIN.postDelayed(() -> onMessage(root, message.toString(), reply), FRAME_DELAY_MS);
            return;
        }
        WebPage target = null;
        for (WebPage page : root.autofillPages()) {
            WebView view = page.view;
            if (page.isDestroyed() || view == null || view.page != page)
                continue;
            // Messages about a described form go to its session.
            if (!type.equals("focus") && !type.equals("frame")) {
                PageAutofill autofill = view.existingAutofill();
                if (autofill != null && autofill.session != null && autofill.session.page == page && autofill.session.token.equals(token)) {
                    target = page;
                    break;
                }
                continue;
            }
            if (target == null || (page.inputFieldFocused && !target.inputFieldFocused))
                target = page;
        }
        if (target == null || target.view == null) {
            reply.reply("");
            return;
        }
        target.view.autofill().handle(target, type, message, reply);
    }

    private void handle(@NonNull WebPage page, @NonNull String type, @NonNull JSONObject message,
                        @NonNull WebKitWebView.ScriptMessageReply reply) {
        switch (type) {
        case "focus":
            onFocus(page, message, reply);
            return;
        case "frame":
            if (message.optBoolean("top")) {
                float[] rect = rectOf(message.optJSONArray("rect"));
                frameOffset = new float[] {rect[0], rect[1]};
                topScale = (float)message.optDouble("scale", 1);
            }
            break;
        case "value":
            onValue(message);
            break;
        case "blur":
            onBlur(message);
            break;
        case "submit":
            onSubmit();
            break;
        default:
            break;
        }
        reply.reply("");
    }

    private void onFocus(@NonNull WebPage page, @NonNull JSONObject message, @NonNull WebKitWebView.ScriptMessageReply reply) {
        AutofillManager manager = manager();
        Uri origin = Uri.parse(message.optString("origin"));
        String scheme = origin.getScheme();
        String host = origin.getHost();
        JSONArray list = message.optJSONArray("fields");
        // Opaque origins (sandboxed frames, data: documents) and pages that are not on the web get nothing.
        if (manager == null || !manager.isEnabled() || host == null || host.isEmpty() || list == null ||
            list.length() == 0 || !("https".equals(scheme) || "http".equals(scheme))) {
            reply.reply("");
            return;
        }
        String token = message.optString("token");
        boolean top = message.optBoolean("top");
        if (top) {
            topScale = (float)message.optDouble("scale", 1);
            frameOffset = new float[] {0, 0};
        }
        List<Field> fields = new ArrayList<>();
        StringBuilder signature = new StringBuilder(token).append('|').append(origin.toString());
        int focusedIndex = -1;
        for (int i = 0; i < list.length(); i++) {
            JSONObject item = list.optJSONObject(i);
            if (item == null)
                continue;
            Field field = new Field();
            field.index = item.optInt("i", i);
            field.type = item.optString("type");
            field.name = item.optString("name");
            field.id = item.optString("id");
            field.autocomplete = item.optString("ac");
            field.label = item.optString("label");
            field.placeholder = item.optString("ph");
            field.value = page.autofillSaves ? item.optString("value") : "";
            field.maxLength = item.optInt("max");
            field.rect = rectOf(item.optJSONArray("rect"));
            String key = token + ':' + field.index;
            Integer virtualId = virtualIds.get(key);
            if (virtualId == null) {
                virtualId = nextVirtualId++;
                virtualIds.put(key, virtualId);
            }
            field.virtualId = virtualId;
            if (item.optBoolean("focused"))
                focusedIndex = fields.size();
            fields.add(field);
            signature.append('|').append(field.index).append(field.type).append(field.name).append(field.id);
        }
        if (fields.isEmpty()) {
            reply.reply("");
            return;
        }
        // A layout is not important for autofill on its own, and the framework asks only important views for their
        // virtual structure.
        view.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_YES);
        Session current = session;
        if (current == null || current.page != page || !current.signature.equals(signature.toString())) {
            // Another form: the framework's session for the last one ends, and the next field entered starts one.
            end(true);
            current = new Session();
            current.page = page;
            current.token = token;
            current.host = host;
            current.scheme = scheme;
            current.top = top;
            current.signature = signature.toString();
            current.formName = message.optString("form");
            session = current;
        } else if (current.pending != null) {
            current.pending.reply("");
        }
        current.fields = fields;
        current.generation = message.optInt("gen");
        current.pending = reply;
        if (message.optBoolean("entered") && focusedIndex >= 0) {
            Field focused = fields.get(focusedIndex);
            current.focusedVirtualId = focused.virtualId;
            if (!callbackRegistered) {
                manager.registerCallback(callback);
                callbackRegistered = true;
            }
            enteredAt = SystemClock.uptimeMillis();
            manager.notifyViewEntered(view, focused.virtualId, screenRect(focused));
        }
    }

    private @Nullable Field fieldOf(@NonNull JSONObject message) {
        Session current = session;
        if (current == null)
            return null;
        int index = message.optInt("i", -1);
        for (Field field : current.fields) {
            if (field.index == index)
                return field;
        }
        return null;
    }

    private void onValue(@NonNull JSONObject message) {
        Field field = fieldOf(message);
        AutofillManager manager = manager();
        if (field == null || manager == null || session == null || !session.page.autofillSaves)
            return;
        field.value = message.optString("value");
        manager.notifyValueChanged(view, field.virtualId, AutofillValue.forText(field.value));
    }

    private void onBlur(@NonNull JSONObject message) {
        Field field = fieldOf(message);
        AutofillManager manager = manager();
        if (field == null || manager == null || session == null)
            return;
        manager.notifyViewExited(view, field.virtualId);
        if (session.focusedVirtualId == field.virtualId)
            session.focusedVirtualId = View.NO_ID;
    }

    // The form was sent: the service may offer to save what was typed, except in pages that save nothing.
    private void onSubmit() {
        Session current = session;
        AutofillManager manager = manager();
        if (current == null || manager == null)
            return;
        session = null;
        if (current.pending != null)
            current.pending.reply("");
        stopListening(manager);
        if (current.page.autofillSaves)
            manager.commit();
        else
            manager.cancel();
    }

    /** The page leaves the view, or the view goes: the framework's session ends without saving. */
    void pageLeft() {
        end(true);
        virtualIds.clear();
    }

    private void end(boolean cancel) {
        Session current = session;
        if (current == null)
            return;
        session = null;
        if (current.pending != null)
            current.pending.reply("");
        AutofillManager manager = manager();
        if (manager == null)
            return;
        stopListening(manager);
        if (current.focusedVirtualId != View.NO_ID)
            manager.notifyViewExited(view, current.focusedVirtualId);
        if (cancel)
            manager.cancel();
    }

    // ------------------------------------------------------------------ the view's side

    /** The structure the framework asks the view for: the form of the session, with the web domain of its frame. */
    void provideStructure(@NonNull ViewStructure structure) {
        Session current = session;
        if (current == null)
            return;
        // The framework keeps the scheme and the host of the URI it is given (ViewNode.getWebScheme, getWebDomain).
        structure.setWebDomain(current.scheme + "://" + current.host);
        ViewStructure.HtmlInfo.Builder form = structure.newHtmlInfoBuilder("form");
        if (!current.formName.isEmpty())
            form.addAttribute("name", current.formName);
        structure.setHtmlInfo(form.build());
        int base = structure.addChildCount(current.fields.size());
        boolean hasPassword = false;
        for (Field field : current.fields)
            hasPassword |= field.type.equals("password");
        for (int i = 0; i < current.fields.size(); i++) {
            Field field = current.fields.get(i);
            ViewStructure child = structure.newChild(base + i);
            child.setAutofillId(structure.getAutofillId(), field.virtualId);
            child.setAutofillType(View.AUTOFILL_TYPE_TEXT);
            child.setClassName("android.widget.EditText");
            String[] hints = hintsOf(field, hasPassword);
            if (hints.length > 0)
                child.setAutofillHints(hints);
            child.setInputType(inputTypeOf(field));
            if (!field.placeholder.isEmpty())
                child.setHint(field.placeholder);
            else if (!field.label.isEmpty())
                child.setHint(field.label);
            ViewStructure.HtmlInfo.Builder input = child.newHtmlInfoBuilder("input");
            input.addAttribute("type", field.type);
            if (!field.name.isEmpty())
                input.addAttribute("name", field.name);
            if (!field.id.isEmpty())
                input.addAttribute("id", field.id);
            if (!field.autocomplete.isEmpty())
                input.addAttribute("autocomplete", field.autocomplete);
            if (!field.label.isEmpty())
                input.addAttribute("label", field.label);
            if (!field.placeholder.isEmpty())
                input.addAttribute("placeholder", field.placeholder);
            child.setHtmlInfo(input.build());
            if (current.page.autofillSaves)
                child.setAutofillValue(AutofillValue.forText(field.value));
            child.setDataIsSensitive(!field.value.isEmpty());
            if (field.maxLength > 0)
                child.setMaxTextLength(field.maxLength);
            Rect rect = viewRect(field);
            child.setDimens(rect.left, rect.top, 0, 0, rect.width(), rect.height());
            child.setVisibility(View.VISIBLE);
            child.setEnabled(true);
            child.setFocusable(true);
            child.setFocused(field.virtualId == current.focusedVirtualId);
        }
    }

    /** The values the person picked in the service: to the frame that described the fields, as its answer. */
    void fill(@NonNull SparseArray<AutofillValue> values) {
        Session current = session;
        if (current == null || current.pending == null)
            return;
        JSONObject fill = new JSONObject();
        try {
            for (Field field : current.fields) {
                AutofillValue value = values.get(field.virtualId);
                if (value != null && value.isText())
                    fill.put(String.valueOf(field.index), value.getTextValue().toString());
            }
            if (fill.length() == 0)
                return;
            WebKitWebView.ScriptMessageReply reply = current.pending;
            current.pending = null;
            reply.reply(new JSONObject().put("gen", current.generation).put("fill", fill).toString());
        } catch (JSONException e) {
            Log.w(LOGTAG, "cannot answer a fill", e);
        }
    }

    /** Whether the service's list shows (or is about to) for a field of the view. */
    boolean listShowing() {
        return listShown || (enteredAt >= 0 && SystemClock.uptimeMillis() - enteredAt < 1000);
    }

    private void stopListening(@NonNull AutofillManager manager) {
        if (callbackRegistered) {
            manager.unregisterCallback(callback);
            callbackRegistered = false;
        }
        boolean wasShown = listShown;
        listShown = false;
        enteredAt = -1;
        if (wasShown)
            view.autofillListHidden();
    }

    boolean isVisible(int virtualId) {
        Session current = session;
        if (current == null)
            return false;
        for (Field field : current.fields) {
            if (field.virtualId == virtualId)
                return true;
        }
        return false;
    }

    // ------------------------------------------------------------------ helpers

    private @Nullable AutofillManager manager() {
        return view.getContext().getSystemService(AutofillManager.class);
    }

    private static float[] rectOf(@Nullable JSONArray array) {
        float[] rect = new float[4];
        for (int i = 0; array != null && i < 4 && i < array.length(); i++)
            rect[i] = (float)array.optDouble(i, 0);
        return rect;
    }

    // The field in the view's pixels. A field of a frame other than the top one is moved by the place of the frame that
    // has the focus in the top one, when the top one told it (frames within frames are placed as if in that one).
    private Rect viewRect(@NonNull Field field) {
        float density = view.wpeToplevel != null ? view.wpeToplevel.getScale()
                                                 : view.getResources().getDisplayMetrics().density;
        Session current = session;
        float x = field.rect[0], y = field.rect[1], width = field.rect[2], height = field.rect[3];
        if (current != null && !current.top) {
            x = frameOffset[0] + x * topScale;
            y = frameOffset[1] + y * topScale;
            width *= topScale;
            height *= topScale;
        }
        return new Rect(Math.round(x * density), Math.round(y * density), Math.round((x + width) * density),
                        Math.round((y + height) * density));
    }

    private Rect screenRect(@NonNull Field field) {
        Rect rect = viewRect(field);
        int[] location = new int[2];
        view.getLocationOnScreen(location);
        rect.offset(location[0], location[1]);
        return rect;
    }

    private static boolean hasToken(@NonNull String autocomplete, @NonNull String token) {
        for (String part : autocomplete.split("\\s+")) {
            if (part.equals(token))
                return true;
        }
        return false;
    }

    // The hints of a field: its autocomplete tokens, else its type, else a text field of a form with a password is the
    // user name.
    private static String[] hintsOf(@NonNull Field field, boolean formHasPassword) {
        String ac = field.autocomplete;
        if (hasToken(ac, "current-password"))
            return new String[] {View.AUTOFILL_HINT_PASSWORD};
        if (hasToken(ac, "new-password"))
            return new String[] {"newPassword"};
        if (hasToken(ac, "one-time-code"))
            return new String[] {"smsOTPCode"};
        if (hasToken(ac, "username"))
            return new String[] {View.AUTOFILL_HINT_USERNAME};
        if (hasToken(ac, "email"))
            return new String[] {View.AUTOFILL_HINT_EMAIL_ADDRESS, View.AUTOFILL_HINT_USERNAME};
        if (hasToken(ac, "tel"))
            return new String[] {View.AUTOFILL_HINT_PHONE};
        switch (field.type) {
        case "password":
            return new String[] {View.AUTOFILL_HINT_PASSWORD};
        case "email":
            return formHasPassword ? new String[] {View.AUTOFILL_HINT_EMAIL_ADDRESS, View.AUTOFILL_HINT_USERNAME}
                                   : new String[] {View.AUTOFILL_HINT_EMAIL_ADDRESS};
        case "text":
        case "tel":
            return formHasPassword ? new String[] {View.AUTOFILL_HINT_USERNAME} : new String[0];
        default:
            return new String[0];
        }
    }

    private static int inputTypeOf(@NonNull Field field) {
        switch (field.type) {
        case "password":
            return InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_WEB_PASSWORD;
        case "email":
            return InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_WEB_EMAIL_ADDRESS;
        case "tel":
            return InputType.TYPE_CLASS_PHONE;
        case "number":
            return InputType.TYPE_CLASS_NUMBER;
        default:
            return InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_WEB_EDIT_TEXT;
        }
    }
}
