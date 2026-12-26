package io.github.kgoel9899.feather;

import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** The app's settings, in one small file. Names match the Windows version where the setting is the same. */
final class Settings {
    static final String[][] ENGINES = {
        {"Google", "https://www.google.com/search?q=%s"}, {"Bing", "https://www.bing.com/search?q=%s"},
        {"DuckDuckGo", "https://duckduckgo.com/?q=%s"}, {"Brave Search", "https://search.brave.com/search?q=%s"}};

    private final File file;
    private long stamp;
    int freeAfter = 5;      // minutes in the background before a tab is freed; 0 = only when there are too many
    int keepReady = 2;      // background tabs that may stay in memory at once
    List<String> neverSleep = new ArrayList<>(); // hosts
    boolean restore = true, suggest = true, thirdPartyCookies = false, darkPages = false;
    int theme = 0;          // 0 follow Android, 1 light, 2 dark
    int engine = 0;

    Settings(File f) { file = f; load(); }
    void refresh() { if (file.lastModified() != stamp) load(); }
    private void load() {
        stamp = file.lastModified();
        try { update(new JSONObject(Files2.text(file))); } catch (JSONException ignored) {}
    }
    void update(JSONObject j) {
        freeAfter = clamp(j.optInt("freeAfter", freeAfter), 0, 1440);
        keepReady = clamp(j.optInt("keepReady", keepReady), 0, 50);
        theme = clamp(j.optInt("theme", theme), 0, 2);
        engine = clamp(j.optInt("engine", engine), 0, ENGINES.length - 1);
        restore = j.optBoolean("restore", restore);
        suggest = j.optBoolean("suggest", suggest);
        thirdPartyCookies = j.optBoolean("thirdPartyCookies", thirdPartyCookies);
        darkPages = j.optBoolean("darkPages", darkPages);
        JSONArray a = j.optJSONArray("neverSleep");
        if (a != null) {
            StringBuilder b = new StringBuilder();
            for (int i = 0; i < a.length(); i++) b.append(a.optString(i)).append(' ');
            hosts(b.toString());
        }
    }
    void hosts(String typed) {
        neverSleep.clear();
        for (String h : typed.toLowerCase(Locale.ROOT).split("[,\\s]+")) if (!h.isEmpty()) neverSleep.add(h);
    }
    boolean awake(String host) {
        for (String h : neverSleep) if (host.equals(h) || host.endsWith("." + h)) return true;
        return false;
    }
    void save() {
        try {
            Files2.write(file, new JSONObject().put("freeAfter", freeAfter).put("keepReady", keepReady).put("theme", theme).put("engine", engine)
                .put("restore", restore).put("suggest", suggest).put("thirdPartyCookies", thirdPartyCookies).put("darkPages", darkPages)
                .put("neverSleep", new JSONArray(neverSleep)).toString(1));
            stamp = file.lastModified();
        } catch (JSONException ignored) {}
    }
    String searchUrl(String q) { return ENGINES[engine][1].replace("%s", Address.encode(q)); }
    private static int clamp(int v, int lo, int hi) { return Math.max(lo, Math.min(hi, v)); }
}
