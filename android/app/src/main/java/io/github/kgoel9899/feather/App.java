package io.github.kgoel9899.feather;

import android.app.ActivityManager;
import android.app.Application;
import android.webkit.WebView;
import java.io.File;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** One per process: the normal browser and the incognito one. */
public final class App extends Application {
    boolean incognito;
    Settings set;
    History history;
    Bookmarks marks;
    final ExecutorService io = Executors.newFixedThreadPool(2);

    @Override public void onCreate() {
        super.onCreate();
        incognito = getProcessName().endsWith(":incognito");
        if (incognito) {
            wipeIncognito(); // left over if Android closed it last time
            WebView.setDataDirectorySuffix("incognito");
        } else if (!incognitoRuns()) wipeIncognito();
        set = new Settings(new File(getFilesDir(), "settings.json"));
        history = History.open(new File(getFilesDir(), "history.tsv"), !incognito);
        marks = new Bookmarks(new File(getFilesDir(), "bookmarks.json"));
    }

    private boolean incognitoRuns() {
        for (ActivityManager.RunningAppProcessInfo p : getSystemService(ActivityManager.class).getRunningAppProcesses())
            if (p.processName.endsWith(":incognito")) return true;
        return false;
    }
    /** The engine puts everything of the incognito process in folders with this name in them. */
    void wipeIncognito() {
        for (File dir : new File[] {getDataDir(), getCacheDir(), getCodeCacheDir()}) {
            File[] l = dir.listFiles((d, name) -> name.toLowerCase(java.util.Locale.ROOT).contains("incognito"));
            if (l != null) for (File f : l) Files2.delete(f);
        }
    }
}
