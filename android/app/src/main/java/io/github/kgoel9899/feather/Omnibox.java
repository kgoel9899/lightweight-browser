package io.github.kgoel9899.feather;

import android.content.ClipDescription;
import android.content.ClipboardManager;
import android.text.InputType;
import android.view.View;
import android.view.ViewGroup;
import android.view.inputmethod.EditorInfo;
import android.widget.BaseAdapter;
import android.widget.EditText;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ListView;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import org.json.JSONArray;

/** The address bar while you type: open tabs, bookmarks, history and search suggestions below it. */
final class Omnibox extends LinearLayout {
    private static final class Item {
        final int icon; final String text, detail, url; final Tab tab;
        Item(int icon, String text, String detail, String url, Tab tab) { this.icon = icon; this.text = text; this.detail = detail; this.url = url; this.tab = tab; }
    }

    private final BrowserActivity a;
    private final EditText edit;
    private final View clear;
    private final List<Item> items = new ArrayList<>();
    private final List<String> web = new ArrayList<>();
    private String asked = "";
    private final Runnable ask = this::askWeb;

    Omnibox(BrowserActivity a, String url) {
        super(a);
        this.a = a;
        setOrientation(VERTICAL);
        setClickable(true);
        setBackgroundColor(a.getColor(R.color.bg));
        LinearLayout top = Ui.row(a);
        top.setBackgroundColor(a.getColor(R.color.side));
        top.setPadding(Ui.dp(a, 2), 0, Ui.dp(a, 10), 0);
        top.addView(Ui.button(a, R.drawable.ic_back, "Cancel", v -> a.hide(this)));
        LinearLayout pill = Ui.row(a);
        pill.setBackground(Ui.shape(a, R.color.pill, 22));
        pill.setPadding(Ui.dp(a, 16), 0, 0, 0);
        edit = a.field("Search or type an address", InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        edit.setImeOptions(edit.getImeOptions() | EditorInfo.IME_ACTION_GO);
        edit.setText(url);
        edit.setSelectAllOnFocus(true);
        edit.setPadding(0, 0, 0, 0);
        edit.setOnEditorActionListener((v, act, e) -> { enter(edit.getText().toString()); return true; }); // Go on the phone's keyboard
        // Enter on a real one. On-screen keyboards sometimes keep the press to themselves and pass on only the release;
        // left alone, that moves to the list below instead of opening the address.
        edit.setOnKeyListener((v, k, e) -> {
            if (k != android.view.KeyEvent.KEYCODE_ENTER && k != android.view.KeyEvent.KEYCODE_NUMPAD_ENTER) return false;
            if (e.getAction() == android.view.KeyEvent.ACTION_UP) enter(edit.getText().toString());
            return true;
        });
        pill.addView(edit, Ui.lin(0, Ui.dp(a, 44), 1));
        clear = Ui.button(a, R.drawable.ic_close, "Clear", v -> edit.setText(""));
        pill.addView(clear, Ui.lin(Ui.dp(a, 44), Ui.dp(a, 44), 0));
        top.addView(pill, Ui.lin(0, Ui.dp(a, 44), 1));
        addView(top, Ui.lin(Ui.FILL, Ui.dp(a, 56), 0));
        addView(Ui.rule(a));
        ListView l = new ListView(a);
        l.setDivider(null);
        l.setAdapter(list);
        l.setOnItemClickListener((p, v, i, id) -> pick(items.get(i)));
        addView(l, Ui.lin(Ui.FILL, 0, 1));
        edit.addTextChangedListener(new Typed(s -> typed(s, true)));
        typed(url, false);
        a.keyboard(edit, true);
    }
    @Override protected void onDetachedFromWindow() { super.onDetachedFromWindow(); a.main.removeCallbacks(ask); asked = null; }

    private void enter(String s) {
        s = s.trim();
        if (s.isEmpty()) return;
        String to = Address.fix(s);
        a.go(to.isEmpty() ? a.app.set.searchUrl(s) : to, true);
    }
    private void pick(Item i) {
        if (i.tab != null) { a.closePanels(); a.select(i.tab); } else a.go(i.url, true);
    }

    private void typed(String s, boolean changed) {
        clear.setVisibility(s.isEmpty() ? INVISIBLE : VISIBLE);
        if (changed) {
            a.main.removeCallbacks(ask);
            if (s.trim().isEmpty()) web.clear();
            // Never from incognito, and never an address with something private behind it.
            if (a.app.set.suggest && !a.app.incognito && !s.trim().isEmpty() && !(Address.looksLikeUrl(s) && (s.contains("/") || s.contains("?")))) a.main.postDelayed(ask, 120);
        }
        fill(changed ? s.trim() : "");
    }

    private void fill(String s) {
        items.clear();
        Set<String> seen = new HashSet<>();
        if (s.isEmpty()) {
            ClipDescription c = a.getSystemService(ClipboardManager.class).getPrimaryClipDescription();
            if (c != null && c.hasMimeType("text/*")) items.add(new Item(R.drawable.ic_share, "Paste and go", "From the clipboard", null, null));
            if (!a.app.incognito) for (History.Visit v : a.app.history.recent("").subList(0, Math.min(8, a.app.history.size()))) add(seen, R.drawable.ic_clock, v.title, v.url, null);
        } else {
            String fixed = Address.fix(s), search = Settings.ENGINES[a.app.set.engine][0] + " search", low = s.toLowerCase(java.util.Locale.ROOT);
            if (!fixed.isEmpty()) { items.add(new Item(R.drawable.ic_globe, Address.pretty(fixed), "Open this address", fixed, null)); seen.add(key(fixed)); }
            else items.add(new Item(R.drawable.ic_search, s, search, a.app.set.searchUrl(s), null));
            int n = 0;
            for (Tab t : a.tabs) if (n < 2 && t != a.front && !t.empty() && has(t.title, t.url, low)) { add(seen, R.drawable.ic_desktop, t.name(), t.url, t); n++; }
            n = 0;
            for (Bookmarks.Mark m : a.app.marks.links()) if (n < 3 && has(m.title, m.url, low)) { add(seen, R.drawable.ic_star, m.title, m.url, null); n++; }
            for (History.Visit v : a.app.history.search(s, 5)) add(seen, R.drawable.ic_clock, v.title, v.url, null);
            for (String w : web) if (!w.equalsIgnoreCase(s) && items.size() < 16) items.add(new Item(R.drawable.ic_search, w, null, a.app.set.searchUrl(w), null));
            if (!fixed.isEmpty()) items.add(new Item(R.drawable.ic_search, s, search, a.app.set.searchUrl(s), null));
        }
        list.notifyDataSetChanged();
    }
    private void add(Set<String> seen, int icon, String title, String url, Tab t) {
        if (!seen.add(key(url))) return;
        String p = Address.pretty(url);
        items.add(new Item(icon, title.isEmpty() ? p : title, t != null ? "Switch to this tab" : p, url, t));
    }
    private static String key(String url) { return Address.pretty(url).toLowerCase(java.util.Locale.ROOT); }
    private static boolean has(String title, String url, String low) { return title.toLowerCase(java.util.Locale.ROOT).contains(low) || key(url).contains(low); }

    private void askWeb() {
        String q = edit.getText().toString().trim();
        if (q.isEmpty() || asked == null) return;
        asked = q;
        a.app.io.execute(() -> {
            List<String> r = new ArrayList<>();
            try {
                HttpURLConnection c = (HttpURLConnection) new URL("https://suggestqueries.google.com/complete/search?client=chrome&q=" + Address.encode(q)).openConnection();
                c.setConnectTimeout(4000);
                c.setReadTimeout(4000);
                ByteArrayOutputStream o = new ByteArrayOutputStream();
                try (InputStream i = c.getInputStream()) { byte[] b = new byte[8192]; for (int n; (n = i.read(b)) > 0 && o.size() < 200_000;) o.write(b, 0, n); } finally { c.disconnect(); }
                String type = c.getContentType(), charset = type != null && type.contains("charset=") ? type.substring(type.indexOf("charset=") + 8).trim() : "UTF-8";
                JSONArray j = new JSONArray(o.toString(charset)).getJSONArray(1);
                for (int i = 0; i < j.length() && r.size() < 5; i++) if (!Address.web(j.getString(i))) r.add(j.getString(i));
            } catch (Exception e) { return; } // no suggestions is fine
            a.main.post(() -> { if (q.equals(asked)) { web.clear(); web.addAll(r); fill(edit.getText().toString().trim()); } });
        });
    }

    private final BaseAdapter list = new BaseAdapter() {
        @Override public int getCount() { return items.size(); }
        @Override public Object getItem(int i) { return items.get(i); }
        @Override public long getItemId(int i) { return i; }
        @Override public View getView(int i, View old, ViewGroup p) {
            Item x = items.get(i);
            LinearLayout l = Ui.row(a);
            l.setMinimumHeight(Ui.dp(a, 54));
            l.addView(Ui.icon(a, x.icon, R.color.dim), Ui.lin(Ui.dp(a, 54), Ui.dp(a, 48), 0));
            LinearLayout c = Ui.column(a);
            c.addView(Ui.line(a, x.text, 15.5f, R.color.text));
            if (x.detail != null) c.addView(Ui.line(a, x.detail, 13, R.color.dim));
            l.addView(c, Ui.lin(0, Ui.WRAP, 1));
            if (x.url != null && x.tab == null) {
                ImageView b = Ui.button(a, R.drawable.ic_fill, "Put this in the address bar", v -> {
                    edit.setText(x.icon == R.drawable.ic_search ? x.text : x.url);
                    edit.setSelection(edit.length());
                    edit.requestFocus();
                });
                b.setFocusable(false);
                l.addView(b);
            }
            if (x.url == null) l.setOnClickListener(v -> { // only looks at the clipboard once you ask for it
                android.content.ClipData d = a.getSystemService(ClipboardManager.class).getPrimaryClip();
                if (d != null && d.getItemCount() > 0) enter(String.valueOf(d.getItemAt(0).coerceToText(a)));
            });
            return l;
        }
    };
}
