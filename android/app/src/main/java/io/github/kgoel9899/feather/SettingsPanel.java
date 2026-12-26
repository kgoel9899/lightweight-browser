package io.github.kgoel9899.feather;

import android.app.AlertDialog;
import android.graphics.Typeface;
import android.os.Build;
import android.text.InputType;
import android.view.View;
import android.webkit.CookieManager;
import android.webkit.GeolocationPermissions;
import android.webkit.WebStorage;
import android.webkit.WebView;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;
import java.util.function.Consumer;
import java.util.function.IntConsumer;

final class SettingsPanel extends Panel {
    private final LinearLayout l;
    private final Settings s;

    SettingsPanel(BrowserActivity a) {
        super(a, "Settings");
        s = a.app.set;
        ScrollView v = new ScrollView(a);
        l = Ui.column(a);
        l.setPadding(0, 0, 0, Ui.dp(a, 24));
        v.addView(l);
        body(v);

        group("Memory");
        pick("Free a background tab after", "It loads again, at the same place, when you pick it. Tabs that play sound or hold something you typed are left alone.",
            new int[] {1, 5, 15, 60, 0}, new String[] {"1 minute", "5 minutes", "15 minutes", "1 hour", "Only when there are too many"}, s.freeAfter, x -> s.freeAfter = x);
        pick("Background tabs to keep ready", "The ones you used last. More of them means faster switching and more memory.",
            new int[] {0, 1, 2, 4, 8, 50}, new String[] {"None", "1", "2", "4", "8", "All of them"}, s.keepReady, x -> s.keepReady = x);
        row("Always keep these sites ready", s.neverSleep.isEmpty() ? "For chat or music sites. None yet." : String.join(", ", s.neverSleep), x -> hosts((TextView) x));

        group("Search and privacy");
        String[] engines = new String[Settings.ENGINES.length];
        int[] n = new int[engines.length];
        for (int i = 0; i < n.length; i++) { n[i] = i; engines[i] = Settings.ENGINES[i][0]; }
        pick("Search engine", null, n, engines, s.engine, x -> s.engine = x);
        tick("Suggest searches as I type", "What you type in the address bar is sent to Google for suggestions. Never from incognito tabs.", s.suggest, x -> s.suggest = x);
        tick("Allow third-party cookies", "Some sign-ins need them. They also let advertisers follow you from site to site.", s.thirdPartyCookies, x -> {
            s.thirdPartyCookies = x;
            for (Tab t : a.tabs) if (t.web != null) CookieManager.getInstance().setAcceptThirdPartyCookies(t.web, x);
        });
        row("Clear browsing data", "History, cookies, stored files", x -> clear(a, null));

        group("Start and look");
        tick("Open the tabs from last time", "Only the tab in front loads. The others wait until you pick them.", s.restore, x -> s.restore = x);
        pick("Theme", null, new int[] {0, 1, 2}, new String[] {"Same as Android", "Light", "Dark"}, s.theme, x -> { s.theme = x; s.save(); a.recreate(); });
        if (Build.VERSION.SDK_INT >= 33) tick("Darken web pages", "When the dark theme is on. Pages that have a dark look of their own use that.", s.darkPages, x -> {
            s.darkPages = x;
            for (Tab t : a.tabs) if (t.web != null) t.web.getSettings().setAlgorithmicDarkeningAllowed(x);
        });
        row("Make Feather the default browser", "Links in other apps then open here. Android asks you to confirm.", x -> a.makeDefault());

        group("About");
        android.content.pm.PackageInfo e = WebView.getCurrentWebViewPackage();
        String version = "";
        try { version = a.getPackageManager().getPackageInfo(a.getPackageName(), 0).versionName; } catch (android.content.pm.PackageManager.NameNotFoundException ignored) {}
        row("Feather " + version, "Web engine: Android System WebView " + (e == null ? "" : e.versionName) + ". The Play Store keeps it up to date.", null);
    }

    private void group(String name) {
        TextView t = Ui.text(a, name, 14, R.color.accent);
        t.setTypeface(Ui.bold());
        t.setPadding(Ui.dp(a, 20), Ui.dp(a, 22), Ui.dp(a, 20), Ui.dp(a, 4));
        l.addView(t);
    }
    /** then gets the line with the detail, so that it can change it. */
    private LinearLayout row(String name, String detail, Consumer<View> then) {
        LinearLayout r = Ui.row(a), c = Ui.column(a);
        r.setMinimumHeight(Ui.dp(a, 60));
        r.setPadding(Ui.dp(a, 20), Ui.dp(a, 10), Ui.dp(a, 16), Ui.dp(a, 10));
        c.addView(Ui.text(a, name, 16, R.color.text));
        TextView d = Ui.text(a, detail == null ? "" : detail, 13.5f, R.color.dim);
        d.setTypeface(Typeface.DEFAULT);
        if (detail != null) c.addView(d);
        r.addView(c, Ui.lin(0, Ui.WRAP, 1));
        if (then != null) { r.setBackground(Ui.press(a, 0, 0)); r.setOnClickListener(v -> then.accept(d)); }
        l.addView(r);
        return r;
    }
    private void pick(String name, String detail, int[] values, String[] names, int now, IntConsumer set) {
        int[] at = {values.length - 1};
        for (int i = 0; i < values.length; i++) if (values[i] == now) at[0] = i;
        TextView[] value = {null};
        LinearLayout r = row(name, detail, x -> new AlertDialog.Builder(a).setTitle(name).setSingleChoiceItems(names, at[0], (d, i) -> {
            at[0] = i;
            value[0].setText(names[i]);
            d.dismiss();
            set.accept(values[i]);
            s.save();
        }).show());
        value[0] = Ui.text(a, names[at[0]], 14.5f, R.color.accent);
        value[0].setPadding(Ui.dp(a, 12), 0, 0, 0);
        value[0].setMaxWidth(Ui.dp(a, 130));
        value[0].setGravity(android.view.Gravity.END);
        r.addView(value[0]);
    }
    private void tick(String name, String detail, boolean on, Consumer<Boolean> set) {
        Switch w = new Switch(a);
        w.setChecked(on);
        w.setContentDescription(name);
        w.setPadding(Ui.dp(a, 12), 0, 0, 0);
        LinearLayout r = row(name, detail, x -> w.toggle());
        w.setOnCheckedChangeListener((x, y) -> { set.accept(y); s.save(); });
        r.addView(w);
    }
    private void hosts(TextView shown) {
        EditText e = a.field("example.com, mail.google.com", InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        e.setText(String.join(", ", s.neverSleep));
        e.setPadding(Ui.dp(a, 24), Ui.dp(a, 12), Ui.dp(a, 24), Ui.dp(a, 12));
        new AlertDialog.Builder(a).setTitle("Always keep these sites ready").setView(e).setNegativeButton("Cancel", null).setPositiveButton("Save", (d, w) -> {
            s.hosts(e.getText().toString());
            s.save();
            shown.setText(s.neverSleep.isEmpty() ? "None" : String.join(", ", s.neverSleep));
        }).show();
        a.keyboard(e, true);
    }

    static void clear(BrowserActivity a, Runnable then) {
        boolean[] what = {true, true, true};
        long[] ago = {3600, 86400, 604800, 0};
        String[] names = {"The last hour", "The last 24 hours", "The last 7 days", "All time"};
        new AlertDialog.Builder(a).setTitle("Clear browsing data")
            .setMultiChoiceItems(new String[] {"History", "Cookies and site data (signs you out)", "Stored pictures and files"}, what, (d, i, on) -> what[i] = on)
            .setNegativeButton("Cancel", null)
            .setPositiveButton("Clear", (d, w) -> {
                Runnable rest = () -> {
                    if (what[1]) { CookieManager.getInstance().removeAllCookies(null); WebStorage.getInstance().deleteAllData(); GeolocationPermissions.getInstance().clearAll(); }
                    if (what[2]) { WebView v = a.front.web != null ? a.front.web : new WebView(a); v.clearCache(true); if (v != a.front.web) v.destroy(); }
                    a.say("Cleared");
                    if (then != null) then.run();
                };
                if (!what[0]) { rest.run(); return; }
                new AlertDialog.Builder(a).setTitle("How much history?").setItems(names, (x, i) -> { a.app.history.clear(ago[i] == 0 ? 0 : History.now() - ago[i]); rest.run(); }).show();
            }).show();
    }
}
