package io.github.kgoel9899.feather;

import android.graphics.Bitmap;
import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.util.List;

/** The new tab page. The app draws it, so an empty tab needs no web page and no engine. */
final class Home extends ScrollView {
    private final BrowserActivity a;
    private final LinearLayout tiles;

    Home(BrowserActivity a) {
        super(a);
        this.a = a;
        setFillViewport(true);
        setBackgroundColor(a.getColor(R.color.bg));
        LinearLayout c = Ui.column(a);
        c.setGravity(Gravity.CENTER_HORIZONTAL);
        c.setPadding(Ui.dp(a, 20), Ui.dp(a, 72), Ui.dp(a, 20), Ui.dp(a, 24));
        LinearLayout name = Ui.row(a);
        ImageView leaf = new ImageView(a);
        leaf.setImageResource(R.drawable.ic_leaf);
        name.addView(leaf, Ui.lin(Ui.dp(a, 40), Ui.dp(a, 40), 0));
        TextView t = Ui.text(a, a.app.incognito ? "Incognito" : "Feather", 30, R.color.text);
        t.setTypeface(Ui.bold());
        t.setPadding(Ui.dp(a, 10), 0, 0, 0);
        name.addView(t);
        c.addView(name, Ui.lin(Ui.WRAP, Ui.WRAP, 0));
        LinearLayout box = Ui.row(a);
        box.setBackground(Ui.press(a, R.color.side, 27));
        box.setOnClickListener(v -> a.editAddress());
        box.addView(Ui.icon(a, R.drawable.ic_search, R.color.dim), Ui.lin(Ui.dp(a, 54), Ui.dp(a, 54), 0));
        box.addView(Ui.line(a, "Search " + Settings.ENGINES[a.app.set.engine][0] + " or type an address", 15.5f, R.color.dim), Ui.lin(0, Ui.WRAP, 1));
        LinearLayout.LayoutParams p = Ui.lin(Ui.FILL, Ui.WRAP, 0);
        p.topMargin = Ui.dp(a, 30);
        p.bottomMargin = Ui.dp(a, 26);
        c.addView(box, p);
        tiles = Ui.column(a);
        c.addView(tiles, Ui.lin(Ui.FILL, Ui.WRAP, 0));
        if (a.app.incognito) {
            TextView i = Ui.text(a, "Pages you open here aren't added to your history, and cookies and site data are deleted when you close the last incognito tab. "
                + "Downloads and bookmarks stay. Websites, your employer or your internet provider may still see what you visit.", 14.5f, R.color.dim);
            i.setLineSpacing(0, 1.25f);
            c.addView(i);
        }
        addView(c);
        fill();
    }

    /** The eight sites visited most. */
    void fill() {
        tiles.removeAllViews();
        if (a.app.incognito) return;
        List<History.Visit> top = a.app.history.top(8);
        LinearLayout row = null;
        for (int i = 0; i < (top.size() + 3) / 4 * 4; i++) {
            if (i % 4 == 0) tiles.addView(row = Ui.row(a), Ui.lin(Ui.FILL, Ui.WRAP, 0));
            row.addView(i < top.size() ? tile(top.get(i)) : new View(a), Ui.lin(0, i < top.size() ? Ui.WRAP : 1, 1));
        }
    }
    private View tile(History.Visit v) {
        LinearLayout c = Ui.column(a);
        c.setGravity(Gravity.CENTER_HORIZONTAL);
        c.setPadding(Ui.dp(a, 4), Ui.dp(a, 10), Ui.dp(a, 4), Ui.dp(a, 10));
        c.setBackground(Ui.press(a, 0, 12));
        String h = Address.host(v.url), s = h.startsWith("www.") ? h.substring(4) : h;
        c.addView(badge(a, h, 48), Ui.lin(Ui.dp(a, 48), Ui.dp(a, 48), 0));
        TextView t = Ui.line(a, s, 12.5f, R.color.text);
        t.setGravity(Gravity.CENTER);
        t.setPadding(0, Ui.dp(a, 7), 0, 0);
        c.addView(t, Ui.lin(Ui.FILL, Ui.WRAP, 0));
        c.setContentDescription(v.title.isEmpty() ? s : v.title);
        c.setOnClickListener(x -> a.go(v.url, false));
        c.setOnLongClickListener(x -> {
            new android.app.AlertDialog.Builder(a).setTitle(s).setItems(new String[] {"Open in incognito", "Remove from history"}, (d, i) -> {
                if (i == 0) { a.incognito(v.url); return; }
                for (History.Visit y : new java.util.ArrayList<>(a.app.history.all())) if (Address.host(y.url).equals(h)) a.app.history.remove(y.url);
                fill();
            }).show();
            return true;
        });
        return c;
    }

    /** A site's own icon in a circle, or its first letter until it's known. */
    static View badge(BrowserActivity a, String host, int size) {
        FrameLayout f = new FrameLayout(a);
        f.setBackground(Ui.shape(a, R.color.side, size / 2f));
        Bitmap b = a.icons.get(host);
        if (b != null) {
            ImageView i = new ImageView(a);
            i.setImageBitmap(b);
            f.addView(i, Ui.frame(Ui.dp(a, size / 2f), Ui.dp(a, size / 2f), Gravity.CENTER));
        } else {
            String s = host.startsWith("www.") ? host.substring(4) : host;
            TextView t = Ui.text(a, s.isEmpty() ? "?" : s.substring(0, 1).toUpperCase(java.util.Locale.ROOT), size / 2.6f, R.color.accent);
            t.setTypeface(Ui.bold());
            f.addView(t, Ui.frame(Ui.WRAP, Ui.WRAP, Gravity.CENTER));
        }
        return f;
    }
}
