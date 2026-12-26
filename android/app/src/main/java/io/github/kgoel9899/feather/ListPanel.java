package io.github.kgoel9899.feather;

import android.app.AlertDialog;
import android.content.Intent;
import android.text.InputType;
import android.text.format.DateFormat;
import android.view.View;
import android.view.ViewGroup;
import android.widget.BaseAdapter;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;
import java.io.ByteArrayOutputStream;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Calendar;
import java.util.Date;
import java.util.List;

/** Bookmarks, history and downloads: a list that can be searched. */
final class ListPanel extends Panel {
    static final int BOOKMARKS = 0, HISTORY = 1, DOWNLOADS = 2;
    private static final class Line {
        String title, detail, url, head;
        int icon;
        Bookmarks.Mark mark;
        Downloads.Item file;
    }

    private final int kind;
    private final List<Line> lines = new ArrayList<>();
    private final TextView none;
    private Bookmarks.Mark folder; // null: the top
    private String words = "";

    ListPanel(BrowserActivity a, int kind) {
        super(a, kind == BOOKMARKS ? "Bookmarks" : kind == HISTORY ? "History" : "Downloads");
        this.kind = kind;
        if (kind == HISTORY) head.addView(Ui.button(a, R.drawable.ic_trash, "Clear browsing data", v -> SettingsPanel.clear(a, this::fill)));
        if (kind == BOOKMARKS && !a.app.incognito) head.addView(Ui.button(a, R.drawable.ic_more, "Bring in or save bookmarks", v -> new AlertDialog.Builder(a)
            .setItems(new String[] {"Bring in bookmarks from a file", "Save all bookmarks to a file", "New folder"}, (d, i) -> { if (i == 0) bringIn(); else if (i == 1) saveAll(); else newFolder(); }).show()));
        if (kind != DOWNLOADS) {
            LinearLayout box = Ui.row(a);
            box.setBackground(Ui.shape(a, R.color.side, 22));
            box.addView(Ui.icon(a, R.drawable.ic_search, R.color.dim), Ui.lin(Ui.dp(a, 44), Ui.dp(a, 44), 0));
            EditText e = a.field(kind == HISTORY ? "Search history" : "Search bookmarks", InputType.TYPE_CLASS_TEXT);
            e.addTextChangedListener(new Typed(s -> { words = s.trim(); fill(); }));
            box.addView(e, Ui.lin(0, Ui.WRAP, 1));
            LinearLayout.LayoutParams p = Ui.lin(Ui.FILL, Ui.dp(a, 44), 0);
            p.setMargins(Ui.dp(a, 12), Ui.dp(a, 10), Ui.dp(a, 12), Ui.dp(a, 6));
            addView(box, p);
        }
        none = Ui.text(a, "", 15, R.color.dim);
        none.setPadding(Ui.dp(a, 20), Ui.dp(a, 24), Ui.dp(a, 20), 0);
        addView(none);
        ListView l = new ListView(a);
        l.setDivider(null);
        l.setAdapter(list);
        l.setOnItemClickListener((p, v, i, id) -> open(lines.get(i)));
        l.setOnItemLongClickListener((p, v, i, id) -> { more(lines.get(i)); return true; });
        body(l);
        fill();
    }

    @Override boolean back() {
        if (folder == null) return false;
        Bookmarks b = a.app.marks;
        folder = folder == b.bar || folder == b.other ? null : parent(b.bar, folder) != null ? parent(b.bar, folder) : parent(b.other, folder);
        fill();
        return true;
    }
    private static Bookmarks.Mark parent(Bookmarks.Mark in, Bookmarks.Mark of) {
        for (Bookmarks.Mark k : in.kids) {
            if (k == of) return in;
            if (k.folder()) { Bookmarks.Mark r = parent(k, of); if (r != null) return r; }
        }
        return null;
    }

    private void fill() {
        lines.clear();
        if (kind == HISTORY) {
            String day = "";
            for (History.Visit v : a.app.history.recent(words)) {
                String d = day(v.last);
                Line l = new Line();
                if (!d.equals(day)) l.head = day = d;
                l.icon = R.drawable.ic_globe;
                l.title = v.title.isEmpty() ? Address.pretty(v.url) : v.title;
                l.detail = DateFormat.getTimeFormat(a).format(new Date(v.last * 1000)) + "  " + Address.pretty(v.url);
                l.url = v.url;
                lines.add(l);
            }
            none.setText(words.isEmpty() ? "Pages you visit appear here." : "Nothing found.");
        } else if (kind == BOOKMARKS) {
            Bookmarks b = a.app.marks;
            title.setText(folder == null ? "Bookmarks" : folder.title);
            List<Bookmarks.Mark> show = new ArrayList<>();
            if (!words.isEmpty()) {
                for (Bookmarks.Mark m : b.links()) if ((m.title + " " + m.url).toLowerCase(java.util.Locale.ROOT).contains(words.toLowerCase(java.util.Locale.ROOT))) show.add(m);
            } else if (folder != null) show.addAll(folder.kids);
            else { if (!b.bar.kids.isEmpty()) show.add(b.bar); show.addAll(b.other.kids); }
            for (Bookmarks.Mark m : show) {
                Line l = new Line();
                l.mark = m;
                l.icon = m.folder() ? R.drawable.ic_folder : R.drawable.ic_star;
                l.title = m.title;
                int n = m.folder() ? m.kids.size() : 0;
                l.detail = m.folder() ? n == 1 ? "1 item" : n + " items" : Address.pretty(m.url);
                l.url = m.folder() ? null : m.url;
                lines.add(l);
            }
            none.setText(!words.isEmpty() ? "Nothing found." : folder != null ? "This folder is empty." : "Tap the star in the menu to bookmark a page. To bring in the ones you have in Chrome or in Feather on your PC, use the three dots above.");
        } else {
            for (Downloads.Item d : a.downloads.all()) {
                Line l = new Line();
                l.file = d;
                l.icon = R.drawable.ic_download;
                l.title = d.name;
                l.detail = d.state;
                lines.add(l);
            }
            none.setText("Files you download with Feather appear here.");
        }
        none.setVisibility(lines.isEmpty() ? VISIBLE : GONE);
        list.notifyDataSetChanged();
    }
    private String day(long s) {
        Calendar now = Calendar.getInstance(), c = Calendar.getInstance();
        c.setTimeInMillis(s * 1000);
        int ago = 0;
        while (ago < 2 && (now.get(Calendar.DAY_OF_YEAR) != c.get(Calendar.DAY_OF_YEAR) || now.get(Calendar.YEAR) != c.get(Calendar.YEAR))) { now.add(Calendar.DATE, -1); ago++; }
        return ago == 0 ? "Today" : ago == 1 ? "Yesterday" : DateFormat.format(DateFormat.getBestDateTimePattern(java.util.Locale.getDefault(), "EEEEdMMMM"), c).toString();
    }

    private void open(Line l) {
        if (l.file != null) a.downloads.open(l.file);
        else if (l.url != null) a.go(l.url, false);
        else { folder = l.mark; fill(); }
    }
    private void more(Line l) {
        List<String> names = new ArrayList<>();
        List<Runnable> acts = new ArrayList<>();
        if (l.url != null) {
            names.add("Open in a new tab"); acts.add(() -> { a.closePanels(); a.openIn(a.front, l.url, true); });
            names.add("Copy address"); acts.add(() -> a.copy(l.url));
            names.add("Share"); acts.add(() -> a.share(l.title, l.url));
        }
        if (l.mark != null && l.mark.id > 2) {
            names.add("Edit"); acts.add(() -> edit(l.mark));
            names.add("Move to\u2026"); acts.add(() -> move(l.mark));
            names.add("Remove"); acts.add(() -> { a.app.marks.remove(l.mark.id); fill(); });
        }
        if (kind == HISTORY) { names.add("Remove from history"); acts.add(() -> { a.app.history.remove(l.url); fill(); }); }
        if (l.file != null) { names.add("Remove from this list and delete the file"); acts.add(() -> { a.downloads.remove(l.file); fill(); }); }
        if (!names.isEmpty()) new AlertDialog.Builder(a).setTitle(l.title).setItems(names.toArray(new String[0]), (d, i) -> acts.get(i).run()).show();
    }

    private void edit(Bookmarks.Mark m) {
        LinearLayout c = Ui.column(a);
        c.setPadding(Ui.dp(a, 22), Ui.dp(a, 8), Ui.dp(a, 22), 0);
        EditText t = a.field("Name", InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES), u = a.field("Address", InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        t.setText(m.title);
        c.addView(t);
        if (!m.folder()) { u.setText(m.url); c.addView(u); }
        new AlertDialog.Builder(a).setTitle(m.folder() ? "Edit folder" : "Edit bookmark").setView(c).setNegativeButton("Cancel", null).setPositiveButton("Save", (d, w) -> {
            m.title = t.getText().toString().trim();
            String fixed = Address.fix(u.getText().toString());
            if (!m.folder() && !fixed.isEmpty()) m.url = fixed;
            a.app.marks.save();
            fill();
        }).show();
    }
    private void move(Bookmarks.Mark m) {
        List<Bookmarks.Mark> to = new ArrayList<>();
        List<String> names = new ArrayList<>();
        folders(a.app.marks.bar, m, "", to, names);
        folders(a.app.marks.other, m, "", to, names);
        new AlertDialog.Builder(a).setTitle("Move to").setItems(names.toArray(new String[0]), (d, i) -> { a.app.marks.remove(m.id); to.get(i).kids.add(m); a.app.marks.save(); fill(); }).show();
    }
    private static void folders(Bookmarks.Mark in, Bookmarks.Mark not, String indent, List<Bookmarks.Mark> to, List<String> names) {
        if (in == not) return;
        to.add(in);
        names.add(indent + in.title);
        for (Bookmarks.Mark k : in.kids) if (k.folder()) folders(k, not, indent + "    ", to, names);
    }
    private void newFolder() {
        EditText t = a.field("Name", InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_CAP_SENTENCES);
        t.setPadding(Ui.dp(a, 24), Ui.dp(a, 12), Ui.dp(a, 24), Ui.dp(a, 12));
        new AlertDialog.Builder(a).setTitle("New folder").setView(t).setNegativeButton("Cancel", null).setPositiveButton("Add", (d, w) -> {
            String s = t.getText().toString().trim();
            if (!s.isEmpty()) { a.app.marks.addFolder(folder == null ? a.app.marks.other : folder, s); fill(); }
        }).show();
        a.keyboard(t, true);
    }

    private void bringIn() {
        a.pickDocument(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), u -> {
            try (InputStream i = a.getContentResolver().openInputStream(u)) {
                ByteArrayOutputStream o = new ByteArrayOutputStream();
                byte[] b = new byte[16384];
                for (int n; (n = i.read(b)) > 0 && o.size() < 20_000_000;) o.write(b, 0, n);
                int n = a.app.marks.importFrom(o.toString("UTF-8"));
                a.say(n == 0 ? "No new bookmarks in that file" : n == 1 ? "1 bookmark added" : n + " bookmarks added");
            } catch (Exception e) { a.say("That file couldn't be read"); }
            fill();
        });
    }
    private void saveAll() {
        a.pickDocument(new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("text/html").putExtra(Intent.EXTRA_TITLE, "Feather bookmarks.html"), u -> {
            try (OutputStream o = a.getContentResolver().openOutputStream(u, "wt")) { o.write(a.app.marks.toHtml().getBytes(StandardCharsets.UTF_8)); a.say("Bookmarks saved"); } catch (Exception e) { a.say("The file couldn't be saved"); }
        });
    }

    private final BaseAdapter list = new BaseAdapter() {
        @Override public int getCount() { return lines.size(); }
        @Override public Object getItem(int i) { return lines.get(i); }
        @Override public long getItemId(int i) { return i; }
        @Override public View getView(int i, View old, ViewGroup p) {
            Line x = lines.get(i);
            LinearLayout out = Ui.column(a);
            if (x.head != null) {
                TextView h = Ui.text(a, x.head, 14, R.color.accent);
                h.setTypeface(Ui.bold());
                h.setPadding(Ui.dp(a, 18), Ui.dp(a, 14), 0, Ui.dp(a, 4));
                out.addView(h);
            }
            LinearLayout l = Ui.row(a);
            l.setMinimumHeight(Ui.dp(a, 58));
            l.addView(Ui.icon(a, x.icon, R.color.dim), Ui.lin(Ui.dp(a, 56), Ui.dp(a, 48), 0));
            LinearLayout c = Ui.column(a);
            c.addView(Ui.line(a, x.title, 15.5f, R.color.text));
            c.addView(Ui.line(a, x.detail, 13, R.color.dim));
            l.addView(c, Ui.lin(0, Ui.WRAP, 1));
            android.widget.ImageView b = Ui.button(a, R.drawable.ic_more, "More about " + x.title, v -> more(x));
            b.setFocusable(false);
            if (x.mark == null || x.mark.id > 2) l.addView(b);
            out.addView(l);
            return out;
        }
    };
}
