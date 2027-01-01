package ge.nikka.interp;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Color;
import android.graphics.Matrix;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.util.Log;
import android.view.Gravity;
import android.view.Display;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.Surface;
import android.view.SurfaceHolder;
import android.view.SurfaceView;
import android.view.View;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.TextView;
import java.util.TreeMap;

public class GamePlay extends Activity
        implements SurfaceHolder.Callback, RootLink.Client, SharedPreferences.OnSharedPreferenceChangeListener {
    private final Handler ui = new Handler(Looper.getMainLooper());
    private int fps, srcW, srcH, edgeCap;
    private float hz;
    private String app;
    private long player;
    private boolean ending;
    private SharedPreferences options;
    private SurfaceView view;
    private TextView status;
    private Player.Input texture;
    private Surface feed;
    private ParcelFileDescriptor meter;
    private Display screen;
    private String ticket;
    private RootLink link;
    private final Matrix map = new Matrix();
    private final Runnable pickRate = new Runnable() {
        public void run() {
            if (ending || isFinishing() || player == 0) return;
            Display panel = view.getDisplay();
            if (panel == null || !panel.isValid()) {
                failed("Android removed the output display");
                return;
            }
            Display.Mode mode = panel.getMode();
            Log.i("Interp", "Max sampled display " + panel.getDisplayId() + " at " + mode.getRefreshRate() + " Hz");
            select(mode);
            Player.rate(player, hz);
        }
    };

    private final Runnable check = new Runnable() {
        public void run() {
            if (ending || player == 0) return;
            String problem = Player.issue(player);
            if (problem != null) {
                failed(problem);
            } else {
                Display panel = view.getDisplay();
                if (panel != null) Player.panel(player, panel.getMode().getRefreshRate());
                ui.postDelayed(this, 500);
            }
        }
    };

    protected void onCreate(Bundle state) {
        super.onCreate(state);
        options = getSharedPreferences("options", MODE_PRIVATE);
        options.registerOnSharedPreferenceChangeListener(this);
        fps = getIntent().getIntExtra("fps", 0);
        app = Target.name(getIntent().getStringExtra("app"));
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        WindowManager.LayoutParams attr = getWindow().getAttributes();
        attr.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
        getWindow().setAttributes(attr);
        Display display = getWindowManager().getDefaultDisplay();
        TreeMap<Integer, Display.Mode> modes = MainActivity.modes(display, fps);
        int pick = getIntent().getIntExtra("hz", MainActivity.MAX);
        Display.Mode mode = modes.get(pick);
        if (pick > fps && pick <= 185) hz = pick;
        // Capture buffers are sized before launch. Without a fixed rate, assume the fastest display mode.
        int sizeHz = modes.isEmpty() ? fps : modes.lastKey();
        if (mode != null) select(mode);
        if (hz > 0f) sizeHz = Math.round(hz);
        int edge = getIntent().getIntExtra("edge", MainActivity.NATIVE);
        edgeCap = fps != 30 && sizeHz >= 120 ? MainActivity.LOW_EDGE : 1280;
        if (edge == MainActivity.NATIVE || edge == MainActivity.LOW_EDGE || edge == 1280) edgeCap = edge;
        immerse();
        FrameLayout layout = new FrameLayout(this);
        view = new SurfaceView(this) {
            @Override protected void onSizeChanged(int w, int h, int oldW, int oldH) {
                super.onSizeChanged(w, h, oldW, oldH);
                if (w <= 0 || h <= 0) return;
                int edge = Math.max(w, h);
                getHolder().setFixedSize(bufSide(w, edge), bufSide(h, edge));
            }
        };
        view.getHolder().addCallback(this);
        view.setOnTouchListener(new View.OnTouchListener() {
            public boolean onTouch(View v, MotionEvent event) { return touch(event); }
        });
        layout.addView(view);
        status = new TextView(this);
        status.setText("Starting " + Target.label(getPackageManager(), app) + "…");
        status.setGravity(Gravity.CENTER);
        status.setTextColor(Color.WHITE);
        status.setBackgroundColor(0xcc111917);
        layout.addView(status, new FrameLayout.LayoutParams(-1, -2, Gravity.CENTER));
        setContentView(layout);
    }

    private void select(Display.Mode mode) {
        hz = mode.getRefreshRate();
        WindowManager.LayoutParams attr = getWindow().getAttributes();
        attr.preferredDisplayModeId = mode.getModeId();
        getWindow().setAttributes(attr);
    }

    private void immerse() {
        getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_FULLSCREEN |
                View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY |
                View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_STABLE |
                View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION);
    }

    public void onWindowFocusChanged(boolean focus) {
        super.onWindowFocusChanged(focus);
        if (focus) immerse();
    }

    public void surfaceCreated(SurfaceHolder holder) {
        status.setVisibility(View.VISIBLE);
    }

    private int bufSide(int side, int edge) {
        if (edgeCap == MainActivity.NATIVE) return side;
        float scale = Math.min(1f, (float)edgeCap / edge);
        return Math.max(2, Math.round(side * scale / 2f) * 2);
    }

    public void surfaceChanged(SurfaceHolder holder, int format, int w, int h) {
        if (ending || player != 0 || w <= 0 || h <= 0) return;
        // The holder is in buffer pixels. Touch and density use the on-screen view size.
        int viewW = view.getWidth(), viewH = view.getHeight();
        if (viewW <= 0 || viewH <= 0) return;
        int edge = Math.max(viewW, viewH);
        srcW = bufSide(viewW, edge);
        srcH = bufSide(viewH, edge);
        float scale = Math.max(srcW, srcH) / (float)edge;
        try {
            texture = new Player.Input();
            texture.setDefaultBufferSize(srcW, srcH);
            feed = new Surface(texture);
            player = Player.start(getAssets(), texture, holder.getSurface(), srcW, srcH, fps, hz, options.getBoolean("npu", true));
            int peer = Player.meterPeer(player);
            if (peer >= 0) meter = ParcelFileDescriptor.adoptFd(peer);
            if (fps == 0) texture.watch(player);
            Player.overlay(player, getSharedPreferences("options", MODE_PRIVATE).getInt("overlay", MainActivity.HUD_SIZE));
            int dpi = Math.max(1, Math.round(getResources().getDisplayMetrics().densityDpi * scale));
            ticket = FrameFeed.offer(feed, srcW, srcH, dpi, fps == 0 ? 60 : fps, app, meter);
            // Android allocates a range of 100000 UIDs to each user/profile.
            int user = android.os.Process.myUid() / 100000;
            link = new RootLink(getApplicationInfo(), ticket, user, this);
            link.start();
            ui.post(check);
        } catch (Exception e) {
            failed(e.toString());
        } catch (LinkageError error) {
            failed("Native renderer could not be loaded: " + error.toString());
        }
    }

    public void ready(int display) {
        closeFd();
        if (ending || isFinishing()) return;
        screen = ((DisplayManager)getSystemService(DISPLAY_SERVICE)).getDisplay(display);
        if (screen == null) {
            failed("Android removed the game display");
            return;
        }
        Log.i("Interp", "Game ready on display " + display);
        status.setVisibility(View.GONE);
        if (hz == MainActivity.MAX) ui.postDelayed(pickRate, 1000);
    }

    public void ended() {
        finish();
        release();
    }

    private boolean touch(MotionEvent event) {
        if (link == null || screen == null) return true;
        Rect buf = view.getHolder().getSurfaceFrame();
        int vw = view.getWidth(), vh = view.getHeight();
        if (vw < 1 || vh < 1) return false;
        float scale = Math.min(buf.width() / (float)srcW, buf.height() / (float)srcH);
        int w = Math.round(srcW * scale), h = Math.round(srcH * scale);
        if (w < 1 || h < 1) return false;
        int x = (buf.width() - w) / 2;
        // GL measures the viewport from the bottom, Android touch from the top.
        int y = buf.height() - h - (buf.height() - h) / 2;
        float sx = buf.width() / (float)vw, sy = buf.height() / (float)vh;
        float px = event.getX() * sx, py = event.getY() * sy;
        if (event.getActionMasked() == MotionEvent.ACTION_DOWN &&
                (px < x || px >= x + w || py < y || py >= y + h))
            return false;
        map.setScale(sx, sy);
        map.postTranslate(-x, -y);
        map.postScale(srcW / (float)w, srcH / (float)h);
        switch (screen.getRotation()) {
            case Surface.ROTATION_90:
                map.postRotate(-90);
                map.postTranslate(0, srcW);
                break;
            case Surface.ROTATION_180:
                map.postRotate(180);
                map.postTranslate(srcW, srcH);
                break;
            case Surface.ROTATION_270:
                map.postRotate(90);
                map.postTranslate(srcH, 0);
                break;
        }
        MotionEvent copy = MotionEvent.obtain(event);
        try {
            copy.transform(map);
            link.send(copy);
        } finally {
            copy.recycle();
        }
        return true;
    }

    public void onBackPressed() {
        if (ending) return;
        String rates = player == 0 ? "Starting…" : Player.stats(player);
        Display display = view == null ? null : view.getDisplay();
        if (display != null) rates += "\nPanel mode  " + Math.round(display.getMode().getRefreshRate()) + " Hz";
        new AlertDialog.Builder(this).setTitle("Frame generation")
                .setMessage(rates)
                .setPositiveButton("Resume", null)
                .setNeutralButton("Game back", new DialogInterface.OnClickListener() {
                    public void onClick(DialogInterface dialog, int which) {
                        if (link == null) return;
                        long t = SystemClock.uptimeMillis();
                        KeyEvent down = new KeyEvent(t, t, KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BACK, 0);
                        down.setSource(InputDevice.SOURCE_KEYBOARD);
                        link.send(down);
                        link.send(KeyEvent.changeAction(down, KeyEvent.ACTION_UP));
                    }
                })
                .setNegativeButton("End session", new DialogInterface.OnClickListener() {
                    public void onClick(DialogInterface dialog, int which) { finish(); }
                }).show();
    }

    public void failed(String reason) {
        if (ending) return;
        setResult(RESULT_CANCELED, new Intent().putExtra("error", reason));
        finish();
        release();
    }

    public void surfaceDestroyed(SurfaceHolder holder) {
        if (!ending) finish();
        release();
    }

    public void onSharedPreferenceChanged(SharedPreferences prefs, String key) {
        if ("npu".equals(key) && player != 0) Player.npu(player, prefs.getBoolean(key, true));
    }

    @Override protected void onDestroy() {
        options.unregisterOnSharedPreferenceChangeListener(this);
        super.onDestroy();
    }

    protected void onStop() {
        super.onStop();
        if (!isFinishing()) finish();
        release();
    }

    private void release() {
        if (ending) return;
        ending = true;
        ui.removeCallbacks(pickRate);
        ui.removeCallbacks(check);
        FrameFeed.cancel(ticket);
        closeFd();
        if (link != null) link.close();
        if (texture != null) texture.unwatch();
        if (player != 0) Player.close(player);
        if (feed != null) feed.release();
        if (texture != null) texture.release();
        player = 0;
    }

    private void closeFd() {
        if (meter == null) return;
        try {
            meter.close();
        } catch (java.io.IOException e) {
            Log.d("Interp", "Meter descriptor already closed", e);
        }
        meter = null;
    }
}
