package io.github.kgoel9899.feather;

import android.annotation.SuppressLint;
import android.graphics.Bitmap;
import android.media.AudioManager;
import android.net.http.SslError;
import android.os.Build;
import android.os.Bundle;
import android.os.Message;
import android.os.SystemClock;
import android.view.View;
import android.webkit.ConsoleMessage;
import android.webkit.CookieManager;
import android.webkit.GeolocationPermissions;
import android.webkit.HttpAuthHandler;
import android.webkit.PermissionRequest;
import android.webkit.RenderProcessGoneDetail;
import android.webkit.SslErrorHandler;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import java.io.File;
import java.util.function.Consumer;
import org.json.JSONException;
import org.json.JSONObject;

/**
 * One tab. It holds a web page only while it needs to:
 * an empty tab is a drawing, a freed tab is a line in the list plus a small file with its back list and scroll position.
 */
final class Tab {
    private static final String STATE = "WEBVIEW_CHROMIUM_STATE"; // the one byte array in what WebView saves
    private static final int MAX_STATE = 2 << 20;

    final BrowserActivity a;
    final int id;
    String url = "", title = "";    // url is empty for a new tab
    int parent = -1;                // the tab this one was opened from
    boolean fromEmpty, fromApp, desktop, typed;
    Bitmap icon;
    long hiddenAt;                  // when it went to the background
    boolean loading, crashed;
    int progress;
    String failed;                  // why the page couldn't be opened, in plain words
    WebView web;                    // null: no memory used
    private String recorded = "";
    private boolean restoring;
    private long madeAt;

    Tab(BrowserActivity a, int id) { this.a = a; this.id = id; hiddenAt = SystemClock.elapsedRealtime(); }

    boolean empty() { return url.isEmpty(); }
    boolean freed() { return web == null && !empty(); }
    String host() { return Address.host(url); }
    String name() { return empty() ? "New tab" : title.isEmpty() ? Address.pretty(url) : title; }
    File stateFile() { return new File(a.tabFolder(), id + ".state"); }

    // ---------------------------------------------------------------- loading

    void go(String to, boolean typed) {
        this.typed = typed;
        if (empty()) fromEmpty = true;
        failed = null;
        crashed = false;
        url = to;
        title = "";
        icon = null;
        if (web == null) make();
        web.loadUrl(to);
        a.changed(this);
    }

    /** Back to a page after the tab was freed, at the same place and with the same back list. */
    void wake() {
        if (empty()) return;
        if (web != null) { web.onResume(); return; }
        make();
        byte[] b = Files2.read(stateFile());
        if (b != null) {
            Bundle s = new Bundle();
            s.putByteArray(STATE, b);
            restoring = true;
            try { if (web.restoreState(s) != null) return; } catch (RuntimeException ignored) {}
            restoring = false;
        }
        web.loadUrl(url);
    }

    void saveState() {
        if (web == null || empty()) return;
        Bundle s = new Bundle();
        try { web.saveState(s); } catch (RuntimeException e) { return; }
        byte[] b = s.getByteArray(STATE);
        if (b != null && b.length <= MAX_STATE) Files2.write(stateFile(), b); else stateFile().delete();
    }

    /** Gives back everything the page uses. */
    void free() {
        if (web == null) return;
        saveState();
        drop();
        a.changed(this);
    }
    void drop() {
        WebView w = web;
        web = null;
        loading = false;
        if (w == null) return;
        a.detach(w);
        w.setWebChromeClient(null);
        w.setWebViewClient(new WebViewClient());
        w.stopLoading();
        w.destroy();
    }

    /** Leaves the front. Sound goes on playing; everything else that can pause does. */
    void hide() {
        hiddenAt = SystemClock.elapsedRealtime();
        WebView w = web;
        if (w != null) busy(b -> { if (!b.equals("media") && web == w && a.front != this) w.onPause(); });
    }

    // Runs in the page: is it playing sound, or has someone typed into it?
    private static final String WATCH = "(function(){if(window.__featherTyped===undefined){window.__featherTyped=0;"
        + "addEventListener('input',function(e){if(e.isTrusted)window.__featherTyped=1},true)}})()";
    private static final String BUSY = "(function(){try{var i,m=document.querySelectorAll('video,audio');"
        + "for(i=0;i<m.length;i++)if(!m[i].paused&&!m[i].ended&&!m[i].muted&&m[i].volume>0)return 'media';"
        + "if(window.__featherTyped){var f=document.querySelectorAll('input,textarea,[contenteditable]');"
        + "for(i=0;i<f.length;i++)if((f[i].value===undefined?f[i].textContent:/^(hidden|submit|button|checkbox|radio)$/.test(f[i].type)?'':f[i].value).trim())return 'typed'}"
        + "return document.querySelector('iframe')?'frame':''}catch(e){return ''}})()";

    /** "media", "typed" or "". Answers "" too when the page doesn't react within two seconds. */
    void busy(Consumer<String> then) {
        if (web == null) { then.accept(""); return; }
        boolean[] done = {false};
        Consumer<String> once = s -> { if (!done[0]) { done[0] = true; then.accept(s); } };
        web.evaluateJavascript(BUSY, r -> {
            String s = r == null ? "" : r.replace("\"", "");
            // A player inside a frame from another site can't be asked. If Android is playing something, assume it's this.
            if (s.equals("frame")) s = a.getSystemService(AudioManager.class).isMusicActive() ? "media" : "";
            once.accept(s.equals("null") ? "" : s);
        });
        a.main.postDelayed(() -> once.accept(""), 2000);
    }

    // ---------------------------------------------------------------- the web page

    @SuppressLint("SetJavaScriptEnabled")
    WebView make() {
        WebView w = web = new WebView(a);
        madeAt = SystemClock.elapsedRealtime();
        w.setBackgroundColor(a.getColor(R.color.bg)); // no white flash on a dark phone
        WebSettings s = w.getSettings();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);
        s.setSupportMultipleWindows(true);
        s.setJavaScriptCanOpenWindowsAutomatically(false); // no pop-ups without a tap
        s.setBuiltInZoomControls(true);
        s.setDisplayZoomControls(false);
        s.setUseWideViewPort(true);
        s.setLoadWithOverviewMode(true);
        s.setMediaPlaybackRequiresUserGesture(true);
        s.setMixedContentMode(WebSettings.MIXED_CONTENT_NEVER_ALLOW);
        s.setAllowFileAccess(false);
        s.setAllowContentAccess(false);
        s.setGeolocationEnabled(true);
        s.setUserAgentString(agent(WebSettings.getDefaultUserAgent(a), desktop));
        if (Build.VERSION.SDK_INT >= 33) s.setAlgorithmicDarkeningAllowed(a.app.set.darkPages);
        CookieManager.getInstance().setAcceptThirdPartyCookies(w, a.app.set.thirdPartyCookies);
        // When nothing is on screen, Android may take the engine back before it touches other apps. The tab reloads then.
        w.setRendererPriorityPolicy(WebView.RENDERER_PRIORITY_IMPORTANT, true);
        w.setWebViewClient(new Client());
        w.setWebChromeClient(new Chrome());
        w.setDownloadListener((u, ua, disposition, type, size) -> a.downloads.start(this, u, ua, disposition, type));
        w.setFindListener((at, n, last) -> { if (last && a.front == this) a.found(n == 0 ? 0 : at + 1, n); });
        w.setOnLongClickListener(v -> a.hold(this, w.getHitTestResult()));
        a.size(w);
        return w;
    }

    /** What the engine says about itself, minus "I'm a view inside an app" and the phone's exact model. */
    static String agent(String own, boolean desktop) {
        String s = own.replaceFirst("\\(Linux;[^)]*\\)", desktop ? "(X11; Linux x86_64)" : "(Linux; Android 10; K)").replace(" Version/4.0", "");
        if (desktop) s = s.replace(" Mobile Safari", " Safari");
        return s + " Feather/1.0";
    }

    private void visited(String u) {
        if (!Address.web(u) || a.app.incognito || failed != null) return;
        if (!restoring && !u.equals(recorded)) a.app.history.add(u, "", typed);
        recorded = u;
        restoring = false;
        typed = false;
    }

    private final class Client extends WebViewClient {
        @Override public boolean shouldOverrideUrlLoading(WebView v, WebResourceRequest r) {
            String u = r.getUrl().toString(), s = Address.scheme(u);
            if (s.equals("http") || s.equals("https") || s.equals("about") || s.equals("data") || s.equals("blob") || s.equals("javascript")) return false;
            if (r.isForMainFrame() && a.front == Tab.this) a.openOutside(Tab.this, u);
            return true;
        }
        @Override public void onPageStarted(WebView v, String u, Bitmap i) {
            if (web != v) return;
            loading = true;
            progress = 5;
            failed = null;
            crashed = false;
            if (!u.equals(url)) { icon = null; title = ""; }
            url = u;
            a.changed(Tab.this);
        }
        @Override public void onPageCommitVisible(WebView v, String u) {
            v.setBackgroundColor(0xffffffff); // what pages without a colour of their own expect; dark ones paint over it
            prepare(v);
        }
        @Override public void onPageFinished(WebView v, String u) {
            if (web != v) return;
            loading = false;
            url = v.getUrl() == null ? u : v.getUrl();
            prepare(v);
            a.changed(Tab.this);
        }
        private void prepare(WebView v) {
            v.evaluateJavascript(WATCH, null);
            if (desktop) v.evaluateJavascript("(function(){var m=document.querySelector('meta[name=viewport]');if(m)m.content='width=1100'})()", null);
        }
        @Override public void doUpdateVisitedHistory(WebView v, String u, boolean reload) {
            if (web != v) return;
            url = u;
            if (!reload) visited(u);
            a.changed(Tab.this);
        }
        @Override public void onReceivedError(WebView v, WebResourceRequest r, WebResourceError e) {
            if (web != v || !r.isForMainFrame() || e.getErrorCode() == ERROR_UNSUPPORTED_SCHEME) return;
            url = r.getUrl().toString();
            failed = why(e.getErrorCode());
            a.changed(Tab.this);
        }
        @Override public void onReceivedSslError(WebView v, SslErrorHandler h, SslError e) {
            h.cancel(); // no way past it, on purpose
            if (web != v || !e.getUrl().equals(url)) return;
            failed = "Its security certificate " + (e.hasError(SslError.SSL_EXPIRED) ? "has expired" : e.hasError(SslError.SSL_IDMISMATCH) ? "belongs to another site"
                : e.hasError(SslError.SSL_NOTYETVALID) ? "isn't valid yet. Check the date on your phone" : "isn't from anyone your phone trusts") + ". Someone could be pretending to be this site.";
            a.changed(Tab.this);
        }
        @Override public void onReceivedHttpAuthRequest(WebView v, HttpAuthHandler h, String host, String realm) {
            if (a.front == Tab.this) a.askLogin(h, host); else h.cancel();
        }
        @Override public boolean onRenderProcessGone(WebView v, RenderProcessGoneDetail d) {
            if (web != v) return true;
            boolean soon = SystemClock.elapsedRealtime() - madeAt < 10_000;
            saveState();
            drop();
            crashed = d.didCrash() && soon; // don't go round in circles with a page that takes the engine down
            if (crashed) failed = "This page stopped working.";
            a.engineGone(Tab.this);
            return true;
        }
    }
    private static String why(int code) {
        switch (code) {
            case WebViewClient.ERROR_HOST_LOOKUP: return "There's no site at this address, or your phone is offline.";
            case WebViewClient.ERROR_CONNECT: return "The site didn't accept the connection.";
            case WebViewClient.ERROR_TIMEOUT: return "The site took too long to answer.";
            case WebViewClient.ERROR_REDIRECT_LOOP: return "The site keeps sending you round in a circle. Clearing its cookies may help.";
            case WebViewClient.ERROR_UNSAFE_RESOURCE: return "Google Safe Browsing lists this page as dangerous.";
            case WebViewClient.ERROR_FAILED_SSL_HANDSHAKE: return "A safe connection to this site couldn't be made.";
            default: return "Your phone may be offline, or the site may have a problem.";
        }
    }

    private final class Chrome extends WebChromeClient {
        @Override public void onProgressChanged(WebView v, int p) { progress = p; if (a.front == Tab.this) a.progress(Tab.this); }
        @Override public void onReceivedTitle(WebView v, String t) {
            if (web != v || t == null || failed != null || !v.getUrl().equals(url)) return;
            title = t.equals(url) || Address.pretty(url).equals(t) ? "" : t;
            if (!a.app.incognito) a.app.history.title(url, title);
            a.changed(Tab.this);
        }
        @Override public void onReceivedIcon(WebView v, Bitmap b) {
            int most = Ui.dp(a, 32);
            icon = b.getWidth() <= most ? b : Bitmap.createScaledBitmap(b, most, most, true);
            a.icons.put(host(), icon);
            a.changed(Tab.this);
        }
        @Override public boolean onCreateWindow(WebView v, boolean dialog, boolean tapped, Message m) {
            if (!tapped) { a.say("A pop-up was blocked"); return false; }
            Tab t = a.add(Tab.this);
            t.url = "about:blank";
            ((WebView.WebViewTransport) m.obj).setWebView(t.make());
            m.sendToTarget();
            a.select(t);
            return true;
        }
        @Override public void onCloseWindow(WebView v) { if (parent >= 0) a.close(Tab.this); }
        @Override public void onShowCustomView(View v, CustomViewCallback c) { if (a.front == Tab.this) a.fullscreen(v, c); else c.onCustomViewHidden(); }
        @Override public void onHideCustomView() { a.fullscreen(null, null); }
        @Override public boolean onShowFileChooser(WebView v, ValueCallback<android.net.Uri[]> c, FileChooserParams p) { return a.pickFiles(c, p); }
        @Override public void onPermissionRequest(PermissionRequest r) { if (a.front == Tab.this) a.askSitePermission(r); else r.deny(); }
        @Override public void onGeolocationPermissionsShowPrompt(String origin, GeolocationPermissions.Callback c) {
            if (a.front == Tab.this) a.askLocation(origin, c); else c.invoke(origin, false, false);
        }
        @Override public boolean onConsoleMessage(ConsoleMessage m) { return true; } // keep pages out of the phone's log
        @Override public Bitmap getDefaultVideoPoster() { return Bitmap.createBitmap(1, 1, Bitmap.Config.ARGB_8888); }
    }

    // ---------------------------------------------------------------- between starts

    JSONObject json() throws JSONException {
        return new JSONObject().put("id", id).put("url", url).put("title", title).put("parent", parent).put("fromEmpty", fromEmpty).put("desktop", desktop);
    }
    static Tab from(BrowserActivity a, JSONObject j) {
        Tab t = new Tab(a, j.optInt("id"));
        t.url = j.optString("url");
        t.title = j.optString("title");
        t.parent = j.optInt("parent", -1);
        t.fromEmpty = j.optBoolean("fromEmpty");
        t.desktop = j.optBoolean("desktop");
        t.recorded = t.url;
        return t;
    }
}
