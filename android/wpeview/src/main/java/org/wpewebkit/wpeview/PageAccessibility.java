/**
 * Copyright (C) 2026 air/OS contributors.
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

package org.wpewebkit.wpeview;

import android.graphics.Rect;
import android.os.Bundle;
import android.util.Log;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewParent;
import android.view.accessibility.AccessibilityEvent;
import android.view.accessibility.AccessibilityManager;
import android.view.accessibility.AccessibilityNodeInfo;
import android.view.accessibility.AccessibilityNodeInfo.AccessibilityAction;
import android.view.accessibility.AccessibilityNodeProvider;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;
import org.wpewebkit.wpe.WebKitWebView;

import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/**
 * What Android's screen readers (TalkBack, Switch Access, Voice Access) see of the page (summit#315): the page's
 * accessibility tree, which Summit's engine gives as air/OS's screen reader gets it (WebPageAccessibilityHaiku.cpp:
 * JSON, node updates, live regions, actions), as virtual views of the view that shows the page. Nothing is asked of
 * the page until a screen reader asks for the view's nodes, and the page stops keeping its tree when accessibility
 * is turned off.
 */
final class PageAccessibility extends AccessibilityNodeProvider
    implements WebKitWebView.AccessibilityListener, AccessibilityManager.AccessibilityStateChangeListener {
    private static final String LOGTAG = "WPEAccessibility";

    // air/OS's states and actions (the engine sends its B_ACCESSIBLE_* bits).
    private static final long STATE_FOCUSABLE = 1L << 0, STATE_FOCUSED = 1L << 1, STATE_DISABLED = 1L << 2,
                              STATE_CHECKABLE = 1L << 3, STATE_CHECKED = 1L << 4, STATE_PRESSED = 1L << 6,
                              STATE_SELECTED = 1L << 8, STATE_EXPANDED = 1L << 11, STATE_EDITABLE = 1L << 12,
                              STATE_PROTECTED = 1L << 15, STATE_OFFSCREEN = 1L << 17, STATE_INVALID = 1L << 22;
    private static final int ACTION_PRESS = 1, ACTION_FOCUS = 1 << 1, ACTION_INCREMENT = 1 << 2,
                             ACTION_DECREMENT = 1 << 3, ACTION_SELECT = 1 << 4, ACTION_EXPAND = 1 << 5,
                             ACTION_COLLAPSE = 1 << 6, ACTION_SCROLL_TO = 1 << 8;

    // The page as the view gives it: its engine view (null while the view shows none) and its scale (physical pixels
    // per logical pixel of the page).
    interface Host {
        @Nullable WebKitWebView webView();
        float scale();
    }

    private static final class Node {
        long id;
        long parent;
        String role = "";
        String name = "";
        String description = "";
        String value = "";
        @Nullable double[] range;
        long states;
        int actions;
        int level;
        final Rect frame = new Rect();
        long[] children = new long[0];
        @Nullable int[] selection;
    }

    private final View view;
    private final Host host;
    private final AccessibilityManager manager;

    // The tree as the page last sent it, by node.
    private final Map<Long, Node> nodes = new HashMap<>();
    private long root = 0;
    private long inputFocus = 0;
    // Android's virtual view ids are ints: each node of the page keeps one while the view lives.
    private final Map<Long, Integer> virtualIds = new HashMap<>();
    private final Map<Integer, Long> nodeIds = new HashMap<>();
    private int nextVirtualId = 1;
    private int accessibilityFocus = View.NO_ID;
    private int hovered = View.NO_ID;

    // Listening: a screen reader asked for the view's nodes. The page is asked for one tree at a time; a change
    // that comes meanwhile asks again once it is here.
    private boolean listening;
    @Nullable private WebKitWebView listenedView;
    private boolean treePending;
    private boolean treeWanted;

    PageAccessibility(@NonNull View view, @NonNull Host host) {
        this.view = view;
        this.host = host;
        this.manager = view.getContext().getSystemService(AccessibilityManager.class);
        manager.addAccessibilityStateChangeListener(this);
    }

    // The framework asks for the provider only while an accessibility service is on.
    void start() {
        if (listening || !manager.isEnabled())
            return;
        listening = true;
        pageChanged();
    }

    private void stop() {
        if (!listening)
            return;
        listening = false;
        if (listenedView != null) {
            listenedView.setAccessibilityListener(null);
            listenedView.requestAccessibilityTree(false);
            listenedView = null;
        }
        clear();
    }

    void destroy() {
        stop();
        manager.removeAccessibilityStateChangeListener(this);
    }

    @Override
    public void onAccessibilityStateChanged(boolean enabled) {
        if (!enabled)
            stop();
    }

    // Another page joined the view, or the page loads another document (which may be in another web process,
    // that does not know a screen reader listens).
    void pageChanged() {
        if (!listening)
            return;
        WebKitWebView webView = host.webView();
        if (webView != listenedView) {
            if (listenedView != null)
                listenedView.setAccessibilityListener(null);
            listenedView = webView;
            clear();
            sendContentChanged(View.NO_ID, AccessibilityEvent.CONTENT_CHANGE_TYPE_SUBTREE);
        }
        if (webView == null)
            return;
        webView.setAccessibilityListener(this);
        treePending = false;
        requestTree();
    }

    private void requestTree() {
        if (listenedView == null)
            return;
        if (treePending) {
            treeWanted = true;
            return;
        }
        treePending = listenedView.requestAccessibilityTree(true);
    }

    private void clear() {
        nodes.clear();
        root = 0;
        inputFocus = 0;
        accessibilityFocus = View.NO_ID;
        hovered = View.NO_ID;
        treePending = false;
        treeWanted = false;
    }

    // WebKitWebView.AccessibilityListener

    @Override
    public void onAccessibilityTree(@NonNull String json) {
        treePending = false;
        if (!listening)
            return;
        if (treeWanted) {
            treeWanted = false;
            requestTree();
        }
        if (json.isEmpty())
            return;
        try {
            JSONObject tree = new JSONObject(json);
            JSONArray list = tree.getJSONArray("nodes");
            Map<Long, Node> fresh = new HashMap<>();
            long firstRoot = 0;
            for (int i = 0; i < list.length(); i++) {
                Node node = parseNode(list.getJSONObject(i), null);
                fresh.put(node.id, node);
                if (i == 0)
                    firstRoot = node.id;
            }
            nodes.clear();
            nodes.putAll(fresh);
            root = firstRoot;
            inputFocus = (long)tree.optDouble("focus", 0);
        } catch (JSONException e) {
            Log.w(LOGTAG, "Unreadable accessibility tree: " + e.getMessage());
            return;
        }
        // The node that has the screen reader's focus may be gone.
        if (accessibilityFocus != View.NO_ID && !nodes.containsKey(nodeIds.get(accessibilityFocus)))
            accessibilityFocus = View.NO_ID;
        sendContentChanged(View.NO_ID, AccessibilityEvent.CONTENT_CHANGE_TYPE_SUBTREE);
        // adb shell setprop log.tag.WPEAccessibility DEBUG: what screen readers get.
        if (Log.isLoggable(LOGTAG, Log.DEBUG)) {
            Log.d(LOGTAG, "tree: " + nodes.size() + " nodes, root " + root + ", focus " + inputFocus);
            for (Node node : nodes.values()) {
                AccessibilityNodeInfo info = createAccessibilityNodeInfo(virtualIdOf(node.id));
                if (info == null || (info.getText() == null && info.getContentDescription() == null))
                    continue;
                Rect bounds = new Rect();
                info.getBoundsInScreen(bounds);
                Log.d(LOGTAG, "  " + node.role + " " + info.getClassName() + " text=" + info.getText() + " desc="
                                  + info.getContentDescription() + " " + bounds.toShortString() + " visible="
                                  + info.isVisibleToUser() + (info.isClickable() ? " clickable" : "")
                                  + (info.isCheckable() ? " checked=" + info.isChecked() : ""));
            }
        }
    }

    @Override
    public void onAccessibilityChanged(long focusedNode, @NonNull String announcement, boolean assertive,
                                       @NonNull String changedNodes, boolean treeChanged) {
        if (!listening)
            return;
        if (!changedNodes.isEmpty()) {
            try {
                JSONArray list = new JSONObject(changedNodes).getJSONArray("nodes");
                for (int i = 0; i < list.length(); i++) {
                    JSONObject object = list.getJSONObject(i);
                    Node old = nodes.get((long)object.optDouble("id", 0));
                    if (old == null)
                        continue;
                    // Updates come without their place in the tree.
                    Node node = parseNode(object, old);
                    nodes.put(node.id, node);
                    sendContentChanged(virtualIdOf(node.id), AccessibilityEvent.CONTENT_CHANGE_TYPE_UNDEFINED);
                }
            } catch (JSONException e) {
                Log.w(LOGTAG, "Unreadable accessibility changes: " + e.getMessage());
            }
        }
        if (focusedNode != 0 && nodes.containsKey(focusedNode)) {
            inputFocus = focusedNode;
            sendEvent(virtualIdOf(focusedNode), AccessibilityEvent.TYPE_VIEW_FOCUSED);
        }
        if (!announcement.isEmpty()) {
            if (Log.isLoggable(LOGTAG, Log.DEBUG))
                Log.d(LOGTAG, "announce" + (assertive ? " (assertive): " : ": ") + announcement);
            announce(announcement);
        }
        if (treeChanged)
            requestTree();
    }

    @SuppressWarnings("deprecation")
    private void announce(@NonNull String text) {
        // What a live region says, as Chrome passes it on.
        view.announceForAccessibility(text);
    }

    private static Node parseNode(@NonNull JSONObject object, @Nullable Node old) throws JSONException {
        Node node = new Node();
        node.id = (long)object.getDouble("id");
        node.parent = old != null ? old.parent : (long)object.optDouble("parent", 0);
        node.role = object.optString("role", "");
        node.name = object.optString("name", "");
        node.description = object.optString("description", "");
        node.value = object.optString("value", "");
        JSONArray range = object.optJSONArray("range");
        if (range != null && range.length() == 3)
            node.range = new double[] {range.getDouble(0), range.getDouble(1), range.getDouble(2)};
        node.states = (long)object.optDouble("states", 0);
        node.actions = object.optInt("actions", 0);
        node.level = object.optInt("level", 0);
        JSONArray frame = object.optJSONArray("frame");
        if (frame != null && frame.length() == 4)
            node.frame.set(frame.getInt(0), frame.getInt(1), frame.getInt(0) + frame.getInt(2),
                           frame.getInt(1) + frame.getInt(3));
        JSONArray children = object.optJSONArray("children");
        if (children != null) {
            node.children = new long[children.length()];
            for (int i = 0; i < children.length(); i++)
                node.children[i] = (long)children.getDouble(i);
        } else if (old != null) {
            node.children = old.children;
        }
        JSONArray selection = object.optJSONArray("selection");
        if (selection != null && selection.length() == 2)
            node.selection = new int[] {selection.getInt(0), selection.getInt(1)};
        return node;
    }

    private int virtualIdOf(long node) {
        Integer id = virtualIds.get(node);
        if (id == null) {
            id = nextVirtualId++;
            virtualIds.put(node, id);
            nodeIds.put(id, node);
        }
        return id;
    }

    @Nullable
    private Node nodeOf(int virtualId) {
        Long id = nodeIds.get(virtualId);
        return id != null ? nodes.get(id) : null;
    }

    // The node's bounds on the screen, in physical pixels.
    private Rect screenBounds(@NonNull Node node) {
        float scale = host.scale();
        int[] location = new int[2];
        view.getLocationOnScreen(location);
        return new Rect(location[0] + Math.round(node.frame.left * scale),
                        location[1] + Math.round(node.frame.top * scale),
                        location[0] + Math.round(node.frame.right * scale),
                        location[1] + Math.round(node.frame.bottom * scale));
    }

    // AccessibilityNodeProvider

    @Override
    @Nullable
    public AccessibilityNodeInfo createAccessibilityNodeInfo(int virtualViewId) {
        if (virtualViewId == HOST_VIEW_ID) {
            AccessibilityNodeInfo info = new AccessibilityNodeInfo(view);
            view.onInitializeAccessibilityNodeInfo(info);
            if (root != 0 && nodes.containsKey(root))
                info.addChild(view, virtualIdOf(root));
            return info;
        }
        Node node = nodeOf(virtualViewId);
        if (node == null)
            return null;
        AccessibilityNodeInfo info = new AccessibilityNodeInfo(view, virtualViewId);
        info.setPackageName(view.getContext().getPackageName());
        if (node.parent != 0 && nodes.containsKey(node.parent))
            info.setParent(view, virtualIdOf(node.parent));
        else
            info.setParent(view);
        for (long child : node.children) {
            if (nodes.containsKey(child))
                info.addChild(view, virtualIdOf(child));
        }

        Rect bounds = screenBounds(node);
        info.setBoundsInScreen(bounds);
        Rect visible = new Rect();
        boolean shown = view.getGlobalVisibleRect(visible) && Rect.intersects(visible, bounds);
        info.setVisibleToUser(shown && (node.states & STATE_OFFSCREEN) == 0);

        describe(info, node);
        info.setEnabled((node.states & STATE_DISABLED) == 0);
        info.setFocusable((node.states & STATE_FOCUSABLE) != 0);
        info.setFocused((node.states & STATE_FOCUSED) != 0);
        info.setSelected((node.states & STATE_SELECTED) != 0);
        if ((node.states & STATE_CHECKABLE) != 0) {
            info.setCheckable(true);
            info.setChecked((node.states & (STATE_CHECKED | STATE_PRESSED)) != 0);
        }
        if ((node.states & STATE_EDITABLE) != 0)
            info.setEditable(true);
        if ((node.states & STATE_PROTECTED) != 0)
            info.setPassword(true);
        if ((node.states & STATE_INVALID) != 0)
            info.setContentInvalid(true);
        if (node.selection != null)
            info.setTextSelection(node.selection[0], node.selection[1]);
        info.setHeading(node.role.equals("Heading"));
        if (node.range != null)
            info.setRangeInfo(AccessibilityNodeInfo.RangeInfo.obtain(AccessibilityNodeInfo.RangeInfo.RANGE_TYPE_FLOAT,
                                                                     (float)node.range[1], (float)node.range[2],
                                                                     (float)node.range[0]));
        info.setImportantForAccessibility(true);

        info.setAccessibilityFocused(virtualViewId == accessibilityFocus);
        info.addAction(virtualViewId == accessibilityFocus ? AccessibilityAction.ACTION_CLEAR_ACCESSIBILITY_FOCUS
                                                           : AccessibilityAction.ACTION_ACCESSIBILITY_FOCUS);
        if ((node.actions & ACTION_PRESS) != 0) {
            info.setClickable(true);
            info.addAction(AccessibilityAction.ACTION_CLICK);
        }
        if ((node.actions & ACTION_FOCUS) != 0)
            info.addAction((node.states & STATE_FOCUSED) != 0 ? AccessibilityAction.ACTION_CLEAR_FOCUS
                                                               : AccessibilityAction.ACTION_FOCUS);
        if ((node.actions & ACTION_INCREMENT) != 0) {
            info.setScrollable(true);
            info.addAction(AccessibilityAction.ACTION_SCROLL_FORWARD);
        }
        if ((node.actions & ACTION_DECREMENT) != 0)
            info.addAction(AccessibilityAction.ACTION_SCROLL_BACKWARD);
        if ((node.actions & ACTION_EXPAND) != 0)
            info.addAction((node.states & STATE_EXPANDED) != 0 ? AccessibilityAction.ACTION_COLLAPSE
                                                                : AccessibilityAction.ACTION_EXPAND);
        if ((node.actions & ACTION_SELECT) != 0 && (node.states & STATE_SELECTED) == 0)
            info.addAction(AccessibilityAction.ACTION_SELECT);
        info.addAction(AccessibilityAction.ACTION_SHOW_ON_SCREEN);
        return info;
    }

    // The widget class Android's screen readers know the node's role by, and its text.
    private static void describe(@NonNull AccessibilityNodeInfo info, @NonNull Node node) {
        String className = "android.view.View";
        CharSequence text = null;
        CharSequence description = null;
        switch (node.role) {
        case "StaticText":
            className = "android.widget.TextView";
            text = node.name;
            break;
        case "Button":
        case "PopUpButton":
        case "ToggleButton":
            className = node.role.equals("PopUpButton") ? "android.widget.Spinner" : "android.widget.Button";
            text = node.name;
            break;
        case "Link":
        case "WebCoreLink":
            className = "android.widget.TextView";
            text = node.name;
            break;
        case "Checkbox":
        case "MenuItemCheckbox":
            className = "android.widget.CheckBox";
            text = node.name;
            break;
        case "Switch":
            className = "android.widget.Switch";
            text = node.name;
            break;
        case "RadioButton":
        case "MenuItemRadio":
            className = "android.widget.RadioButton";
            text = node.name;
            break;
        case "TextField":
        case "TextArea":
        case "SearchField":
        case "ComboBox":
            className = "android.widget.EditText";
            text = node.value;
            info.setHintText(node.name);
            info.setMultiLine(node.role.equals("TextArea"));
            break;
        case "Image":
        case "Img":
            className = "android.widget.Image";
            description = node.name;
            break;
        case "Slider":
            className = "android.widget.SeekBar";
            description = node.name;
            break;
        case "ProgressIndicator":
        case "Meter":
            className = "android.widget.ProgressBar";
            description = node.name;
            break;
        case "List":
        case "ListBox":
        case "Tree":
            className = "android.widget.ListView";
            description = node.name;
            break;
        case "Grid":
        case "Table":
            className = "android.widget.GridView";
            description = node.name;
            break;
        case "TabList":
            className = "android.widget.TabWidget";
            description = node.name;
            break;
        case "WebArea":
            className = "android.webkit.WebView";
            description = node.name;
            break;
        default:
            // A heading, a cell, a list item, a tab, a menu item, a landmark: what it is called, if anything.
            if (!node.name.isEmpty())
                text = node.name;
            break;
        }
        info.setClassName(className);
        if (text != null && text.length() > 0)
            info.setText(text);
        if (description != null && description.length() > 0)
            info.setContentDescription(description);
        // A slider or progress bar says its value (aria-valuetext); a text field's value is its text.
        if (!node.value.isEmpty() && !className.equals("android.widget.EditText"))
            info.setStateDescription(node.value);
        if (!node.description.isEmpty())
            info.setTooltipText(node.description);
    }

    @Override
    public boolean performAction(int virtualViewId, int action, @Nullable Bundle arguments) {
        if (virtualViewId == HOST_VIEW_ID)
            return view.performAccessibilityAction(action, arguments);
        Node node = nodeOf(virtualViewId);
        WebKitWebView webView = listenedView;
        if (node == null || webView == null)
            return false;
        if (Log.isLoggable(LOGTAG, Log.DEBUG))
            Log.d(LOGTAG, "action " + action + " on " + node.role + " '" + node.name + "'");
        switch (action) {
        case AccessibilityNodeInfo.ACTION_ACCESSIBILITY_FOCUS:
            if (accessibilityFocus == virtualViewId)
                return false;
            if (accessibilityFocus != View.NO_ID)
                sendEvent(accessibilityFocus, AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUS_CLEARED);
            accessibilityFocus = virtualViewId;
            view.invalidate();
            // What the screen reader reads is brought onto the screen, as Chrome does.
            if ((node.states & STATE_OFFSCREEN) != 0)
                webView.performAccessibilityAction(node.id, ACTION_SCROLL_TO);
            sendEvent(virtualViewId, AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUSED);
            return true;
        case AccessibilityNodeInfo.ACTION_CLEAR_ACCESSIBILITY_FOCUS:
            if (accessibilityFocus != virtualViewId)
                return false;
            accessibilityFocus = View.NO_ID;
            view.invalidate();
            sendEvent(virtualViewId, AccessibilityEvent.TYPE_VIEW_ACCESSIBILITY_FOCUS_CLEARED);
            return true;
        case AccessibilityNodeInfo.ACTION_CLICK:
            webView.performAccessibilityAction(node.id, ACTION_PRESS);
            sendEvent(virtualViewId, AccessibilityEvent.TYPE_VIEW_CLICKED);
            return true;
        case AccessibilityNodeInfo.ACTION_FOCUS:
            view.requestFocus();
            webView.performAccessibilityAction(node.id, ACTION_FOCUS);
            return true;
        case AccessibilityNodeInfo.ACTION_SCROLL_FORWARD:
            if ((node.actions & ACTION_INCREMENT) == 0)
                return false;
            webView.performAccessibilityAction(node.id, ACTION_INCREMENT);
            return true;
        case AccessibilityNodeInfo.ACTION_SCROLL_BACKWARD:
            if ((node.actions & ACTION_DECREMENT) == 0)
                return false;
            webView.performAccessibilityAction(node.id, ACTION_DECREMENT);
            return true;
        case AccessibilityNodeInfo.ACTION_EXPAND:
            webView.performAccessibilityAction(node.id, ACTION_EXPAND);
            return true;
        case AccessibilityNodeInfo.ACTION_COLLAPSE:
            webView.performAccessibilityAction(node.id, ACTION_COLLAPSE);
            return true;
        case AccessibilityNodeInfo.ACTION_SELECT:
            webView.performAccessibilityAction(node.id, ACTION_SELECT);
            return true;
        default:
            if (action == android.R.id.accessibilityActionShowOnScreen) {
                webView.performAccessibilityAction(node.id, ACTION_SCROLL_TO);
                return true;
            }
            return false;
        }
    }

    @Override
    @Nullable
    public AccessibilityNodeInfo findFocus(int focus) {
        if (focus == AccessibilityNodeInfo.FOCUS_ACCESSIBILITY)
            return accessibilityFocus != View.NO_ID ? createAccessibilityNodeInfo(accessibilityFocus) : null;
        if (focus == AccessibilityNodeInfo.FOCUS_INPUT && inputFocus != 0 && nodes.containsKey(inputFocus))
            return createAccessibilityNodeInfo(virtualIdOf(inputFocus));
        return null;
    }

    @Override
    @Nullable
    public List<AccessibilityNodeInfo> findAccessibilityNodeInfosByText(@NonNull String text, int virtualViewId) {
        List<AccessibilityNodeInfo> found = new ArrayList<>();
        String wanted = text.toLowerCase();
        for (Node node : nodes.values()) {
            if (node.name.toLowerCase().contains(wanted) || node.value.toLowerCase().contains(wanted)) {
                AccessibilityNodeInfo info = createAccessibilityNodeInfo(virtualIdOf(node.id));
                if (info != null)
                    found.add(info);
            }
        }
        return found;
    }

    // Touch exploration: the node under the finger gets the screen reader's attention (the deepest one that says
    // something or does something), as ExploreByTouchHelper does for virtual views.
    boolean dispatchHoverEvent(@NonNull MotionEvent event) {
        if (!listening || !manager.isEnabled() || !manager.isTouchExplorationEnabled() || root == 0)
            return false;
        switch (event.getAction()) {
        case MotionEvent.ACTION_HOVER_ENTER:
        case MotionEvent.ACTION_HOVER_MOVE: {
            float scale = host.scale();
            Node found = nodeAt(root, event.getX() / scale, event.getY() / scale, 0);
            updateHovered(found != null ? virtualIdOf(found.id) : View.NO_ID);
            return found != null;
        }
        case MotionEvent.ACTION_HOVER_EXIT:
            updateHovered(View.NO_ID);
            return true;
        default:
            return false;
        }
    }

    @Nullable
    private Node nodeAt(long id, float x, float y, int depth) {
        Node node = nodes.get(id);
        if (node == null || depth > 200)
            return null;
        // Children are tried last first: what is drawn on top.
        for (int i = node.children.length - 1; i >= 0; i--) {
            Node child = nodes.get(node.children[i]);
            if (child == null)
                continue;
            Node found = nodeAt(child.id, x, y, depth + 1);
            if (found != null)
                return found;
        }
        boolean inside = node.frame.contains(Math.round(x), Math.round(y));
        boolean speaks = !node.name.isEmpty() || !node.value.isEmpty() || node.actions != ACTION_SCROLL_TO;
        return inside && speaks && id != root ? node : null;
    }

    private void updateHovered(int virtualId) {
        if (virtualId == hovered)
            return;
        int previous = hovered;
        hovered = virtualId;
        if (virtualId != View.NO_ID)
            sendEvent(virtualId, AccessibilityEvent.TYPE_VIEW_HOVER_ENTER);
        if (previous != View.NO_ID)
            sendEvent(previous, AccessibilityEvent.TYPE_VIEW_HOVER_EXIT);
    }

    private void sendEvent(int virtualId, int type) {
        ViewParent parent = view.getParent();
        if (parent == null || !manager.isEnabled())
            return;
        AccessibilityEvent event = new AccessibilityEvent(type);
        event.setPackageName(view.getContext().getPackageName());
        event.setSource(view, virtualId);
        Node node = virtualId != View.NO_ID ? nodeOf(virtualId) : null;
        if (node != null) {
            AccessibilityNodeInfo info = createAccessibilityNodeInfo(virtualId);
            if (info != null) {
                event.setClassName(info.getClassName());
                if (info.getText() != null)
                    event.getText().add(info.getText());
                event.setContentDescription(info.getContentDescription());
                event.setEnabled(info.isEnabled());
                event.setChecked(info.isChecked());
                event.setPassword(info.isPassword());
            }
        }
        parent.requestSendAccessibilityEvent(view, event);
    }

    private void sendContentChanged(int virtualId, int changeType) {
        ViewParent parent = view.getParent();
        if (parent == null || !manager.isEnabled())
            return;
        AccessibilityEvent event = new AccessibilityEvent(AccessibilityEvent.TYPE_WINDOW_CONTENT_CHANGED);
        event.setPackageName(view.getContext().getPackageName());
        event.setSource(view, virtualId);
        event.setContentChangeTypes(changeType);
        parent.requestSendAccessibilityEvent(view, event);
    }
}
