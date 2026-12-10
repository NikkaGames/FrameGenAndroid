package ge.nikka.interp;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.os.Bundle;
import android.os.Build;
import android.view.Display;
import android.view.Gravity;
import android.view.View;
import android.widget.AdapterView;
import android.widget.Button;
import android.widget.ArrayAdapter;
import android.widget.LinearLayout;
import android.widget.RadioButton;
import android.widget.RadioGroup;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.Spinner;
import android.widget.TextView;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.TreeMap;

public class MainActivity extends Activity implements AdapterView.OnItemSelectedListener {
    static final int MAX = 0, LOW_EDGE = 960;
    static final int HUD_SIZE = 100;
    private static final List<Integer> EDGES = Arrays.asList(0, LOW_EDGE, 1280);
    private RadioButton high;
    private TextView status;
    private Button launch, stop;
    private Spinner output, size;
    private SharedPreferences options;
    private int shownHz;
    private final ArrayList<Integer> choices = new ArrayList<Integer>();

    static float target(Display.Mode mode) {
        return Math.min(185f, mode.getRefreshRate());
    }

    static TreeMap<Integer, Display.Mode> modes(Display display, int fps) {
        TreeMap<Integer, Display.Mode> result = new TreeMap<Integer, Display.Mode>();
        Display.Mode active = display.getMode();
        for (Display.Mode m : display.getSupportedModes()) {
            if (m.getPhysicalWidth() != active.getPhysicalWidth()
                    || m.getPhysicalHeight() != active.getPhysicalHeight()) continue;
            int hz = Math.round(target(m));
            if (hz <= fps) continue;
            Display.Mode prior = result.get(hz);
            if (prior == null || Math.abs(m.getRefreshRate() - hz) < Math.abs(prior.getRefreshRate() - hz))
                result.put(hz, m);
        }
        return result;
    }

    protected void onCreate(Bundle state) {
        super.onCreate(state);
        if (Build.VERSION.SDK_INT >= 34) PlaySvc.channel(this);
        options = getSharedPreferences("options", MODE_PRIVATE);
        ScrollView page = new ScrollView(this);
        page.setFillViewport(true);
        LinearLayout box = new LinearLayout(this);
        box.setOrientation(LinearLayout.VERTICAL);
        box.setGravity(Gravity.CENTER_VERTICAL);
        int pad = (int)(24 * getResources().getDisplayMetrics().density + 0.5f);
        box.setPadding(pad, pad, pad, pad);
        page.addView(box);
        label(box, "Zenless Zone Zero", 28);
        label(box, "Choose the FPS limit you use in the game's graphics settings.", 16);
        RadioGroup rates = new RadioGroup(this);
        rates.setPadding(0, pad / 2, 0, pad / 2);
        rate(rates, 1, "30 FPS game");
        high = rate(rates, 2, "60 FPS game");
        rates.check(options.getInt("fps", 60) == 30 ? 1 : 2);
        box.addView(rates);
        label(box, "Output refresh rate", 16);
        output = new Spinner(this);
        output.setOnItemSelectedListener(this);
        box.addView(output);
        label(box, "Render resolution", 16);
        size = new Spinner(this);
        ArrayAdapter<String> sizes = new ArrayAdapter<String>(this, android.R.layout.simple_spinner_item,
                new String[] {"Automatic", "960 px long edge", "1280 px long edge"});
        sizes.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        size.setAdapter(sizes);
        int pos = EDGES.indexOf(options.getInt("edge", LOW_EDGE));
        size.setSelection(pos < 0 ? EDGES.indexOf(LOW_EDGE) : pos);
        size.setOnItemSelectedListener(this);
        box.addView(size);
        final TextView hudText = label(box, "", 16);
        SeekBar hudSize = new SeekBar(this);
        hudSize.setContentDescription("Performance overlay scale");
        hudSize.setMax(7);
        int saved = options.getInt("overlay", HUD_SIZE);
        int step = saved == 0 ? 0 : Math.max(1, Math.min(7, saved / 25 - 1));
        hudSize.setProgress(step);
        hudText.setText(hudLabel(step));
        hudSize.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            public void onProgressChanged(SeekBar bar, int value, boolean user) {
                hudText.setText(hudLabel(value));
                if (user) options.edit().putInt("overlay", value == 0 ? 0 : (value + 1) * 25).apply();
            }
            public void onStartTrackingTouch(SeekBar bar) {
                bar.getParent().requestDisallowInterceptTouchEvent(true);
            }
            public void onStopTrackingTouch(SeekBar bar) {
                bar.getParent().requestDisallowInterceptTouchEvent(false);
            }
        });
        box.addView(hudSize);
        status = label(box, "", 15);
        launch = new Button(this);
        launch.setText("Launch with frame generation");
        launch.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) {
                boolean onPhone = Build.VERSION.SDK_INT >= 34;
                Intent play = new Intent(MainActivity.this, onPhone ? PlaySvc.class : GamePlay.class);
                play.putExtra("fps", high.isChecked() ? 60 : 30);
                play.putExtra("hz", choices.get(output.getSelectedItemPosition()).intValue());
                play.putExtra("edge", EDGES.get(size.getSelectedItemPosition()).intValue());
                if (onPhone) {
                    play.putExtra("panel", getWindowManager().getDefaultDisplay().getDisplayId());
                    startForegroundService(play);
                    if (isTaskRoot()) finishAndRemoveTask();
                    else finish();
                } else startActivityForResult(play, 1);
            }
        });
        box.addView(launch);
        stop = new Button(this);
        stop.setText("End session");
        stop.setOnClickListener(new View.OnClickListener() {
            public void onClick(View v) {
                stopService(new Intent(MainActivity.this, PlaySvc.class));
                stop.setVisibility(View.GONE);
            }
        });
        box.addView(stop);
        rates.setOnCheckedChangeListener(new RadioGroup.OnCheckedChangeListener() {
            public void onCheckedChanged(RadioGroup group, int id) {
                options.edit().putInt("fps", id == high.getId() ? 60 : 30).apply();
                refresh();
            }
        });
        setContentView(page);
    }

    private TextView label(LinearLayout box, String text, int size) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextSize(size);
        view.setPadding(0, 0, 0, (int)(10 * getResources().getDisplayMetrics().density));
        box.addView(view);
        return view;
    }

    private static String hudLabel(int step) {
        return step == 0 ? "Performance overlay · Off" : "Performance overlay scale · " + ((step + 1) * 25) + "%";
    }

    private RadioButton rate(RadioGroup group, int id, String name) {
        RadioButton radio = new RadioButton(this);
        radio.setId(id);
        radio.setText(name);
        group.addView(radio);
        return radio;
    }

    protected void onResume() {
        super.onResume();
        refresh();
    }

    public void onItemSelected(AdapterView<?> parent, View view, int pos, long id) {
        if (pos != parent.getSelectedItemPosition()) return;
        if (parent == size) {
            options.edit().putInt("edge", EDGES.get(pos)).apply();
        } else if (parent == output) {
            int hz = choices.get(pos);
            if (hz != shownHz) {
                shownHz = hz;
                options.edit().putInt("hz", hz).apply();
            }
        }
    }

    public void onNothingSelected(AdapterView<?> parent) {
        // Adapter replacement can temporarily clear the selection.
    }

    private void refresh() {
        stop.setVisibility(Build.VERSION.SDK_INT >= 34 && PlaySvc.running ? View.VISIBLE : View.GONE);
        int fps = high.isChecked() ? 60 : 30;
        TreeMap<Integer, Display.Mode> available = modes(getWindowManager().getDefaultDisplay(), fps);
        int saved = options.getInt("hz", MAX);
        choices.clear();
        choices.add(MAX);
        ArrayList<String> labels = new ArrayList<String>();
        labels.add("Max (display refresh rate)");
        for (Display.Mode m : available.values()) {
            choices.add(Math.round(target(m)));
            int hz = Math.round(m.getRefreshRate());
            labels.add(hz > 185 ? "185 FPS on " + hz + " Hz" : hz + " Hz");
        }
        if (saved > fps && saved <= 185 && !available.containsKey(saved)) {
            // A fixed output cap can still run on the current panel mode.
            choices.add(saved);
            labels.add(saved + " FPS");
        }
        int pos = Math.max(0, choices.indexOf(saved));
        shownHz = choices.get(pos);
        ArrayAdapter<String> adapter = new ArrayAdapter<String>(this,
                android.R.layout.simple_spinner_item, labels);
        adapter.setDropDownViewResource(android.R.layout.simple_spinner_dropdown_item);
        output.setAdapter(adapter);
        output.setSelection(pos);
        PackageManager pm = getPackageManager();
        boolean installed = pm.getLaunchIntentForPackage(RootSide.GAME) != null;
        boolean second = Build.VERSION.SDK_INT >= 34 || pm.hasSystemFeature("android.software.activities_on_secondary_displays");
        launch.setEnabled(installed && second);
        if (!installed) status.setText("Install the global edition (com.HoYoverse.Nap) to play.");
        else if (!second) status.setText("This device cannot launch games on a secondary display.");
        else if (Build.VERSION.SDK_INT >= 34) status.setText("During play, the FrameGenAndroid notification shows frame rates and session controls.");
        else status.setText("Allow root when prompted. During play, use Android Back for session controls.");
    }

    protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == 1 && data != null && data.hasExtra("error")) {
            new AlertDialog.Builder(this).setTitle("Session ended")
                    .setMessage(data.getStringExtra("error")).setPositiveButton("Close", null).show();
        }
    }
}
