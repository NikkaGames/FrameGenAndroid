package ge.nikka.interp;

import android.app.Activity;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.Drawable;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

abstract class Page extends Activity {
    static final int BG = 0xff111719, CARD = 0xff1d272a, LINE = 0xff344247;
    static final int INK = 0xffeef5f2, MUTED = 0xffb0c0c0, MINT = 0xff9ce4ce;

    int dp(float n) { return Math.round(n * getResources().getDisplayMetrics().density); }

    LinearLayout column() {
        LinearLayout v = new LinearLayout(this);
        v.setOrientation(LinearLayout.VERTICAL);
        return v;
    }

    LinearLayout row() {
        LinearLayout v = new LinearLayout(this);
        v.setGravity(Gravity.CENTER_VERTICAL);
        return v;
    }

    GradientDrawable shape(int color, int radius) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(color);
        d.setCornerRadius(dp(radius));
        return d;
    }

    Drawable press(int color, int radius) {
        return new RippleDrawable(ColorStateList.valueOf(0x309ce4ce), shape(color, radius), null);
    }

    TextView type(String text, int size, int color, boolean medium) {
        TextView v = new TextView(this);
        v.setTextSize(size);
        v.setTextColor(color);
        v.setText(text);
        v.setTypeface(Typeface.create(medium ? "sans-serif-medium" : "sans-serif", Typeface.NORMAL));
        return v;
    }

    TextView action(String text, boolean fill) {
        TextView v = type(text, 14, MINT, true);
        v.setGravity(Gravity.CENTER);
        v.setMinHeight(dp(48));
        v.setPadding(dp(14), 0, dp(14), 0);
        v.setBackground(press(fill ? 0xff293c3b : CARD, 12));
        v.setFocusable(true);
        return v;
    }

    void gap(LinearLayout box, int size) { box.addView(new View(this), 1, dp(size)); }

    void rule(LinearLayout box) {
        View line = new View(this);
        line.setBackgroundColor(LINE);
        box.addView(line, -1, dp(1));
    }

    LinearLayout card(LinearLayout box, String heading) {
        TextView title = type(heading, 14, MUTED, true);
        title.setAccessibilityHeading(true);
        box.addView(title);
        gap(box, 8);
        LinearLayout view = column();
        view.setPadding(dp(16), dp(3), dp(16), dp(3));
        view.setBackground(shape(CARD, 18));
        box.addView(view);
        return view;
    }

    LinearLayout content(int maxWidth) {
        FrameLayout page = new FrameLayout(this);
        page.setBackgroundColor(BG);
        ScrollView scroll = new ScrollView(this);
        scroll.setVerticalScrollBarEnabled(false);
        scroll.setFillViewport(true);
        int width = Math.min(dp(maxWidth), getResources().getDisplayMetrics().widthPixels);
        page.addView(scroll, new FrameLayout.LayoutParams(width, -1, Gravity.TOP | Gravity.CENTER_HORIZONTAL));
        LinearLayout body = column();
        body.setPadding(dp(22), dp(22), dp(22), dp(24));
        scroll.addView(body);
        setContentView(page);
        return body;
    }
}
