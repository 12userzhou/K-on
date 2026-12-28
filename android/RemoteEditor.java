package org.qingyin.player;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.text.InputFilter;
import android.text.InputType;
import android.view.KeyEvent;
import android.view.View;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;

// Some TV firmwares do not connect the Qt input view to the installed IME.
// Keep an explicit D-pad keyboard available even on boxes without a usable IME.
public final class RemoteEditor {
    private static native void finish(long request, String value);
    private static AlertDialog current;
    private static long activeId;
    private final Activity activity;
    private final EditText input;
    private final LinearLayout board;
    private final InputMethodManager ime;
    private final boolean digits;
    private final boolean multi;

    public static void open(Context context, long request, String hint, String value, int mode, int limit) {
        if (!(context instanceof Activity)) { finish(request, null); return; }
        Activity activity = (Activity)context;
        activity.runOnUiThread(() -> {
            if (activity.isFinishing() || activity.isDestroyed()) { finish(request, null); return; }
            if (current != null) current.dismiss();
            new RemoteEditor(activity, request, hint, value, mode, limit);
        });
    }

    public static void close(long request) {
        new android.os.Handler(android.os.Looper.getMainLooper()).post(() -> {
            if (current != null && activeId == request) current.dismiss();
        });
    }

    private RemoteEditor(Activity a, long request, String hint, String text, int mode, int limit) {
        activity = a;
        ime = a.getSystemService(InputMethodManager.class);
        digits = (mode & 1) != 0;
        multi = (mode & 2) != 0;
        boolean password = (mode & 4) != 0;
        boolean search = (mode & 8) != 0;
        ScrollView scroll = new ScrollView(a);
        LinearLayout root = new LinearLayout(a);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(18, 8, 18, 8);
        scroll.addView(root);
        input = new EditText(a);
        input.setId(View.generateViewId());
        input.setSingleLine(!multi);
        input.setMaxLines(multi ? 3 : 1);
        int type = digits ? InputType.TYPE_CLASS_NUMBER : InputType.TYPE_CLASS_TEXT |
                InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS | (multi ? InputType.TYPE_TEXT_FLAG_MULTI_LINE : 0);
        if (password) type |= digits ? InputType.TYPE_NUMBER_VARIATION_PASSWORD : InputType.TYPE_TEXT_VARIATION_PASSWORD;
        input.setInputType(type);
        input.setFilters(new InputFilter[]{new InputFilter.LengthFilter(limit)});
        input.setSaveEnabled(false);
        input.setImportantForAutofill(View.IMPORTANT_FOR_AUTOFILL_NO_EXCLUDE_DESCENDANTS);
        input.setImeOptions(EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING | EditorInfo.IME_FLAG_NO_EXTRACT_UI |
                            (search ? EditorInfo.IME_ACTION_SEARCH : EditorInfo.IME_ACTION_DONE));
        input.setHint(hint);
        input.setText(text);
        input.setSelection(input.length());
        root.addView(input);
        board = new LinearLayout(a);
        board.setOrientation(LinearLayout.VERTICAL);
        LinearLayout methods = row(root);
        Button keyboard = key(methods, "遥控键盘", v -> {
            input.setShowSoftInputOnFocus(false);
            if (ime != null) ime.hideSoftInputFromWindow(input.getWindowToken(), 0);
            board.setVisibility(View.VISIBLE);
            board.getChildAt(0).requestFocus();
        });
        key(methods, "系统输入法", v -> {
            board.setVisibility(View.GONE);
            input.setShowSoftInputOnFocus(true);
            input.requestFocus();
            showIme();
        });
        key(methods, "清空", v -> input.setText(""));
        root.addView(board);
        keys(false);
        board.setVisibility(View.GONE);
        AlertDialog dialog = new AlertDialog.Builder(a)
                .setView(scroll)
                .setNegativeButton("取消", null)
                .setPositiveButton(search ? "搜索" : "完成", (d, which) -> {
                    if (activeId == request && current == d) {
                        current = null;
                        finish(request, input.getText().toString());
                    }
                }).create();
        dialog.setOnDismissListener(d -> {
            input.setText("");
            if (current == d) {
                current = null;
                finish(request, null);
            }
        });
        input.setOnEditorActionListener((v, action, event) -> {
            if (action != EditorInfo.IME_ACTION_DONE && action != EditorInfo.IME_ACTION_SEARCH &&
                (multi || event == null || event.getKeyCode() != KeyEvent.KEYCODE_ENTER)) return false;
            if (event == null || event.getAction() == KeyEvent.ACTION_DOWN)
                dialog.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
            return true;
        });
        current = dialog;
        activeId = request;
        dialog.setOnShowListener(d -> {
            input.requestFocus();
            input.postDelayed(() -> {
                if (current == dialog && input.hasFocus()) showIme();
            }, 140);
        });
        dialog.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        if (!search) dialog.getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE);
        dialog.show();
        keyboard.setNextFocusUpId(input.getId());
    }

    private void showIme() {
        if (ime != null) ime.showSoftInput(input, InputMethodManager.SHOW_IMPLICIT);
    }

    private LinearLayout row(LinearLayout parent) {
        LinearLayout line = new LinearLayout(activity);
        parent.addView(line);
        return line;
    }

    private GradientDrawable keyBackground(int color, int edge) {
        float density = activity.getResources().getDisplayMetrics().density;
        GradientDrawable shape = new GradientDrawable();
        shape.setColor(color);
        shape.setCornerRadius(6 * density);
        shape.setStroke(Math.max(1, Math.round(density)), edge);
        return shape;
    }

    private Button key(LinearLayout line, String label, View.OnClickListener action) {
        Button b = new Button(activity);
        b.setAllCaps(false);
        b.setText(label);
        b.setMinWidth(0);
        b.setMinimumWidth(0);
        b.setPadding(0, 0, 0, 0);
        int[][] states = {{android.R.attr.state_pressed}, {android.R.attr.state_focused}, {}};
        StateListDrawable colors = new StateListDrawable();
        colors.addState(states[0], keyBackground(0xff053c37, 0xff053c37));
        colors.addState(states[1], keyBackground(0xff007a63, 0xff053c37));
        colors.addState(states[2], keyBackground(0xfff5faf8, 0xffafc6bf));
        b.setBackgroundTintList(null);
        b.setBackground(colors);
        b.setTextColor(new ColorStateList(states, new int[]{0xffffffff, 0xffffffff, 0xff142922}));
        b.setOnClickListener(action);
        float density = activity.getResources().getDisplayMetrics().density;
        int gap = Math.max(1, Math.round(3 * density));
        LinearLayout.LayoutParams cell = new LinearLayout.LayoutParams(0, Math.round(42 * density), 1);
        cell.setMargins(gap, gap, gap, gap);
        line.addView(b, cell);
        return b;
    }

    private void insert(String s) {
        int a = Math.max(0, input.getSelectionStart()), b = Math.max(0, input.getSelectionEnd());
        input.getText().replace(Math.min(a,b), Math.max(a,b), s);
    }

    private void keys(boolean upper) {
        board.removeAllViews();
        String letters = upper ? "ABCDEFGHIJKLMNOPQRSTUVWXYZ" : "abcdefghijklmnopqrstuvwxyz";
        String chars = "1234567890" + (digits ? "" : letters + ".-:/_?=&%#@+~,");
        LinearLayout line = null;
        for (int i = 0; i < chars.length(); ++i) {
            if (i % 10 == 0) line = row(board);
            String c = chars.substring(i, i + 1);
            key(line, c, v -> insert(c));
        }
        LinearLayout actions = row(board);
        if (!digits) {
            key(actions, upper ? "小写" : "大写", v -> { keys(!upper); board.getChildAt(0).requestFocus(); });
            key(actions, "空格", v -> insert(" "));
            if (multi) key(actions, "换行", v -> insert("\n"));
        }
        key(actions, "退格", v -> {
            input.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_DEL));
            input.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, KeyEvent.KEYCODE_DEL));
        });
        key(actions, "完成", v -> {
            if (current != null) current.getButton(AlertDialog.BUTTON_POSITIVE).performClick();
        });
    }
}
