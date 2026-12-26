package io.github.kgoel9899.feather;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Collection;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/**
 * One entry per address, kept in memory and in a file that is only added to. The same format as on Windows:
 * "V tab time tab visits tab typed tab url tab title" sets an entry, "D tab url" removes one.
 */
final class History {
    static final class Visit {
        String url = "", title = "";
        long last;       // seconds
        int count, typed;
        String line() { return "V\t" + last + "\t" + count + "\t" + typed + "\t" + url + "\t" + title + "\n"; }
        double score(long now) { return (count + 6.0 * typed) / (1 + Math.max(0, now - last) / 86400.0 / 7); }
    }

    private static final int MAX = 10000;
    private final Map<String, Visit> all = new LinkedHashMap<>();
    private File file; // null: nothing is written
    private int lines;

    static long now() { return System.currentTimeMillis() / 1000; }
    private static String clean(String s, int max) {
        s = s.replaceAll("[\t\n\r]", " ");
        return s.length() > max ? s.substring(0, max) : s;
    }

    static History open(File f, boolean write) {
        History h = new History();
        String s = "";
        try { if (f.exists()) s = new String(Files.readAllBytes(f.toPath()), StandardCharsets.UTF_8); } catch (IOException ignored) {}
        s = s.substring(0, s.lastIndexOf('\n') + 1); // an unfinished last line is ignored
        for (String l : s.split("\n")) {
            String[] p = l.split("\t", 6);
            h.lines++;
            try {
                if (p[0].equals("V") && p.length == 6) {
                    Visit v = h.entry(p[4]);
                    v.last = Long.parseLong(p[1]); v.count = Integer.parseInt(p[2]); v.typed = Integer.parseInt(p[3]); v.title = p[5];
                } else if (p[0].equals("D") && p.length == 2) h.all.remove(p[1]);
            } catch (NumberFormatException ignored) {}
        }
        h.file = write ? f : null;
        // Like Chrome, forget what's older than 90 days; and keep the list to a sane size.
        long old = now() - 90 * 86400L;
        boolean cut = h.all.values().removeIf(v -> v.last < old);
        if (h.all.size() > MAX) {
            List<Visit> l = h.recent("");
            h.all.clear();
            for (Visit v : l.subList(0, MAX)) h.all.put(v.url, v);
            cut = true;
        }
        if (cut || h.lines > h.all.size() * 3 + 500) h.compact();
        return h;
    }

    private Visit entry(String url) {
        Visit v = all.get(url);
        if (v == null) { v = new Visit(); v.url = url; all.put(url, v); }
        return v;
    }
    private void append(String line) {
        if (file == null) return;
        try (FileOutputStream o = new FileOutputStream(file, true)) { o.write(line.getBytes(StandardCharsets.UTF_8)); lines++; } catch (IOException ignored) {}
    }
    private void compact() {
        if (file == null) return;
        StringBuilder b = new StringBuilder();
        for (Visit v : all.values()) b.append(v.line());
        if (Files2.write(file, b.toString().getBytes(StandardCharsets.UTF_8))) lines = all.size();
    }

    void add(String url, String title, boolean typed) {
        if (url.length() > 4000) return;
        Visit v = entry(clean(url, 4000));
        v.count++;
        if (typed) v.typed++;
        v.last = now();
        if (!title.isEmpty()) v.title = clean(title, 300);
        append(v.line());
    }
    void title(String url, String title) {
        Visit v = all.get(url);
        title = clean(title, 300);
        if (v == null || title.isEmpty() || v.title.equals(title)) return;
        v.title = title;
        append(v.line());
    }
    void remove(String url) { if (all.remove(url) != null) append("D\t" + url + "\n"); }
    /** Removes what was last visited at or after this moment. */
    void clear(long since) { all.values().removeIf(v -> v.last >= since); compact(); }
    int size() { return all.size(); }
    Visit get(String url) { return all.get(url); }

    /** Newest first; with words, only what holds them. */
    List<Visit> recent(String words) {
        String[] w = words.trim().toLowerCase(Locale.ROOT).split("\\s+");
        List<Visit> l = new ArrayList<>();
        next: for (Visit v : all.values()) {
            String s = (v.title + " " + v.url).toLowerCase(Locale.ROOT);
            for (String x : w) if (!s.contains(x)) continue next;
            l.add(v);
        }
        l.sort((a, b) -> Long.compare(b.last, a.last));
        return l;
    }

    /** The best matches for text typed in the address bar. */
    List<Visit> search(String typed, int max) {
        String t = typed.trim().toLowerCase(Locale.ROOT);
        List<Visit> l = new ArrayList<>();
        if (t.isEmpty()) return l;
        String[] words = t.split("\\s+");
        Map<Visit, Double> score = new HashMap<>();
        long now = now();
        next: for (Visit v : all.values()) {
            String u = Address.pretty(v.url).toLowerCase(Locale.ROOT), title = null;
            double s = v.score(now);
            for (String w : words) {
                int i = u.indexOf(w);
                if (i == 0) s = s * 4 + 40;
                else if (i > 0) s = s * 1.5 + 2;
                else {
                    if (title == null) title = v.title.toLowerCase(Locale.ROOT);
                    int q = title.indexOf(w);
                    if (q < 0) continue next;
                    if (q == 0 || !Character.isLetterOrDigit(title.charAt(q - 1))) s = s * 1.5 + 2;
                }
            }
            score.put(v, u.contains("/") ? s : s * 1.5); // a site's front page
            l.add(v);
        }
        l.sort((a, b) -> Double.compare(score.get(b), score.get(a)));
        return l.size() > max ? l.subList(0, max) : l;
    }

    /** The most visited sites, one address per host. */
    List<Visit> top(int max) {
        long now = now();
        Map<String, Double> sum = new HashMap<>();
        Map<String, Visit> best = new HashMap<>();
        for (Visit v : all.values()) {
            if (!Address.web(v.url)) continue;
            String h = Address.host(v.url);
            sum.merge(h, v.score(now), Double::sum);
            Visit b = best.get(h);
            if (b == null || rank(v, now) > rank(b, now)) best.put(h, v);
        }
        List<Visit> l = new ArrayList<>(best.values());
        l.sort((a, b) -> Double.compare(sum.get(Address.host(b.url)), sum.get(Address.host(a.url))));
        return l.size() > max ? l.subList(0, max) : l;
    }
    private static double rank(Visit v, long now) { return v.score(now) + (v.url.length() < 60 ? 0.01 : 0); }
    Collection<Visit> all() { return all.values(); }
}
