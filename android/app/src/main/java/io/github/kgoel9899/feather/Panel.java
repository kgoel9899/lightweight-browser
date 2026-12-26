package io.github.kgoel9899.feather;

import android.view.View;
import android.widget.LinearLayout;
import android.widget.TextView;

/** A screen over the browser: a title with a back arrow, buttons on the right, and what's below. */
class Panel extends LinearLayout {
    final BrowserActivity a;
    final LinearLayout head;
    final TextView title;

    Panel(BrowserActivity a, String name) {
        super(a);
        this.a = a;
        setOrientation(VERTICAL);
        setBackgroundColor(a.getColor(R.color.bg));
        setClickable(true);
        head = Ui.row(a);
        head.setBackgroundColor(a.getColor(R.color.side));
        head.setPadding(Ui.dp(a, 4), 0, Ui.dp(a, 4), 0);
        head.addView(Ui.button(a, R.drawable.ic_back, "Close " + name.toLowerCase(java.util.Locale.ROOT), v -> { if (!back()) a.hide(this); }));
        title = Ui.line(a, name, 19, R.color.text);
        title.setTypeface(Ui.bold());
        title.setPadding(Ui.dp(a, 8), 0, 0, 0);
        title.setAccessibilityHeading(true);
        head.addView(title, Ui.lin(0, Ui.WRAP, 1));
        addView(head, Ui.lin(Ui.FILL, Ui.dp(a, 56), 0));
        addView(Ui.rule(a));
    }
    /** True when Back meant something inside the panel. */
    boolean back() { return false; }
    void body(View v) { addView(v, Ui.lin(Ui.FILL, 0, 1)); }
}
