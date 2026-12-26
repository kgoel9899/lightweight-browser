package io.github.kgoel9899.feather;

import java.io.File;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Set;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** Bookmarks and folders, in the same file format as Feather for Windows. */
final class Bookmarks {
    static final class Mark {
        long id;
        String title = "", url = "";
        List<Mark> kids; // null for a link
        boolean folder() { return kids != null; }
        static Mark folder(long id, String title) { Mark m = new Mark(); m.id = id; m.title = title; m.kids = new ArrayList<>(); return m; }
        static Mark link(long id, String title, String url) { Mark m = new Mark(); m.id = id; m.url = url; m.title = title.isEmpty() ? Address.pretty(url) : title; return m; }
    }

    private final File file;
    private long last = 2, stamp;
    Mark bar, other;

    Bookmarks(File f) { file = f; load(); }

    private void load() {
        stamp = file.lastModified();
        last = 2;
        bar = other = null;
        String s = Files2.text(file);
        try {
            if (!s.isEmpty()) {
                JSONObject j = new JSONObject(s);
                bar = read(j.getJSONObject("bar"));
                other = read(j.getJSONObject("other"));
            }
        } catch (JSONException e) {
            Files2.write(new File(file.getPath() + ".damaged"), s); // never overwrite what we couldn't read
        }
        if (bar == null) bar = Mark.folder(1, "");
        if (other == null) other = Mark.folder(2, "");
        bar.id = 1; bar.title = "Bookmarks bar"; other.id = 2; other.title = "Other bookmarks";
    }
    /** The incognito process may have changed the file. */
    void refresh() { if (file.lastModified() != stamp) load(); }

    private Mark read(JSONObject j) throws JSONException {
        long id = j.optLong("id");
        if (id <= 0) id = last + 1;
        last = Math.max(last, id);
        JSONArray k = j.optJSONArray("children");
        if (k == null) return Mark.link(id, j.optString("title"), j.optString("url"));
        Mark m = Mark.folder(id, j.optString("title"));
        for (int i = 0; i < k.length(); i++) m.kids.add(read(k.getJSONObject(i)));
        return m;
    }
    private static JSONObject json(Mark m) throws JSONException {
        JSONObject j = new JSONObject().put("id", m.id).put("title", m.title);
        if (!m.folder()) return j.put("url", m.url);
        JSONArray a = new JSONArray();
        for (Mark k : m.kids) a.put(json(k));
        return j.put("children", a);
    }
    String toJson() {
        try { return new JSONObject().put("bar", json(bar)).put("other", json(other)).toString(1); } catch (JSONException e) { return ""; }
    }
    void save() { if (Files2.write(file, toJson())) stamp = file.lastModified(); }

    Mark add(Mark to, String title, String url) {
        Mark m = Mark.link(++last, title, url);
        to.kids.add(m);
        save();
        return m;
    }
    Mark addFolder(Mark to, String title) {
        Mark m = Mark.folder(++last, title);
        to.kids.add(m);
        save();
        return m;
    }
    List<Mark> links() {
        List<Mark> l = new ArrayList<>();
        links(bar, l);
        links(other, l);
        return l;
    }
    static void links(Mark m, List<Mark> out) {
        if (!m.folder()) out.add(m);
        else for (Mark k : m.kids) links(k, out);
    }
    Mark byUrl(String url) {
        for (Mark m : links()) if (m.url.equals(url)) return m;
        return null;
    }
    boolean remove(long id) {
        boolean r = remove(bar, id) || remove(other, id);
        if (r) save();
        return r;
    }
    private static boolean remove(Mark in, long id) {
        for (int i = 0; i < in.kids.size(); i++) {
            Mark k = in.kids.get(i);
            if (k.id == id) { in.kids.remove(i); return true; }
            if (k.folder() && remove(k, id)) return true;
        }
        return false;
    }

    /** Adds what's in a file: this format, Chrome's own bookmarks file, or the HTML file that every browser exports. Returns how many. */
    int importFrom(String text) {
        Set<String> have = new HashSet<>();
        for (Mark m : links()) have.add(m.url);
        int[] n = {0};
        try {
            JSONObject j = new JSONObject(text);
            JSONObject roots = j.optJSONObject("roots");
            if (roots != null) {
                walk(roots.optJSONObject("bookmark_bar"), "name", bar, have, n);
                walk(roots.optJSONObject("other"), "name", other, have, n);
                walk(roots.optJSONObject("synced"), "name", other, have, n);
            } else {
                walk(j.optJSONObject("bar"), "title", bar, have, n);
                walk(j.optJSONObject("other"), "title", other, have, n);
            }
        } catch (JSONException notJson) {
            html(text, have, n);
        }
        if (n[0] > 0) save();
        return n[0];
    }
    private void walk(JSONObject from, String name, Mark to, Set<String> have, int[] n) {
        JSONArray a = from == null ? null : from.optJSONArray("children");
        for (int i = 0; a != null && i < a.length(); i++) {
            JSONObject k = a.optJSONObject(i);
            if (k == null) continue;
            if (k.optJSONArray("children") != null) {
                Mark f = Mark.folder(++last, k.optString(name));
                walk(k, name, f, have, n);
                if (!f.kids.isEmpty()) to.kids.add(f);
            } else link(k.optString(name), k.optString("url"), to, have, n);
        }
    }
    private void link(String title, String url, Mark to, Set<String> have, int[] n) {
        if (!Address.web(url) || !have.add(url)) return;
        to.kids.add(Mark.link(++last, title, url));
        n[0]++;
    }
    private static final Pattern HTML = Pattern.compile("<h3([^>]*)>(.*?)</h3>|<a\\s[^>]*?href=\"([^\"]*)\"[^>]*>(.*?)</a>|(<dl)|(</dl)", Pattern.CASE_INSENSITIVE | Pattern.DOTALL);
    private void html(String text, Set<String> have, int[] n) {
        List<Mark> at = new ArrayList<>();
        Mark next = other;
        Matcher m = HTML.matcher(text);
        while (m.find()) {
            Mark in = at.isEmpty() ? other : at.get(at.size() - 1);
            if (m.group(2) != null) {
                if (m.group(1).toLowerCase(java.util.Locale.ROOT).contains("personal_toolbar_folder")) next = bar;
                else in.kids.add(next = Mark.folder(++last, plain(m.group(2))));
            } else if (m.group(3) != null) link(plain(m.group(4)), plain(m.group(3)), in, have, n);
            else if (m.group(5) != null) { at.add(next); }
            else if (!at.isEmpty()) {
                Mark done = at.remove(at.size() - 1);
                next = at.isEmpty() ? other : at.get(at.size() - 1);
                if (done.kids.isEmpty() && done.id > 2) next.kids.remove(done);
            }
        }
    }
    private static String plain(String s) {
        return s.replaceAll("<[^>]*>", "").replace("&lt;", "<").replace("&gt;", ">").replace("&quot;", "\"").replace("&#39;", "'").replace("&amp;", "&").trim();
    }
    private static String esc(String s) { return s.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;").replace("\"", "&quot;"); }
    /** The HTML file that Chrome, Firefox and the rest can import. */
    String toHtml() {
        StringBuilder b = new StringBuilder("<!DOCTYPE NETSCAPE-Bookmark-file-1>\n<META HTTP-EQUIV=\"Content-Type\" CONTENT=\"text/html; charset=UTF-8\">\n<TITLE>Bookmarks</TITLE>\n<H1>Bookmarks</H1>\n<DL><p>\n");
        b.append("<DT><H3 PERSONAL_TOOLBAR_FOLDER=\"true\">Bookmarks bar</H3>\n<DL><p>\n");
        for (Mark k : bar.kids) html(k, b);
        b.append("</DL><p>\n");
        for (Mark k : other.kids) html(k, b);
        return b.append("</DL><p>\n").toString();
    }
    private static void html(Mark m, StringBuilder b) {
        if (!m.folder()) { b.append("<DT><A HREF=\"").append(esc(m.url)).append("\">").append(esc(m.title)).append("</A>\n"); return; }
        b.append("<DT><H3>").append(esc(m.title)).append("</H3>\n<DL><p>\n");
        for (Mark k : m.kids) html(k, b);
        b.append("</DL><p>\n");
    }
}
