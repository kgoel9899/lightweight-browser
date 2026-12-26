package io.github.kgoel9899.feather;

import android.Manifest;
import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.app.SearchManager;
import android.app.role.RoleManager;
import android.content.ActivityNotFoundException;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.content.pm.ShortcutInfo;
import android.content.pm.ShortcutManager;
import android.content.res.ColorStateList;
import android.content.res.Configuration;
import android.graphics.Bitmap;
import android.graphics.Insets;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.Icon;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.print.PrintManager;
import android.text.InputType;
import android.util.LruCache;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.view.inputmethod.InputMethodManager;
import android.webkit.CookieManager;
import android.webkit.GeolocationPermissions;
import android.webkit.HttpAuthHandler;
import android.webkit.PermissionRequest;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebView;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.PopupWindow;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;
import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.function.Consumer;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** The browser window: toolbar, the page in front, and the panels over it. */
public class BrowserActivity extends Activity {
    static final String EXTRA_URL = "io.github.kgoel9899.feather.URL";
    private static final long TICK = 5_000;

    App app;
    final Handler main = new Handler(Looper.getMainLooper());
    final List<Tab> tabs = new ArrayList<>();
    final LruCache<String, Bitmap> icons = new LruCache<>(60);
    Tab front;
    Downloads downloads;
    private final List<JSONObject> closed = new ArrayList<>();
    private int nextId = 1;
    private boolean started, visible;

    private FrameLayout root, page, over;
    private LinearLayout column, bar, findBar;
    private ImageView pillIcon, reload;
    private TextView pillText, count;
    private View progress;
    private TextView findCount;
    private Home home;
    private View error;
    private TextView errorText;
    private PopupWindow menu;
    private View full;
    private WebChromeClient.CustomViewCallback fullDone;

    // ---------------------------------------------------------------- coming and going

    @Override protected void attachBaseContext(Context c) {
        super.attachBaseContext(c);
        int theme = ((App) c.getApplicationContext()).set.theme;
        if (theme == 0) return;
        Configuration o = new Configuration();
        o.uiMode = (c.getResources().getConfiguration().uiMode & ~Configuration.UI_MODE_NIGHT_MASK) | (theme == 2 ? Configuration.UI_MODE_NIGHT_YES : Configuration.UI_MODE_NIGHT_NO);
        applyOverrideConfiguration(o);
    }

    @Override protected void onCreate(Bundle saved) {
        super.onCreate(null);
        app = (App) getApplication();
        downloads = new Downloads(this);
        if (app.incognito) getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE); // no picture in the list of recent apps
        if (Build.VERSION.SDK_INT >= 30) getWindow().setDecorFitsSystemWindows(false);
        else getWindow().getDecorView().setSystemUiVisibility(getWindow().getDecorView().getSystemUiVisibility()
            | View.SYSTEM_UI_FLAG_LAYOUT_STABLE | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
        if (Build.VERSION.SDK_INT >= 33) getOnBackInvokedDispatcher().registerOnBackInvokedCallback(0, this::back);
        build();
        if (!app.incognito && app.set.restore) restore();
        boolean opened = open(getIntent());
        if (!opened && front == null) newTab();
    }
    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); open(i); }

    /** A link from another app, shared text, a shortcut, or a web search. */
    private boolean open(Intent i) {
        if (i == null || (i.getFlags() & Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY) != 0) return false;
        String action = String.valueOf(i.getAction()), u = null;
        if (i.hasExtra(EXTRA_URL) && app.incognito) u = i.getStringExtra(EXTRA_URL);
        else if (Intent.ACTION_VIEW.equals(action)) u = i.getDataString();
        else if (Intent.ACTION_WEB_SEARCH.equals(action)) u = i.getStringExtra(SearchManager.QUERY);
        else if (Intent.ACTION_SEND.equals(action)) u = sharedLink(i.getStringExtra(Intent.EXTRA_TEXT));
        i.setAction(null);
        if (u == null || u.trim().isEmpty()) return false;
        String to = Address.fix(u);
        if (to.isEmpty()) to = app.set.searchUrl(u.trim());
        if (!Address.web(to)) return false; // other apps may only hand over web addresses
        closePanels();
        Tab t = add(null);
        t.fromApp = Intent.ACTION_VIEW.equals(action);
        t.go(to, false);
        select(t);
        return true;
    }
    private static String sharedLink(String s) {
        if (s != null) for (String w : s.split("\\s+")) if (Address.web(w)) return w;
        return s;
    }

    @Override protected void onStart() {
        super.onStart();
        visible = true;
        app.set.refresh();
        app.marks.refresh();
        if (front != null && !front.crashed) { if (front.freed()) { front.wake(); attach(); } else if (front.web != null) front.web.onResume(); }
        changed(front);
        tick();
    }
    @Override protected void onStop() {
        super.onStop();
        visible = false;
        Tab f = front;
        if (f != null && f.web != null) { f.saveState(); f.busy(b -> { if (!visible && f.web != null && !b.equals("media")) f.web.onPause(); }); }
        save();
        CookieManager.getInstance().flush();
        if (app.incognito && isFinishing()) endIncognito();
    }
    @Override protected void onDestroy() {
        main.removeCallbacksAndMessages(null);
        for (Tab t : new ArrayList<>(tabs)) { if (!app.incognito) t.saveState(); t.drop(); }
        super.onDestroy();
        if (app.incognito && isFinishing()) endIncognito();
    }
    private void endIncognito() {
        app.wipeIncognito();
        main.postDelayed(() -> { app.wipeIncognito(); android.os.Process.killProcess(android.os.Process.myPid()); }, 300);
    }

    @Override public void onTrimMemory(int level) {
        super.onTrimMemory(level);
        // You've left the app, or Android is short of memory: only the tab in front stays.
        if (level >= TRIM_MEMORY_UI_HIDDEN || level == TRIM_MEMORY_RUNNING_LOW || level == TRIM_MEMORY_RUNNING_CRITICAL) freeBackground(true, null);
    }

    @Override public void onConfigurationChanged(Configuration c) {
        super.onConfigurationChanged(c);
        boolean night = (c.uiMode & Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES;
        if (night == builtNight) { if (home != null && home.getParent() != null) showFront(); return; }
        setTheme(R.style.Feather);
        lightBars(!night);
        build();
        showFront();
        changed(front);
    }
    private boolean builtNight;
    private void lightBars(boolean light) {
        View d = getWindow().getDecorView();
        int f = View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR;
        d.setSystemUiVisibility(light ? d.getSystemUiVisibility() | f : d.getSystemUiVisibility() & ~f);
    }

    // ---------------------------------------------------------------- the window

    private void build() {
        builtNight = !getResources().getBoolean(R.bool.light_bars);
        closePanels();
        if (page != null) page.removeAllViews();
        root = new FrameLayout(this);
        root.setBackgroundColor(getColor(R.color.side));
        column = Ui.column(this);
        root.addView(column, Ui.frame(Ui.FILL, Ui.FILL, 0));

        FrameLayout top = new FrameLayout(this);
        top.setBackgroundColor(getColor(R.color.side));
        top.addView(bar = toolbar());
        top.addView(findBar = findBar());
        column.addView(top, Ui.lin(Ui.FILL, Ui.dp(this, 56), 0));
        FrameLayout track = new FrameLayout(this);
        progress = new View(this);
        progress.setBackgroundColor(getColor(R.color.accent));
        progress.setPivotX(0);
        track.addView(progress, Ui.frame(Ui.FILL, Ui.FILL, 0));
        track.setBackgroundColor(getColor(R.color.line));
        column.addView(track, Ui.lin(Ui.FILL, Ui.dp(this, 2), 0));

        page = new FrameLayout(this);
        page.setBackgroundColor(getColor(R.color.bg));
        column.addView(page, Ui.lin(Ui.FILL, 0, 1));
        error = errorPage();
        home = new Home(this);

        over = new FrameLayout(this);
        over.setVisibility(View.GONE);
        root.addView(over, Ui.frame(Ui.FILL, Ui.FILL, 0));

        root.setOnApplyWindowInsetsListener((v, in) -> {
            int l, t, r, b;
            if (Build.VERSION.SDK_INT >= 30) {
                Insets i = in.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout() | WindowInsets.Type.ime());
                l = i.left; t = i.top; r = i.right; b = i.bottom;
            } else { l = in.getSystemWindowInsetLeft(); t = in.getSystemWindowInsetTop(); r = in.getSystemWindowInsetRight(); b = in.getSystemWindowInsetBottom(); }
            v.setPadding(l, t, r, b);
            return in.consumeSystemWindowInsets();
        });
        setContentView(root);
        root.requestApplyInsets();
    }

    private LinearLayout toolbar() {
        LinearLayout l = Ui.row(this);
        l.setPadding(Ui.dp(this, 10), 0, Ui.dp(this, 2), 0);
        LinearLayout pill = Ui.row(this);
        pill.setBackground(Ui.press(this, R.color.pill, 22));
        pill.setOnClickListener(v -> editAddress());
        pill.setOnLongClickListener(v -> { if (front.empty()) return false; copy(front.url); return true; });
        pill.setContentDescription("Address bar");
        pillIcon = Ui.icon(this, R.drawable.ic_search, R.color.dim);
        pillIcon.setOnClickListener(v -> { if (front.empty()) editAddress(); else siteInfo(); });
        pill.addView(pillIcon, Ui.lin(Ui.dp(this, 42), Ui.dp(this, 44), 0));
        pillText = Ui.line(this, "", 16, R.color.text);
        pill.addView(pillText, Ui.lin(0, Ui.WRAP, 1));
        reload = Ui.button(this, R.drawable.ic_reload, "Reload", v -> { if (front.loading && front.web != null) front.web.stopLoading(); else reload(front); });
        pill.addView(reload, Ui.lin(Ui.dp(this, 44), Ui.dp(this, 44), 0));
        l.addView(pill, Ui.lin(0, Ui.dp(this, 44), 1));

        FrameLayout tabsButton = new FrameLayout(this);
        tabsButton.setBackground(Ui.press(this, 0, 24));
        tabsButton.setOnClickListener(v -> show(new TabsPanel(this)));
        tabsButton.setOnLongClickListener(v -> { newTab(); return true; });
        count = Ui.text(this, "", 12, R.color.text);
        count.setTypeface(Ui.bold());
        count.setGravity(Gravity.CENTER);
        GradientDrawable g = new GradientDrawable();
        g.setCornerRadius(Ui.dp(this, 6));
        g.setStroke(Ui.dp(this, 1.8f), getColor(R.color.text));
        count.setBackground(g);
        count.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        tabsButton.addView(count, Ui.frame(Ui.dp(this, 22), Ui.dp(this, 22), Gravity.CENTER));
        l.addView(tabsButton, Ui.lin(Ui.dp(this, 48), Ui.dp(this, 48), 0));
        l.addView(Ui.button(this, R.drawable.ic_more, "Menu", this::openMenu));
        return l;
    }

    private View errorPage() {
        LinearLayout l = Ui.column(this);
        l.setGravity(Gravity.CENTER);
        l.setPadding(Ui.dp(this, 32), 0, Ui.dp(this, 32), 0);
        l.setBackgroundColor(getColor(R.color.bg));
        l.setClickable(true);
        TextView h = Ui.text(this, "This page can't be opened", 20, R.color.text);
        h.setTypeface(Ui.bold());
        h.setGravity(Gravity.CENTER);
        l.addView(h);
        errorText = Ui.text(this, "", 15, R.color.dim);
        errorText.setPadding(0, Ui.dp(this, 10), 0, Ui.dp(this, 22));
        errorText.setGravity(Gravity.CENTER);
        l.addView(errorText);
        l.addView(Ui.push(this, "Try again", true, v -> reload(front)), Ui.lin(Ui.WRAP, Ui.WRAP, 0));
        return l;
    }

    // ---------------------------------------------------------------- tabs

    File tabFolder() {
        File d = app.incognito ? new File(getDataDir(), "incognito_tabs") : new File(getFilesDir(), "tabs");
        d.mkdirs();
        return d;
    }

    Tab add(Tab from) {
        Tab t = new Tab(this, nextId++);
        t.stateFile().delete();
        if (from != null) { t.parent = from.id; t.desktop = from.desktop; tabs.add(tabs.indexOf(from) + 1, t); } else tabs.add(t);
        return t;
    }
    void newTab() {
        for (Tab t : tabs) if (t.empty()) { select(t); return; } // one empty tab is enough
        select(add(null));
    }
    void openIn(Tab from, String url, boolean show) {
        Tab t = add(from);
        t.go(url, false);
        if (show) select(t); else { t.hiddenAt = SystemClock.elapsedRealtime(); say("Opened in a new tab"); changed(front); }
    }
    void select(Tab t) {
        endFind();
        Tab was = front;
        front = t;
        if (was != null && was != t) { if (was.web != null) detach(was.web); was.hide(); }
        if (!t.crashed) t.wake();
        showFront();
        changed(t);
    }
    void close(Tab t) {
        int i = tabs.indexOf(t);
        if (i < 0) return;
        if (!t.empty() && !app.incognito) try { t.saveState(); closed.add(t.json().put("at", i)); if (closed.size() > 10) new File(tabFolder(), closed.remove(0).optInt("id") + ".state").delete(); } catch (JSONException ignored) {}
        tabs.remove(t);
        if (front == t) front = null;
        t.drop();
        if (app.incognito) t.stateFile().delete();
        if (front != null) { changed(front); return; }
        if (tabs.isEmpty() && app.incognito) { finishAndRemoveTask(); return; }
        Tab next = null;
        for (Tab x : tabs) if (x.id == t.parent) next = x;
        if (next == null && !tabs.isEmpty()) next = tabs.get(Math.min(i, tabs.size() - 1));
        select(next == null ? add(null) : next);
    }
    void reopen() {
        if (closed.isEmpty()) return;
        JSONObject j = closed.remove(closed.size() - 1);
        Tab t = Tab.from(this, j);
        tabs.add(Math.min(j.optInt("at"), tabs.size()), t);
        select(t);
    }
    boolean canReopen() { return !closed.isEmpty(); }

    void reload(Tab t) {
        t.crashed = false;
        if (t.empty()) return;
        t.failed = null;
        if (t.web == null) { t.wake(); showFront(); } else if (t.web.getUrl() == null || !t.web.getUrl().equals(t.url)) t.web.loadUrl(t.url); else t.web.reload();
        changed(t);
    }
    /** Android took the engine back, or a page brought it down. Every tab shares it, so each one hears of this. */
    void engineGone(Tab t) {
        if (t == front && visible && !t.crashed) main.post(() -> { if (t == front && t.freed() && visible) { t.wake(); showFront(); } });
        changed(t);
    }

    /** Something about a tab is different: show it if it can be seen, and remember it. */
    void changed(Tab t) {
        if (t == null || front == null || bar == null) return;
        if (t == front) {
            boolean e = t.empty();
            pillText.setText(e ? "Search or type an address" : Address.pretty(Address.web(t.url) ? t.url.substring(0, t.url.indexOf(t.host()) + t.host().length()) : t.url));
            pillText.setTextColor(getColor(e ? R.color.dim : R.color.text));
            boolean safe = t.url.startsWith("https://") && t.failed == null;
            pillIcon.setImageResource(e ? (app.incognito ? R.drawable.ic_incognito : R.drawable.ic_search) : safe ? R.drawable.ic_lock : R.drawable.ic_info);
            pillIcon.setImageTintList(ColorStateList.valueOf(getColor(e || safe ? R.color.dim : R.color.bad)));
            pillIcon.setContentDescription(e ? "Search" : safe ? "Site information, the connection is safe" : "Site information, the connection is not safe");
            reload.setVisibility(e ? View.GONE : View.VISIBLE);
            reload.setImageResource(t.loading ? R.drawable.ic_close : R.drawable.ic_reload);
            reload.setContentDescription(t.loading ? "Stop" : "Reload");
            progress(t);
            boolean bad = t.failed != null;
            if (bad) errorText.setText(t.failed);
            if (bad && error.getParent() == null) page.addView(error, Ui.frame(Ui.FILL, Ui.FILL, 0));
            if (!bad && error.getParent() != null) page.removeView(error);
        }
        count.setText(tabs.size() > 99 ? ":)" : String.valueOf(tabs.size()));
        ((View) count.getParent()).setContentDescription(tabs.size() == 1 ? "1 tab, switch tabs" : tabs.size() + " tabs, switch tabs");
        if (over.getChildCount() > 0 && over.getChildAt(over.getChildCount() - 1) instanceof TabsPanel) ((TabsPanel) over.getChildAt(over.getChildCount() - 1)).refresh();
        main.removeCallbacks(saver);
        main.postDelayed(saver, 1500);
    }
    private final Runnable saver = this::save;
    void progress(Tab t) {
        progress.setVisibility(t.loading ? View.VISIBLE : View.INVISIBLE);
        progress.animate().scaleX(Math.max(5, t.progress) / 100f).setDuration(120).start();
    }

    private void showFront() {
        page.removeAllViews();
        if (front.empty()) { home.fill(); page.addView(home, Ui.frame(Ui.FILL, Ui.FILL, 0)); } else attach();
    }
    private void attach() {
        if (front.web == null) return;
        if (front.web.getParent() != null) ((ViewGroup) front.web.getParent()).removeView(front.web);
        page.addView(front.web, 0, Ui.frame(Ui.FILL, Ui.FILL, 0));
        if (home.getParent() == page) page.removeView(home);
    }
    void detach(WebView w) { if (w.getParent() != null) ((ViewGroup) w.getParent()).removeView(w); }
    /** A page loading in the background needs a size, or it lays itself out for a screen of zero width. */
    void size(WebView w) {
        int x = page.getWidth(), y = page.getHeight();
        if (x == 0) return;
        w.measure(View.MeasureSpec.makeMeasureSpec(x, View.MeasureSpec.EXACTLY), View.MeasureSpec.makeMeasureSpec(y, View.MeasureSpec.EXACTLY));
        w.layout(0, 0, x, y);
    }

    // ---------------------------------------------------------------- memory

    private final Runnable ticker = this::tick;
    private void tick() {
        main.removeCallbacks(ticker);
        if (!visible) return;
        ActivityManager.MemoryInfo m = new ActivityManager.MemoryInfo();
        getSystemService(ActivityManager.class).getMemoryInfo(m);
        freeBackground(m.lowMemory, null);
        main.postDelayed(ticker, TICK);
    }
    /** Frees background tabs by the rules in Saver, or all of them. Tabs that play sound or hold typed text stay. */
    void freeBackground(boolean all, Runnable then) {
        long now = SystemClock.elapsedRealtime();
        List<Saver.Item> l = new ArrayList<>();
        for (Tab t : tabs) if (t != front && t.web != null) l.add(new Saver.Item(t.id, now - t.hiddenAt, app.set.awake(t.host())));
        List<Integer> ids = Saver.free(l, app.set.keepReady, app.set.freeAfter * 60_000L, all);
        int[] left = {ids.size()};
        boolean[] any = {false};
        if (ids.isEmpty() && then != null) then.run();
        for (Tab t : new ArrayList<>(tabs)) if (ids.contains(t.id)) t.busy(b -> {
            if (b.isEmpty() && t != front && t.web != null) { t.free(); any[0] = true; }
            if (--left[0] > 0) return;
            if (any[0]) tidy();
            if (then != null) then.run();
        });
    }
    /**
     * All pages share one engine process, and it holds on to what closed pages used until it next cleans up. Telling it
     * that memory is short makes it clean up now. Android's own signal goes the same way.
     */
    private void tidy() {
        long now = SystemClock.elapsedRealtime();
        if (visible && now - tidied < 30_000) return;
        tidied = now;
        main.postDelayed(() -> app.onTrimMemory(TRIM_MEMORY_RUNNING_CRITICAL), visible ? 1500 : 200);
    }
    private long tidied;

    // ---------------------------------------------------------------- between starts

    private File sessionFile() { return new File(getFilesDir(), "session.json"); }
    private void save() {
        if (app.incognito || !started) return;
        try {
            JSONArray a = new JSONArray();
            for (Tab t : tabs) if (!t.empty()) a.put(t.json());
            Files2.write(sessionFile(), new JSONObject().put("tabs", a).put("front", front == null || front.empty() ? -1 : front.id).toString());
        } catch (JSONException ignored) {}
    }
    private void restore() {
        try {
            JSONObject j = new JSONObject(Files2.text(sessionFile()));
            JSONArray a = j.getJSONArray("tabs");
            int f = j.optInt("front", -1);
            Tab was = null;
            for (int i = 0; i < a.length(); i++) {
                Tab t = Tab.from(this, a.getJSONObject(i));
                tabs.add(t);
                nextId = Math.max(nextId, t.id + 1);
                if (t.id == f) was = t;
            }
            boolean link = getIntent() != null && Intent.ACTION_VIEW.equals(getIntent().getAction());
            if (was != null && !link) select(was);
        } catch (JSONException ignored) {}
        // Files of tabs that are long gone.
        File[] l = tabFolder().listFiles();
        if (l != null) next: for (File x : l) { for (Tab t : tabs) if (x.equals(t.stateFile())) continue next; x.delete(); }
    }
    @Override protected void onPostCreate(Bundle b) { super.onPostCreate(b); started = true; }

    // ---------------------------------------------------------------- back

    @Override public void onBackPressed() { back(); }
    private void back() {
        if (full != null) { fullscreen(null, null); return; }
        if (menu != null) { menu.dismiss(); return; }
        if (over.getChildCount() > 0) {
            View v = over.getChildAt(over.getChildCount() - 1);
            if (!(v instanceof Panel) || !((Panel) v).back()) hide(v);
            return;
        }
        if (findBar.getVisibility() == View.VISIBLE) { endFind(); return; }
        Tab t = front;
        if (t.web != null && t.failed == null && t.web.canGoBack()) { t.web.goBack(); return; }
        if (t.failed != null && t.web != null && t.web.canGoBack()) { t.failed = null; t.web.goBack(); changed(t); return; }
        if (t.fromApp) { t.fromApp = false; moveTaskToBack(true); close(t); return; }
        for (Tab p : tabs) if (p.id == t.parent && !t.empty()) { close(t); return; }
        if (t.fromEmpty && !t.empty()) { empty(t); return; }
        moveTaskToBack(true);
    }
    /** The page is gone and the tab is a new tab again, which uses no memory. */
    void empty(Tab t) {
        t.drop();
        t.stateFile().delete();
        t.url = t.title = "";
        t.failed = null;
        t.icon = null;
        t.fromEmpty = false;
        showFront();
        changed(t);
    }
    @Override public boolean onKeyDown(int k, KeyEvent e) { // the shortcuts that make sense with a keyboard attached
        if (e.isCtrlPressed()) switch (k) {
            case KeyEvent.KEYCODE_T: if (e.isShiftPressed()) reopen(); else newTab(); return true;
            case KeyEvent.KEYCODE_W: close(front); return true;
            case KeyEvent.KEYCODE_L: editAddress(); return true;
            case KeyEvent.KEYCODE_R: reload(front); return true;
            case KeyEvent.KEYCODE_F: find(); return true;
            case KeyEvent.KEYCODE_TAB: select(tabs.get((tabs.indexOf(front) + (e.isShiftPressed() ? tabs.size() - 1 : 1)) % tabs.size())); return true;
            default:
        }
        return super.onKeyDown(k, e);
    }

    // ---------------------------------------------------------------- panels

    void show(View v) {
        endFind();
        if (menu != null) menu.dismiss();
        over.addView(v, Ui.frame(Ui.FILL, Ui.FILL, 0));
        over.setVisibility(View.VISIBLE);
        column.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS);
    }
    void hide(View v) {
        keyboard(v, false);
        over.removeView(v);
        if (over.getChildCount() == 0) { over.setVisibility(View.GONE); column.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_AUTO); }
        if (front != null && front.empty()) home.fill();
        changed(front);
    }
    void closePanels() {
        if (menu != null) menu.dismiss();
        if (over != null) while (over.getChildCount() > 0) hide(over.getChildAt(0));
    }
    void editAddress() { show(new Omnibox(this, front.empty() ? "" : front.url)); }
    /** From the address bar and the lists: open in the tab in front. */
    void go(String url, boolean typed) {
        closePanels();
        boolean was = front.empty();
        front.go(url, typed);
        if (was || front.web.getParent() == null) showFront();
        front.web.requestFocus();
    }
    void keyboard(View v, boolean on) {
        InputMethodManager m = getSystemService(InputMethodManager.class);
        if (on) { v.requestFocus(); v.postDelayed(() -> m.showSoftInput(v, 0), 60); } else m.hideSoftInputFromWindow(v.getWindowToken(), 0);
    }
    void say(String s) { Toast.makeText(this, s, Toast.LENGTH_SHORT).show(); }
    void copy(String s) {
        getSystemService(ClipboardManager.class).setPrimaryClip(ClipData.newPlainText("Address", s));
        if (Build.VERSION.SDK_INT < 33) say("Address copied"); // newer Android shows this itself
    }
    void share(String title, String url) {
        startActivity(Intent.createChooser(new Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_SUBJECT, title).putExtra(Intent.EXTRA_TEXT, url), null));
    }
    void incognito(String url) {
        if (app.incognito) { if (url == null) newTab(); else openIn(front, url, true); return; }
        Intent i = new Intent(this, IncognitoActivity.class).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        if (url != null) i.putExtra(EXTRA_URL, url);
        startActivity(i);
    }

    // ---------------------------------------------------------------- menu

    private LinearLayout menuBox;
    private void openMenu(View from) {
        Tab t = front;
        boolean p = !t.empty();
        menuBox = Ui.column(this);
        menuBox.setPadding(0, Ui.dp(this, 6), 0, Ui.dp(this, 8));
        LinearLayout quick = Ui.row(this);
        quick.setGravity(Gravity.CENTER);
        boolean fwd = t.web != null && t.web.canGoForward();
        app.marks.refresh();
        Bookmarks.Mark mark = p ? app.marks.byUrl(t.url) : null;
        quick(quick, R.drawable.ic_forward, "Forward", fwd, () -> t.web.goForward());
        quick(quick, mark != null ? R.drawable.ic_starred : R.drawable.ic_star, mark != null ? "Remove bookmark" : "Bookmark this page", p, () -> {
            if (mark != null) { app.marks.remove(mark.id); say("Bookmark removed"); } else { app.marks.add(app.marks.other, t.title, t.url); say("Bookmarked"); }
        });
        quick(quick, R.drawable.ic_share, "Share", p, () -> share(t.title, t.url));
        quick(quick, R.drawable.ic_search, "Find in page", p, this::find);
        menuBox.addView(quick);
        menuBox.addView(Ui.rule(this));
        item(R.drawable.ic_plus, "New tab", this::newTab);
        item(R.drawable.ic_incognito, "New incognito tab", () -> incognito(null));
        if (canReopen()) item(R.drawable.ic_reload, "Reopen closed tab", this::reopen);
        menuBox.addView(Ui.rule(this));
        item(R.drawable.ic_star, "Bookmarks", () -> show(new ListPanel(this, ListPanel.BOOKMARKS)));
        if (!app.incognito) item(R.drawable.ic_clock, "History", () -> show(new ListPanel(this, ListPanel.HISTORY)));
        item(R.drawable.ic_download, "Downloads", () -> show(new ListPanel(this, ListPanel.DOWNLOADS)));
        if (p) {
            menuBox.addView(Ui.rule(this));
            item(R.drawable.ic_desktop, t.desktop ? "Mobile site" : "Desktop site", () -> desktop(t));
            item(R.drawable.ic_print, "Print or save as PDF", () -> { if (t.web != null) getSystemService(PrintManager.class).print(t.name(), t.web.createPrintDocumentAdapter(t.name()), null); });
            if (!app.incognito) item(R.drawable.ic_home, "Add to Home screen", () -> pin(t));
        }
        if (!app.incognito) { menuBox.addView(Ui.rule(this)); item(R.drawable.ic_settings, "Settings", () -> show(new SettingsPanel(this))); }
        ScrollView s = new ScrollView(this);
        s.addView(menuBox);
        menu = new PopupWindow(s, Ui.dp(this, 272), Ui.WRAP, true);
        menu.setBackgroundDrawable(Ui.shape(this, R.color.bg, 16));
        menu.setElevation(Ui.dp(this, 10));
        s.setClipToOutline(true);
        menu.setOnDismissListener(() -> menu = null);
        menu.showAsDropDown(from, 0, -Ui.dp(this, 46), Gravity.END);
    }
    private void quick(LinearLayout to, int icon, String name, boolean on, Runnable r) {
        ImageView b = Ui.button(this, icon, name, v -> { menu.dismiss(); r.run(); });
        b.setEnabled(on);
        b.setAlpha(on ? 1 : 0.35f);
        to.addView(b, Ui.lin(0, Ui.dp(this, 50), 1));
    }
    private void item(int icon, String name, Runnable r) {
        LinearLayout l = Ui.row(this);
        l.setBackground(Ui.press(this, 0, 0));
        l.setOnClickListener(v -> { menu.dismiss(); r.run(); });
        l.addView(Ui.icon(this, icon, R.color.dim), Ui.lin(Ui.dp(this, 56), Ui.dp(this, 48), 0));
        l.addView(Ui.line(this, name, 15.5f, R.color.text), Ui.lin(0, Ui.WRAP, 1));
        menuBox.addView(l);
    }

    private void desktop(Tab t) {
        t.desktop = !t.desktop;
        if (t.web == null) return;
        t.web.getSettings().setUserAgentString(Tab.agent(android.webkit.WebSettings.getDefaultUserAgent(this), t.desktop));
        t.web.reload();
    }
    private void pin(Tab t) {
        ShortcutManager m = getSystemService(ShortcutManager.class);
        if (!m.isRequestPinShortcutSupported()) { say("Your home screen doesn't allow this"); return; }
        Icon i = t.icon != null ? Icon.createWithBitmap(t.icon) : Icon.createWithResource(this, R.mipmap.ic_launcher);
        m.requestPinShortcut(new ShortcutInfo.Builder(this, "pin-" + t.url.hashCode()).setShortLabel(t.name()).setIcon(i)
            .setIntent(new Intent(Intent.ACTION_VIEW, Uri.parse(t.url), this, BrowserActivity.class)).build(), null);
    }
    private void siteInfo() {
        Tab t = front;
        String h = t.host();
        boolean awake = app.set.awake(h);
        AlertDialog.Builder b = new AlertDialog.Builder(this).setTitle(h.isEmpty() ? t.url : h)
            .setMessage((t.url.startsWith("https://") ? "The connection is encrypted, so nobody on the way can read what you send."
                : "The connection isn't encrypted. Don't type passwords or card numbers here.") + (awake ? "\n\nThis site is always kept awake." : ""))
            .setPositiveButton("Close", null).setNeutralButton("Copy address", (d, w) -> copy(t.url));
        if (!app.incognito && !h.isEmpty()) b.setNegativeButton(awake ? "Let it be freed" : "Keep awake", (d, w) -> {
            if (awake) app.set.neverSleep.removeIf(x -> h.equals(x) || h.endsWith("." + x)); else app.set.neverSleep.add(h);
            app.set.save();
        });
        b.show();
    }

    /** A finger held on a link or a picture. */
    boolean hold(Tab t, WebView.HitTestResult r) {
        int k = r.getType();
        String x = r.getExtra();
        boolean link = k == WebView.HitTestResult.SRC_ANCHOR_TYPE || k == WebView.HitTestResult.SRC_IMAGE_ANCHOR_TYPE;
        boolean image = k == WebView.HitTestResult.IMAGE_TYPE || k == WebView.HitTestResult.SRC_IMAGE_ANCHOR_TYPE;
        if ((!link && !image) || x == null) return false;
        if (k == WebView.HitTestResult.SRC_IMAGE_ANCHOR_TYPE) { // x is the picture; the link has to be asked for
            android.os.Message m = new Handler(Looper.getMainLooper(), g -> { holdMenu(t, g.getData().getString("url"), x); return true; }).obtainMessage();
            t.web.requestFocusNodeHref(m);
        } else holdMenu(t, link ? x : null, image ? x : null);
        return true;
    }
    private void holdMenu(Tab t, String link, String image) {
        List<String> names = new ArrayList<>();
        List<Runnable> acts = new ArrayList<>();
        if (link != null && Address.web(link)) {
            names.add("Open in a new tab"); acts.add(() -> openIn(t, link, false));
            names.add("Open in incognito"); acts.add(() -> incognito(link));
        }
        if (link != null) {
            names.add("Copy link address"); acts.add(() -> copy(link));
            names.add("Share link"); acts.add(() -> share("", link));
            if (Address.web(link)) { names.add("Download link"); acts.add(() -> downloads.start(t, link, null, null, null)); }
        }
        if (image != null) {
            if (Address.web(image)) { names.add("Open picture in a new tab"); acts.add(() -> openIn(t, image, true)); }
            names.add("Download picture"); acts.add(() -> downloads.start(t, image, null, null, "image/*"));
        }
        if (names.isEmpty()) return;
        new AlertDialog.Builder(this).setTitle(Address.pretty(link != null ? link : image.startsWith("data:") ? "Picture" : image)).setItems(names.toArray(new String[0]), (d, i) -> acts.get(i).run()).show();
    }

    // ---------------------------------------------------------------- find in page

    private EditText findText;
    private LinearLayout findBar() {
        LinearLayout l = Ui.row(this);
        l.setBackgroundColor(getColor(R.color.side));
        l.setPadding(Ui.dp(this, 16), 0, Ui.dp(this, 2), 0);
        l.setVisibility(View.GONE);
        findText = field("Find in page", InputType.TYPE_CLASS_TEXT);
        findText.addTextChangedListener(new Typed(s -> { if (front.web == null || findBar.getVisibility() != View.VISIBLE) return; if (s.isEmpty()) { front.web.clearMatches(); findCount.setText(""); } else front.web.findAllAsync(s); }));
        findText.setOnEditorActionListener((v, a, e) -> { if (front.web != null) front.web.findNext(true); keyboard(findText, false); return true; });
        l.addView(findText, Ui.lin(0, Ui.WRAP, 1));
        findCount = Ui.text(this, "", 13, R.color.dim);
        l.addView(findCount);
        l.addView(Ui.button(this, R.drawable.ic_up, "Previous match", v -> { if (front.web != null) front.web.findNext(false); }));
        l.addView(Ui.button(this, R.drawable.ic_down, "Next match", v -> { if (front.web != null) front.web.findNext(true); }));
        l.addView(Ui.button(this, R.drawable.ic_close, "Close find", v -> endFind()));
        return l;
    }
    EditText field(String hint, int type) {
        EditText e = new EditText(this);
        e.setHint(hint);
        e.setHintTextColor(getColor(R.color.dim));
        e.setTextColor(getColor(R.color.text));
        e.setTextSize(16);
        e.setSingleLine();
        e.setInputType(type);
        e.setBackground(null);
        e.setImeOptions(e.getImeOptions() | (app.incognito ? android.view.inputmethod.EditorInfo.IME_FLAG_NO_PERSONALIZED_LEARNING : 0) | android.view.inputmethod.EditorInfo.IME_FLAG_NO_EXTRACT_UI);
        return e;
    }
    void find() {
        if (front.web == null) return;
        findBar.setVisibility(View.VISIBLE);
        findText.setText("");
        keyboard(findText, true);
    }
    void found(int at, int of) { findCount.setText(at + " of " + of); findCount.setContentDescription("Match " + at + " of " + of); }
    private void endFind() {
        if (findBar == null || findBar.getVisibility() != View.VISIBLE) return;
        findBar.setVisibility(View.GONE);
        keyboard(findText, false);
        if (front != null && front.web != null) front.web.clearMatches();
    }

    // ---------------------------------------------------------------- video over the whole screen

    void fullscreen(View v, WebChromeClient.CustomViewCallback c) {
        if (full != null) { root.removeView(full); full = null; if (fullDone != null) fullDone.onCustomViewHidden(); fullDone = null; }
        boolean on = v != null;
        column.setImportantForAccessibility(on ? View.IMPORTANT_FOR_ACCESSIBILITY_NO_HIDE_DESCENDANTS : View.IMPORTANT_FOR_ACCESSIBILITY_AUTO);
        if (on) { full = v; fullDone = c; v.setBackgroundColor(0xff000000); root.addView(v, Ui.frame(Ui.FILL, Ui.FILL, 0)); }
        if (Build.VERSION.SDK_INT >= 30) {
            WindowInsetsController w = getWindow().getInsetsController();
            if (w != null) {
                w.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                if (on) w.hide(WindowInsets.Type.systemBars()); else w.show(WindowInsets.Type.systemBars());
            }
        } else {
            View d = getWindow().getDecorView();
            int f = View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY;
            d.setSystemUiVisibility(on ? d.getSystemUiVisibility() | f : d.getSystemUiVisibility() & ~f);
        }
        if (on) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON); else getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    }

    // ---------------------------------------------------------------- asking

    /** tel:, mailto:, upi:, intent: and the rest belong to other apps. Always ask before leaving. */
    void openOutside(Tab t, String u) {
        Intent i;
        String fallback = null;
        try {
            if (Address.scheme(u).equals("intent")) {
                i = Intent.parseUri(u, Intent.URI_INTENT_SCHEME);
                fallback = i.getStringExtra("browser_fallback_url");
                // A page may name an app, but never one of its inner parts, and may not lend out our rights.
                i.setComponent(null);
                i.setSelector(null);
                i.setFlags(0);
                if (i.getExtras() != null) i.replaceExtras((Bundle) null);
            } else i = new Intent(Intent.ACTION_VIEW, Uri.parse(u));
        } catch (java.net.URISyntaxException e) { return; }
        i.addCategory(Intent.CATEGORY_BROWSABLE);
        i.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        String back = fallback != null && Address.web(fallback) ? fallback : null;
        new AlertDialog.Builder(this).setTitle("Open another app?").setMessage(t.host() + " wants to open another app on your phone.")
            .setNegativeButton("Stay here", null)
            .setPositiveButton("Open", (d, w) -> {
                try { startActivity(i); } catch (ActivityNotFoundException | SecurityException e) {
                    if (back != null && t.web != null) t.web.loadUrl(back); else say("No app on this phone can open it");
                }
            }).show();
    }

    void askLogin(HttpAuthHandler h, String host) {
        LinearLayout l = Ui.column(this);
        l.setPadding(Ui.dp(this, 24), Ui.dp(this, 8), Ui.dp(this, 24), 0);
        EditText name = field("User name", InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD);
        EditText pass = field("Password", InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD);
        l.addView(name);
        l.addView(pass);
        new AlertDialog.Builder(this).setTitle("Sign in to " + host).setView(l).setOnCancelListener(d -> h.cancel()).setNegativeButton("Cancel", (d, w) -> h.cancel())
            .setPositiveButton("Sign in", (d, w) -> h.proceed(name.getText().toString(), pass.getText().toString())).show();
    }

    private static final int FILES = 1, PERMISSION = 2;
    private ValueCallback<Uri[]> files;
    private Consumer<Boolean> granted;
    Consumer<Uri> picked;

    boolean pickFiles(ValueCallback<Uri[]> c, WebChromeClient.FileChooserParams p) {
        if (files != null) files.onReceiveValue(null);
        files = c;
        Intent i = p.createIntent();
        if (p.getMode() == WebChromeClient.FileChooserParams.MODE_OPEN_MULTIPLE) i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        List<String> types = new ArrayList<>();
        for (String s : p.getAcceptTypes()) if (s.contains("/")) types.add(s);
        if (types.size() > 1) i.setType("*/*").putExtra(Intent.EXTRA_MIME_TYPES, types.toArray(new String[0]));
        try { startActivityForResult(i, FILES); } catch (ActivityNotFoundException e) { files = null; return false; }
        return true;
    }
    void pickDocument(Intent i, Consumer<Uri> then) {
        picked = then;
        try { startActivityForResult(i, 3); } catch (ActivityNotFoundException e) { say("No app on this phone can do that"); }
    }
    @Override protected void onActivityResult(int code, int result, Intent data) {
        if (code == FILES && files != null) {
            Uri[] r = null;
            if (result == RESULT_OK && data != null) {
                ClipData c = data.getClipData();
                if (c != null) { r = new Uri[c.getItemCount()]; for (int k = 0; k < r.length; k++) r[k] = c.getItemAt(k).getUri(); }
                else if (data.getData() != null) r = new Uri[] {data.getData()};
            }
            if (r != null) for (Uri u : r) if (!"content".equals(u.getScheme())) r = null; // never one of our own files
            files.onReceiveValue(r);
            files = null;
        } else if (code == 3 && picked != null) {
            if (result == RESULT_OK && data != null && data.getData() != null) picked.accept(data.getData());
            picked = null;
        } else super.onActivityResult(code, result, data);
    }

    /** Android's own permission, if it hasn't been given yet. */
    void need(List<String> permissions, Consumer<Boolean> then) {
        List<String> l = new ArrayList<>();
        for (String p : permissions) if (checkSelfPermission(p) != PackageManager.PERMISSION_GRANTED) l.add(p);
        if (l.isEmpty()) { then.accept(true); return; }
        if (granted != null) granted.accept(false);
        granted = then;
        requestPermissions(l.toArray(new String[0]), PERMISSION);
    }
    @Override public void onRequestPermissionsResult(int code, String[] p, int[] r) {
        if (code != PERMISSION || granted == null) return;
        boolean ok = false;
        for (int x : r) ok |= x == PackageManager.PERMISSION_GRANTED;
        Consumer<Boolean> g = granted;
        granted = null;
        g.accept(ok);
    }
    void askSitePermission(PermissionRequest r) {
        List<String> android = new ArrayList<>(), names = new ArrayList<>(), give = new ArrayList<>();
        for (String s : r.getResources()) {
            if (s.equals(PermissionRequest.RESOURCE_VIDEO_CAPTURE)) { android.add(Manifest.permission.CAMERA); names.add("camera"); give.add(s); }
            if (s.equals(PermissionRequest.RESOURCE_AUDIO_CAPTURE)) { android.add(Manifest.permission.RECORD_AUDIO); names.add("microphone"); give.add(s); }
            if (s.equals(PermissionRequest.RESOURCE_PROTECTED_MEDIA_ID)) give.add(s); // films and music with copy protection
        }
        if (names.isEmpty()) { if (give.isEmpty()) r.deny(); else r.grant(give.toArray(new String[0])); return; }
        ask(Address.host(r.getOrigin().toString() + "/") + " wants to use your " + String.join(" and ", names), yes -> {
            if (!yes) { r.deny(); return; }
            need(android, ok -> { if (ok) r.grant(give.toArray(new String[0])); else r.deny(); });
        });
    }
    void askLocation(String origin, GeolocationPermissions.Callback c) {
        ask(Address.host(origin + "/") + " wants to know where you are", yes -> {
            if (!yes) { c.invoke(origin, false, false); return; }
            List<String> l = new ArrayList<>();
            l.add(Manifest.permission.ACCESS_COARSE_LOCATION);
            l.add(Manifest.permission.ACCESS_FINE_LOCATION);
            need(l, ok -> c.invoke(origin, ok, false));
        });
    }
    private void ask(String what, Consumer<Boolean> then) {
        new AlertDialog.Builder(this).setMessage(what).setOnCancelListener(d -> then.accept(false)).setNegativeButton("Block", (d, w) -> then.accept(false)).setPositiveButton("Allow", (d, w) -> then.accept(true)).show();
    }
    void makeDefault() {
        if (Build.VERSION.SDK_INT >= 29) {
            RoleManager m = getSystemService(RoleManager.class);
            if (m.isRoleHeld(RoleManager.ROLE_BROWSER)) say("Feather is already your default browser"); else startActivityForResult(m.createRequestRoleIntent(RoleManager.ROLE_BROWSER), 4);
        } else startActivity(new Intent(android.provider.Settings.ACTION_MANAGE_DEFAULT_APPS_SETTINGS));
    }
}
