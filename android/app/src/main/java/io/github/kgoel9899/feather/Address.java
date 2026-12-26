package io.github.kgoel9899.feather;

import java.nio.charset.StandardCharsets;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;

/** Web addresses as people type and read them. The same rules as Feather for Windows. */
final class Address {
    private Address() {}
    private static final List<String> SCHEMES = Arrays.asList("http", "https", "about", "data", "blob", "view-source", "javascript", "file", "content");

    static String encode(String s) {
        StringBuilder r = new StringBuilder();
        for (byte b : s.getBytes(StandardCharsets.UTF_8)) {
            char c = (char) (b & 0xff);
            if (c < 128 && (Character.isLetterOrDigit(c) || "-_.~".indexOf(c) >= 0)) r.append(c);
            else r.append(String.format("%%%02X", (int) c));
        }
        return r.toString();
    }

    /** Lower case, without the colon; empty when there is none. */
    static String scheme(String url) {
        int i = url.indexOf(':');
        if (i < 1 || !letter(url.charAt(0))) return "";
        for (int k = 0; k < i; k++) {
            char c = url.charAt(k);
            if (!letter(c) && !(c >= '0' && c <= '9') && "+-.".indexOf(c) < 0) return "";
        }
        return url.substring(0, i).toLowerCase(Locale.ROOT);
    }

    /** Lower case, without the port. */
    static String host(String url) {
        int i = url.indexOf("://");
        if (i < 0) return "";
        String h = url.substring(i + 3);
        h = h.substring(0, end(h));
        h = h.substring(h.lastIndexOf('@') + 1);
        int e = h.startsWith("[") ? h.indexOf(']') + 1 : h.indexOf(':');
        return (e > 0 ? h.substring(0, e) : h).toLowerCase(Locale.ROOT);
    }

    static boolean web(String url) {
        String s = scheme(url);
        return s.equals("http") || s.equals("https");
    }

    /** What a browser would open rather than search for. */
    static boolean looksLikeUrl(String typed) {
        String t = typed.trim();
        if (t.isEmpty()) return false;
        String s = scheme(t);
        if (SCHEMES.contains(s) && !t.contains(" ")) return true;
        if (t.contains(" ") || t.contains("\t")) return false;
        int e = end(t);
        String h = t.substring(0, e).toLowerCase(Locale.ROOT);
        boolean port = false;
        if (!h.contains("]")) {
            int c = h.lastIndexOf(':');
            if (c >= 0) {
                if (!h.substring(c + 1).matches("[0-9]+")) return false;
                h = h.substring(0, c);
                port = true;
            }
        }
        if (local(h) || (h.length() > 2 && h.startsWith("[") && h.endsWith("]"))) return true;
        if (h.contains("@")) return false;
        int dot = h.lastIndexOf('.');
        if (dot < 0) return port || (!h.isEmpty() && t.substring(e).equals("/"));
        String top = h.substring(dot + 1);
        // Needs a last part of two letters or more; "3.14" and "v1.2" are searches.
        if (dot == 0 || top.length() < 2 || h.contains("..") || (!top.startsWith("xn--") && top.matches(".*[0-9].*"))) return false;
        for (int i = 0; i < h.length(); i++) if (!Character.isLetterOrDigit(h.charAt(i)) && ".-_".indexOf(h.charAt(i)) < 0) return false;
        return true;
    }

    /** Adds https:// where it's needed. Empty when it isn't an address. */
    static String fix(String typed) {
        String t = typed.trim();
        if (!looksLikeUrl(t)) return "";
        if (SCHEMES.contains(scheme(t))) return t;
        String h = t.split("[:/?#]", 2)[0].toLowerCase(Locale.ROOT);
        return (local(h) || !h.contains(".") ? "http://" : "https://") + t;
    }

    /** As the address bar shows it when it isn't being edited. */
    static String pretty(String url) {
        String u = url.startsWith("https://") ? url.substring(8) : url.startsWith("http://") ? url.substring(7) : url;
        if (u.equals(url)) return url;
        if (u.startsWith("www.") && u.indexOf('.', 4) > 0) u = u.substring(4);
        if (u.indexOf('/') == u.length() - 1) u = u.substring(0, u.length() - 1);
        return u;
    }

    private static int end(String s) {
        int i = 0;
        while (i < s.length() && "/?#".indexOf(s.charAt(i)) < 0) i++;
        return i;
    }
    private static boolean letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
    private static boolean local(String h) {
        if (h.equals("localhost") || h.endsWith(".localhost")) return true;
        if (!h.matches("[0-9]{1,3}(\\.[0-9]{1,3}){3}")) return false;
        for (String p : h.split("\\.")) if (Integer.parseInt(p) > 255) return false;
        return true;
    }
}
