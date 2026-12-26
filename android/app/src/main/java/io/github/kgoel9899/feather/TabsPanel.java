package io.github.kgoel9899.feather;

import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.BaseAdapter;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;

/** All tabs, and which of them use memory. A list and not small pictures: the pictures would cost memory too. */
final class TabsPanel extends Panel {
    private final TextView note;
    private final View free;
    private final ListView list;

    TabsPanel(BrowserActivity a) {
        super(a, "Tabs");
        if (a.app.incognito) title.setText("Incognito tabs");
        head.addView(Ui.button(a, R.drawable.ic_trash, "Close all tabs", v -> new android.app.AlertDialog.Builder(a)
            .setMessage(a.tabs.size() == 1 ? "Close this tab?" : "Close all " + a.tabs.size() + " tabs?").setNegativeButton("Keep them", null)
            .setPositiveButton("Close all", (d, w) -> { for (Tab t : new java.util.ArrayList<>(a.tabs)) if (t != a.front) a.close(t); a.close(a.front); a.closePanels(); }).show()));
        LinearLayout info = Ui.row(a);
        info.setPadding(Ui.dp(a, 16), Ui.dp(a, 8), Ui.dp(a, 8), Ui.dp(a, 8));
        info.setMinimumHeight(Ui.dp(a, 60));
        note = Ui.text(a, "", 14, R.color.dim);
        info.addView(note, Ui.lin(0, Ui.WRAP, 1));
        free = Ui.push(a, "Free them now", false, v -> a.freeBackground(true, this::refresh));
        info.addView(free, Ui.lin(Ui.WRAP, Ui.dp(a, 44), 0));
        addView(info);
        list = new ListView(a);
        list.setDivider(null);
        list.setAdapter(tabs);
        body(list);
        addView(Ui.rule(a));
        LinearLayout foot = Ui.row(a);
        foot.setPadding(Ui.dp(a, 12), Ui.dp(a, 8), Ui.dp(a, 12), Ui.dp(a, 8));
        foot.addView(Ui.push(a, "New tab", true, v -> { a.closePanels(); a.newTab(); }), Ui.lin(0, Ui.dp(a, 48), 1));
        if (!a.app.incognito) {
            LinearLayout.LayoutParams p = Ui.lin(0, Ui.dp(a, 48), 1);
            p.setMarginStart(Ui.dp(a, 10));
            foot.addView(Ui.push(a, "New incognito tab", false, v -> { a.closePanels(); a.incognito(null); }), p);
        }
        addView(foot);
        refresh();
        list.setSelection(Math.max(0, a.tabs.indexOf(a.front) - 2));
    }

    void refresh() {
        int live = 0, back = 0;
        for (Tab t : a.tabs) if (t.web != null) { live++; if (t != a.front) back++; }
        note.setText(live == 0 ? "No tab uses memory for a page." : live + " of " + a.tabs.size() + (a.tabs.size() == 1 ? " tab holds" : " tabs hold") + " a page in memory. The others load again when you pick them.");
        free.setVisibility(back > 0 ? VISIBLE : GONE);
        tabs.notifyDataSetChanged();
    }

    private final BaseAdapter tabs = new BaseAdapter() {
        @Override public int getCount() { return a.tabs.size(); }
        @Override public Object getItem(int i) { return a.tabs.get(i); }
        @Override public long getItemId(int i) { return a.tabs.get(i).id; }
        @Override public View getView(int i, View old, ViewGroup p) {
            Tab t = a.tabs.get(i);
            boolean on = t == a.front;
            LinearLayout outer = Ui.row(a);
            outer.setPadding(Ui.dp(a, 8), Ui.dp(a, 3), Ui.dp(a, 8), Ui.dp(a, 3));
            LinearLayout l = Ui.row(a);
            l.setBackground(Ui.press(a, on ? R.color.pill : 0, 14));
            l.setPadding(Ui.dp(a, 10), Ui.dp(a, 8), 0, Ui.dp(a, 8));
            l.addView(Home.badge(a, t.host(), 38), Ui.lin(Ui.dp(a, 38), Ui.dp(a, 38), 0));
            LinearLayout c = Ui.column(a);
            c.setPadding(Ui.dp(a, 12), 0, 0, 0);
            TextView n = Ui.line(a, t.name(), 15.5f, R.color.text);
            if (on) n.setTypeface(Ui.bold());
            c.addView(n);
            String state = on ? "in front" : t.empty() ? "no memory" : t.web == null ? "freed, no memory" : "in memory";
            c.addView(Ui.line(a, (t.empty() ? "" : t.host() + " · ") + state, 13, t.web != null && !on ? R.color.accent : R.color.dim));
            l.addView(c, Ui.lin(0, Ui.WRAP, 1));
            l.addView(Ui.button(a, R.drawable.ic_close, "Close " + t.name(), v -> { a.close(t); if (a.isFinishing()) return; refresh(); }));
            l.setOnClickListener(v -> { a.closePanels(); a.select(t); });
            outer.setGravity(Gravity.CENTER);
            outer.addView(l, Ui.lin(0, Ui.WRAP, 1));
            return outer;
        }
    };
}
