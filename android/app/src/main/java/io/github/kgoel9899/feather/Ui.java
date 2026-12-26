package io.github.kgoel9899.feather;

import android.content.Context;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.text.TextUtils;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.TextView;

/** The few building blocks every screen is made of. */
final class Ui {
    private Ui() {}
    static final int FILL = ViewGroup.LayoutParams.MATCH_PARENT, WRAP = ViewGroup.LayoutParams.WRAP_CONTENT;

    static int dp(Context c, float v) { return Math.round(v * c.getResources().getDisplayMetrics().density); }
    static LinearLayout.LayoutParams lin(int w, int h, float weight) { return new LinearLayout.LayoutParams(w, h, weight); }
    static FrameLayout.LayoutParams frame(int w, int h, int gravity) { return new FrameLayout.LayoutParams(w, h, gravity); }

    static LinearLayout row(Context c) {
        LinearLayout l = new LinearLayout(c);
        l.setGravity(Gravity.CENTER_VERTICAL);
        return l;
    }
    static LinearLayout column(Context c) {
        LinearLayout l = new LinearLayout(c);
        l.setOrientation(LinearLayout.VERTICAL);
        return l;
    }
    static TextView text(Context c, CharSequence s, float sp, int color) {
        TextView t = new TextView(c);
        t.setText(s);
        t.setTextSize(TypedValue.COMPLEX_UNIT_SP, sp);
        t.setTextColor(c.getColor(color));
        return t;
    }
    static TextView line(Context c, CharSequence s, float sp, int color) {
        TextView t = text(c, s, sp, color);
        t.setSingleLine();
        t.setEllipsize(TextUtils.TruncateAt.END);
        return t;
    }
    static Typeface bold() { return Typeface.create("sans-serif-medium", Typeface.NORMAL); }

    static Drawable shape(Context c, int color, float radius) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(c.getColor(color));
        g.setCornerRadius(dp(c, radius));
        return g;
    }
    /** A shape that shows when it's pressed. */
    static Drawable press(Context c, int color, float radius) {
        return new RippleDrawable(ColorStateList.valueOf(c.getColor(R.color.dim) & 0x33ffffff), color == 0 ? null : shape(c, color, radius), shape(c, R.color.text, radius));
    }
    static ImageView icon(Context c, int drawable, int color) {
        ImageView i = new ImageView(c);
        i.setImageResource(drawable);
        i.setImageTintList(ColorStateList.valueOf(c.getColor(color)));
        i.setScaleType(ImageView.ScaleType.CENTER);
        return i;
    }
    /** 48 dp, the size Android asks for so that a finger can hit it. */
    static ImageView button(Context c, int drawable, String name, View.OnClickListener l) {
        ImageView i = icon(c, drawable, R.color.text);
        i.setBackground(press(c, 0, 24));
        i.setContentDescription(name);
        i.setTooltipText(name);
        i.setOnClickListener(l);
        i.setLayoutParams(lin(dp(c, 48), dp(c, 48), 0));
        return i;
    }
    static TextView push(Context c, String name, boolean main, View.OnClickListener l) {
        TextView t = text(c, name, 14.5f, main ? R.color.on_accent : R.color.text);
        t.setTypeface(bold());
        t.setGravity(Gravity.CENTER);
        t.setMinHeight(dp(c, 48));
        t.setPadding(dp(c, 18), 0, dp(c, 18), 0);
        t.setBackground(press(c, main ? R.color.accent : R.color.pill, 24));
        t.setOnClickListener(l);
        return t;
    }
    static View rule(Context c) {
        View v = new View(c);
        v.setBackgroundColor(c.getColor(R.color.line));
        v.setLayoutParams(lin(FILL, Math.max(1, dp(c, 0.7f)), 0));
        return v;
    }
}
