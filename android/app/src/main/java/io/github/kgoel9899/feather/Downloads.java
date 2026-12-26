package io.github.kgoel9899.feather;

import android.Manifest;
import android.app.DownloadManager;
import android.content.ActivityNotFoundException;
import android.content.ContentValues;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.MediaStore;
import android.text.format.Formatter;
import android.util.Base64;
import android.webkit.CookieManager;
import android.webkit.MimeTypeMap;
import android.webkit.URLUtil;
import android.webkit.WebView;
import java.io.File;
import java.io.FileOutputStream;
import java.io.OutputStream;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/** Android's own download service fetches files, so they carry on when Feather is closed. */
final class Downloads {
    static final class Item { long id; String name, state, type; boolean done; }
    private static final int MAX_INLINE = 30 << 20;

    private final BrowserActivity a;
    Downloads(BrowserActivity a) { this.a = a; }
    private DownloadManager manager() { return a.getSystemService(DownloadManager.class); }

    void start(Tab t, String url, String agent, String disposition, String type) {
        if (Build.VERSION.SDK_INT < 29) a.need(Collections.singletonList(Manifest.permission.WRITE_EXTERNAL_STORAGE), ok -> { if (ok) fetch(t, url, agent, disposition, type); else a.say("Not downloaded"); });
        else fetch(t, url, agent, disposition, type);
        // A link that only starts a download leaves an empty tab behind.
        if (t.parent >= 0 && t.web != null && !t.web.canGoBack() && (t.web.getUrl() == null || t.url.equals("about:blank") || t.url.equals(url))) a.main.postDelayed(() -> a.close(t), 400);
    }

    private void fetch(Tab t, String url, String agent, String disposition, String type) {
        String s = Address.scheme(url);
        android.util.Log.i("Feather", "download of a " + s + " address"); // the kind, never the address
        if (s.equals("data")) { inline(url, disposition); return; }
        if (s.equals("blob")) { blob(t.web, url, disposition); return; }
        if (!Address.web(url)) { a.say("This can't be downloaded"); return; }
        String known = type == null || type.contains("*") || type.startsWith("application/octet-stream") ? null : type;
        String name = URLUtil.guessFileName(url, disposition, known);
        try {
            DownloadManager.Request r = new DownloadManager.Request(Uri.parse(url)).setTitle(name).setDestinationInExternalPublicDir(Environment.DIRECTORY_DOWNLOADS, name)
                .setNotificationVisibility(DownloadManager.Request.VISIBILITY_VISIBLE_NOTIFY_COMPLETED);
            if (known != null) r.setMimeType(known);
            String cookies = CookieManager.getInstance().getCookie(url);
            if (cookies != null) r.addRequestHeader("Cookie", cookies);
            if (agent == null && t.web != null) agent = t.web.getSettings().getUserAgentString();
            if (agent != null) r.addRequestHeader("User-Agent", agent);
            if (Address.web(t.url) && Address.scheme(t.url).equals(s)) r.addRequestHeader("Referer", s + "://" + Address.host(t.url) + "/");
            manager().enqueue(r);
            a.say("Downloading " + name);
        } catch (RuntimeException e) { a.say("The download couldn't start"); }
    }

    /** A file the page made itself. Only the page can read it, so the page hands it over as text. */
    private void blob(WebView w, String url, String disposition) {
        if (w == null) return;
        w.evaluateJavascript("(function(){window.__featherFile='';fetch(" + org.json.JSONObject.quote(url) + ").then(function(r){return r.blob()}).then(function(b){if(b.size>" + MAX_INLINE
            + ")throw 0;var f=new FileReader();f.onload=function(){window.__featherFile=f.result};f.readAsDataURL(b)}).catch(function(){window.__featherFile='-'})})()", null);
        poll(w, disposition, 60);
    }
    private void poll(WebView w, String disposition, int left) {
        a.main.postDelayed(() -> w.evaluateJavascript("window.__featherFile||''", r -> {
            String s;
            try { s = new org.json.JSONArray("[" + r + "]").optString(0); } catch (org.json.JSONException e) { s = "-"; }
            if (s.isEmpty() && left > 0) { poll(w, disposition, left - 1); return; }
            w.evaluateJavascript("delete window.__featherFile", null);
            android.util.Log.i("Feather", "the page handed over " + s.length() + " characters");
            if (s.startsWith("data:")) inline(s, disposition); else a.say("This file couldn't be downloaded");
        }), 250);
    }

    private void inline(String data, String disposition) {
        int c = data.indexOf(',');
        if (c < 0) return;
        String head = data.substring(5, c), type = head.split(";")[0].isEmpty() ? "text/plain" : head.split(";")[0];
        byte[] b;
        try { b = head.endsWith(";base64") ? Base64.decode(Uri.decode(data.substring(c + 1)), Base64.DEFAULT) : Uri.decode(data.substring(c + 1)).getBytes("UTF-8"); } catch (Exception e) { a.say("This file couldn't be downloaded"); return; }
        String ext = MimeTypeMap.getSingleton().getExtensionFromMimeType(type);
        String name = disposition != null && disposition.contains("filename") ? URLUtil.guessFileName("https://x/", disposition, type)
            : "feather-" + new java.text.SimpleDateFormat("yyyyMMdd-HHmmss", java.util.Locale.ROOT).format(new java.util.Date()) + (ext == null ? "" : "." + ext);
        try {
            if (Build.VERSION.SDK_INT >= 29) {
                ContentValues v = new ContentValues();
                v.put(MediaStore.Downloads.DISPLAY_NAME, name);
                v.put(MediaStore.Downloads.MIME_TYPE, type);
                Uri u = a.getContentResolver().insert(MediaStore.Downloads.EXTERNAL_CONTENT_URI, v);
                try (OutputStream o = a.getContentResolver().openOutputStream(u)) { o.write(b); }
            } else {
                File f = new File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS), name);
                try (FileOutputStream o = new FileOutputStream(f)) { o.write(b); }
            }
            a.say("Saved " + name + " to Downloads");
        } catch (Exception e) { android.util.Log.w("Feather", "saving failed", e); a.say("The file couldn't be saved"); }
    }

    List<Item> all() {
        List<Item> l = new ArrayList<>();
        try (Cursor c = manager().query(new DownloadManager.Query())) {
            while (c != null && c.moveToNext()) {
                Item i = new Item();
                i.id = c.getLong(c.getColumnIndexOrThrow(DownloadManager.COLUMN_ID));
                i.name = c.getString(c.getColumnIndexOrThrow(DownloadManager.COLUMN_TITLE));
                i.type = c.getString(c.getColumnIndexOrThrow(DownloadManager.COLUMN_MEDIA_TYPE));
                long size = c.getLong(c.getColumnIndexOrThrow(DownloadManager.COLUMN_TOTAL_SIZE_BYTES)), got = c.getLong(c.getColumnIndexOrThrow(DownloadManager.COLUMN_BYTES_DOWNLOADED_SO_FAR));
                int s = c.getInt(c.getColumnIndexOrThrow(DownloadManager.COLUMN_STATUS));
                i.done = s == DownloadManager.STATUS_SUCCESSFUL;
                i.state = i.done ? Formatter.formatShortFileSize(a, size) : s == DownloadManager.STATUS_FAILED ? "Didn't finish" : s == DownloadManager.STATUS_PAUSED ? "Waiting for a connection"
                    : "Downloading" + (size > 0 ? ", " + got * 100 / size + "%" : "");
                l.add(i);
            }
        } catch (RuntimeException ignored) {}
        l.sort((x, y) -> Long.compare(y.id, x.id));
        return l;
    }
    void open(Item i) {
        Uri u = i.done ? manager().getUriForDownloadedFile(i.id) : null;
        if (u == null) { a.say(i.done ? "The file isn't there any more" : i.state); return; }
        try { a.startActivity(new Intent(Intent.ACTION_VIEW).setDataAndType(u, i.type).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)); } catch (ActivityNotFoundException e) { a.say("No app on this phone can open it"); }
    }
    void remove(Item i) { manager().remove(i.id); }
}
