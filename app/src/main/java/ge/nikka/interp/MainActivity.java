package ge.nikka.interp;

import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.Typeface;
import android.os.Build;
import android.os.Bundle;
import android.text.TextUtils;
import android.view.Display;
import android.view.Gravity;
import android.view.View;
import android.widget.Button;
import android.widget.CompoundButton;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.Switch;
import android.widget.TextView;
import java.util.ArrayList;
import java.util.TreeMap;

public class MainActivity extends Page {
    static final int MAX = 0, NATIVE = -1, LOW_EDGE = 960, HUD_SIZE = 100;
    private SharedPreferences prefs;
    private String app;
    private TextView name, pkg, output, res, hud, status;
    private ImageView icon;
    private Button launch, stop;
    private Switch npu;
    private TextView chip;
    private boolean probing;

    static float target(Display.Mode mode) { return Math.min(185f, mode.getRefreshRate()); }

    static TreeMap<Integer, Display.Mode> modes(Display display, int fps) {
        TreeMap<Integer, Display.Mode> result = new TreeMap<Integer, Display.Mode>();
        Display.Mode active = display.getMode();
        for (Display.Mode m : display.getSupportedModes()) {
            if (m.getPhysicalWidth() != active.getPhysicalWidth() || m.getPhysicalHeight() != active.getPhysicalHeight()) continue;
            int hz = Math.round(target(m));
            if (hz <= fps) continue;
            Display.Mode prior = result.get(hz);
            if (prior == null || Math.abs(m.getRefreshRate() - hz) < Math.abs(prior.getRefreshRate() - hz)) result.put(hz, m);
        }
        return result;
    }

    private TextView setting(LinearLayout group, String label, View.OnClickListener open) {
        LinearLayout line = row();
        line.setMinimumHeight(dp(58));
        TextView left = type(label, 15, INK, true);
        line.addView(left, new LinearLayout.LayoutParams(0, -2, 1));
        TextView value = type("", 14, open == null ? MUTED : MINT, true);
        value.setGravity(Gravity.END);
        line.addView(value);
        if (open != null) {
            line.setBackground(press(CARD, 8));
            line.setOnClickListener(open);
            line.setFocusable(true);
        }
        group.addView(line);
        return value;
    }

    private Button button(String title, boolean primary) {
        Button b = new Button(this);
        b.setAllCaps(false);
        b.setText(title);
        b.setTextSize(16);
        b.setTextColor(primary ? 0xff102d25 : MINT);
        b.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        b.setStateListAnimator(null);
        b.setBackground(press(primary ? MINT : CARD, 15));
        return b;
    }

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (Build.VERSION.SDK_INT >= 34) PlaySvc.channel(this);
        prefs = getSharedPreferences("options", MODE_PRIVATE);
        app = Target.name(prefs.getString("app", RootSide.GAME));
        int width = getResources().getDisplayMetrics().widthPixels;
        boolean wide = width >= dp(680) && width > getResources().getDisplayMetrics().heightPixels;
        LinearLayout body = content(wide ? 940 : 580);
        LinearLayout bar = row();
        TextView title = type("FrameGenAndroid", width < dp(360) ? 24 : 28, INK, true);
        title.setLetterSpacing(-0.025f);
        title.setAccessibilityHeading(true);
        bar.addView(title, new LinearLayout.LayoutParams(0, -2, 1));
        TextView about = action("About", false);
        about.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) {
                startActivity(new Intent(MainActivity.this, About.class));
                overridePendingTransition(R.anim.page_in, android.R.anim.fade_out);
            }
        });
        bar.addView(about);
        body.addView(bar);
        gap(body, 20);
        LinearLayout apps = body, opts = body;
        if (wide) {
            LinearLayout cols = new LinearLayout(this);
            cols.setBaselineAligned(false);
            body.addView(cols);
            apps = column();
            opts = column();
            cols.addView(apps, new LinearLayout.LayoutParams(0, -2, 1));
            cols.addView(new View(this), dp(20), 1);
            cols.addView(opts, new LinearLayout.LayoutParams(0, -2, 1));
        }

        LinearLayout target = card(apps, "Target app");
        LinearLayout appRow = row();
        appRow.setMinimumHeight(dp(85));
        appRow.setBackground(press(CARD, 12));
        icon = new ImageView(this);
        appRow.addView(icon, dp(46), dp(46));
        LinearLayout names = column();
        names.setPadding(dp(12), 0, dp(6), 0);
        name = type("", 18, INK, true);
        pkg = type("", 12, MUTED, false);
        name.setSingleLine(true);
        name.setEllipsize(TextUtils.TruncateAt.END);
        pkg.setSingleLine(true);
        pkg.setEllipsize(TextUtils.TruncateAt.MIDDLE);
        names.addView(name);
        names.addView(pkg);
        appRow.addView(names, new LinearLayout.LayoutParams(0, -2, 1));
        TextView change = action("Change", true);
        View.OnClickListener pick = new View.OnClickListener() {
            public void onClick(View v) { new AppPick(MainActivity.this, app).open(); }
        };
        change.setOnClickListener(pick);
        appRow.addView(change);
        appRow.setOnClickListener(pick);
        target.addView(appRow);

        if (!wide) gap(body, 20);
        LinearLayout render = card(opts, "Frame generation");
        setting(render, "Input rate", null).setText("Auto-detect");
        rule(render);
        output = setting(render, "Output rate", new View.OnClickListener() {
            public void onClick(View v) { choices(true); }
        });
        rule(render);
        res = setting(render, "Capture resolution", new View.OnClickListener() {
            public void onClick(View v) { choices(false); }
        });
        rule(render);
        npu = new Switch(this);
        npu.setText("NPU acceleration");
        npu.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        npu.setTextColor(INK);
        npu.setTextSize(15);
        npu.setMinHeight(dp(48));
        npu.setEnabled(false);
        npu.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
            public void onCheckedChanged(CompoundButton button, boolean on) {
                if (button.isEnabled()) prefs.edit().putBoolean("npu", on).apply();
            }
        });
        render.addView(npu, -1, -2);
        chip = type("", 13, MUTED, false);
        chip.setPadding(0, 0, 0, dp(10));
        render.addView(chip);

        gap(opts, 20);
        LinearLayout overlay = card(opts, "Performance HUD");
        hud = setting(overlay, "Overlay scale", null);
        final SeekBar slider = new SeekBar(this);
        slider.setContentDescription("Performance HUD scale");
        slider.setMax(7);
        int pct = prefs.getInt("overlay", HUD_SIZE);
        int step = pct == 0 ? 0 : Math.max(1, Math.min(7, pct / 25 - 1));
        slider.setProgress(step);
        slider.setMinimumHeight(dp(42));
        slider.setPadding(dp(9), 0, dp(9), dp(8));
        hud.setText(scale(step));
        slider.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            public void onProgressChanged(SeekBar bar, int step, boolean user) {
                hud.setText(scale(step));
                if (user) prefs.edit().putInt("overlay", step == 0 ? 0 : (step + 1) * 25).apply();
            }
            public void onStartTrackingTouch(SeekBar bar) { bar.getParent().requestDisallowInterceptTouchEvent(true); }
            public void onStopTrackingTouch(SeekBar bar) { bar.getParent().requestDisallowInterceptTouchEvent(false); }
        });
        overlay.addView(slider, -1, dp(42));
        gap(apps, 24);
        launch = button("Launch with frame generation", true);
        launch.setOnClickListener(new View.OnClickListener() {
            public void onClick(View view) { launch(); }
        });
        apps.addView(launch, -1, dp(52));
        stop = button("End session", false);
        LinearLayout.LayoutParams stopBox = new LinearLayout.LayoutParams(-1, dp(48));
        stopBox.topMargin = dp(8);
        apps.addView(stop, stopBox);
        stop.setOnClickListener(new View.OnClickListener() {
            public void onClick(View view) {
                stopService(new Intent(MainActivity.this, PlaySvc.class));
                session(false);
            }
        });
        status = type("", 13, MUTED, false);
        status.setGravity(Gravity.CENTER);
        status.setPadding(0, dp(10), 0, 0);
        apps.addView(status);
        if (state == null) {
            body.setAlpha(0f);
            body.setTranslationY(dp(8));
            body.animate().alpha(1f).translationY(0f).setDuration(210).start();
        }
    }

    private static String scale(int step) { return step == 0 ? "Off" : (step + 1) * 25 + "%"; }

    private static String edge(int px) {
        return px == NATIVE ? "Native" : px == 0 ? "Adaptive" : px + " px";
    }

    private static String rate(int hz) { return hz == MAX ? "Max · Display" : hz + " Hz"; }

    private void choices(final boolean rates) {
        final String key = rates ? "hz" : "edge";
        int selected = prefs.getInt(key, rates ? MAX : NATIVE);
        final ArrayList<Integer> values = new ArrayList<Integer>();
        if (rates) {
            values.add(MAX);
            values.addAll(modes(getWindowManager().getDefaultDisplay(), 0).keySet());
            if (selected > 0 && selected <= 185 && !values.contains(selected)) values.add(selected);
        } else {
            for (int px : new int[]{NATIVE, LOW_EDGE, 1280, 0}) values.add(px);
        }
        final Sheet sheet = new Sheet(this, rates ? "Output rate" : "Capture resolution");
        TextView hint = type(rates ? "Max follows the display mode one second after launch." :
                "Native follows the game's own resolution, up to the display's. " +
                "Adaptive chooses a capture size for the output rate.", 14, MUTED, false);
        hint.setPadding(0, dp(6), 0, dp(12));
        sheet.body.addView(hint);
        ScrollView scroll = new ScrollView(this);
        LinearLayout list = column();
        scroll.addView(list);
        int room = getResources().getDisplayMetrics().heightPixels / 2;
        sheet.body.addView(scroll, -1, Math.min(room, dp(52) * values.size()));
        for (final int value : values) {
            boolean chosen = value == selected;
            TextView item = type((chosen ? "✓   " : "      ") + (rates ? rate(value) : edge(value)), 16, chosen ? MINT : INK, chosen);
            item.setContentDescription((rates ? rate(value) : edge(value)) + (chosen ? ", selected" : ""));
            item.setGravity(Gravity.CENTER_VERTICAL);
            item.setPadding(dp(12), 0, dp(12), 0);
            item.setBackground(press(chosen ? 0xff263c37 : CARD, 10));
            item.setSelected(chosen);
            item.setFocusable(true);
            item.setOnClickListener(new View.OnClickListener() {
                public void onClick(View v) {
                    prefs.edit().putInt(key, value).apply();
                    (rates ? output : res).setText(rates ? rate(value) : edge(value));
                    sheet.dismiss();
                }
            });
            list.addView(item, -1, dp(52));
        }
        sheet.show();
    }

    void select(String key) {
        app = Target.name(key);
        prefs.edit().putString("app", app).apply();
        refresh();
    }

    private void session(boolean on) {
        stop.setVisibility(on ? View.VISIBLE : View.GONE);
    }

    private void refresh() {
        PackageManager pm = getPackageManager();
        name.setText(Target.label(pm, app));
        pkg.setText(app);
        try {
            icon.setImageDrawable(pm.getApplicationIcon(app));
        } catch (PackageManager.NameNotFoundException missing) {
            icon.setImageDrawable(pm.getDefaultActivityIcon());
        }
        output.setText(rate(prefs.getInt("hz", MAX)));
        res.setText(edge(prefs.getInt("edge", NATIVE)));
        boolean found = pm.getLaunchIntentForPackage(app) != null;
        boolean supported = Build.VERSION.SDK_INT >= 34 || pm.hasSystemFeature("android.software.activities_on_secondary_displays");
        launch.setEnabled(found && supported);
        launch.setAlpha(launch.isEnabled() ? 1f : 0.48f);
        status.setText(!found ? "Choose an installed app to start." : !supported ? "Secondary displays are unavailable on this device." :
                !RootSide.GAME.equals(app) ? "Experimental app support" : "");
        status.setVisibility(status.length() == 0 ? View.GONE : View.VISIBLE);
        session(Build.VERSION.SDK_INT >= 34 && PlaySvc.running);
    }

    private void launch() {
        boolean modern = Build.VERSION.SDK_INT >= 34;
        Intent play = new Intent(this, modern ? PlaySvc.class : GamePlay.class);
        play.putExtra("app", app);
        play.putExtra("fps", 0);
        play.putExtra("hz", prefs.getInt("hz", MAX));
        play.putExtra("edge", prefs.getInt("edge", NATIVE));
        if (modern) {
            play.putExtra("panel", getWindowManager().getDefaultDisplay().getDisplayId());
            startForegroundService(play);
            if (isTaskRoot()) {
                finishAndRemoveTask();
            } else {
                finish();
            }
        } else {
            startActivityForResult(play, 1);
        }
    }

    private void checkNpu() {
        if (probing) return;
        probing = true;
        npu.setEnabled(false);
        npu.setAlpha(0.45f);
        chip.setText("Checking hardware…");
        new Thread(new Runnable() {
            public void run() {
                String result = null;
                String status = "No supported NPU available";
                try {
                    result = NpuInfo.detect(getApplicationContext());
                } catch (java.io.IOException | SecurityException e) {
                    status = "Hardware check unavailable";
                } catch (InterruptedException e) {
                    Thread.currentThread().interrupt();
                    status = "Hardware check interrupted";
                }
                final boolean ready = result != null;
                final String detail = ready ? result : status;
                runOnUiThread(new Runnable() {
                    public void run() {
                        probing = false;
                        if (isFinishing() || isDestroyed()) return;
                        npu.setChecked(ready && prefs.getBoolean("npu", true));
                        npu.setEnabled(ready);
                        npu.setAlpha(ready ? 1f : 0.45f);
                        chip.setText(detail);
                    }
                });
            }
        }, "Interp-npu-check").start();
    }

    @Override protected void onResume() {
        super.onResume();
        refresh();
        checkNpu();
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == 1 && data != null && data.hasExtra("error"))
            new AlertDialog.Builder(this).setTitle("Session ended").setMessage(data.getStringExtra("error"))
                    .setPositiveButton("Close", null).show();
    }
}
