package io.github.kgoel9899.feather;

import java.util.ArrayList;
import java.util.List;

/** Decides which background tabs give their memory back. No Android in here, so it can be tested anywhere. */
final class Saver {
    private Saver() {}
    static final long SETTLE = 10_000; // a tab you've only just left isn't freed for being one too many

    static final class Item {
        final int id; final long hiddenFor; final boolean kept;
        Item(int id, long hiddenFor, boolean kept) { this.id = id; this.hiddenFor = hiddenFor; this.kept = kept; }
    }

    /** background: the tabs that hold memory and aren't in front. tight: Android is short of memory. */
    static List<Integer> free(List<Item> background, int keepReady, long afterMs, boolean tight) {
        List<Item> l = new ArrayList<>();
        for (Item i : background) if (!i.kept) l.add(i);
        l.sort((a, b) -> Long.compare(a.hiddenFor, b.hiddenFor)); // the one used last comes first
        List<Integer> r = new ArrayList<>();
        for (int i = 0; i < l.size(); i++) {
            Item t = l.get(i);
            if (tight || (afterMs > 0 && t.hiddenFor >= afterMs) || (i >= keepReady && t.hiddenFor >= SETTLE)) r.add(t.id);
        }
        return r;
    }
}
