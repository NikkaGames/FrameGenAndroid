package ge.nikka.interp;

import android.content.ComponentName;
import android.content.Context;
import android.content.res.AssetManager;
import android.graphics.Point;
import android.graphics.Rect;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.os.Binder;
import android.os.Build;
import android.os.IBinder;
import android.os.Looper;
import android.os.Process;
import android.os.SystemClock;
import android.util.DisplayMetrics;
import android.util.Log;
import android.view.Display;
import android.view.Surface;
import android.view.SurfaceControl;
import java.io.IOException;
import java.io.DataInputStream;
import java.io.EOFException;
import java.lang.reflect.Field;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.util.List;
import java.util.TreeMap;
import java.util.function.Consumer;

public final class GameHost {
    private static volatile boolean closed;
    private static volatile int scale;
    private static volatile boolean npu = true;

    private static IBinder binder(String name) throws Exception {
        return (IBinder)Class.forName("android.os.ServiceManager").getMethod("getService", String.class)
                .invoke(null, name);
    }

    private static Object service(String name, String api) throws Exception {
        return Class.forName(api + "$Stub").getMethod("asInterface", IBinder.class).invoke(null, binder(name));
    }

    private static final class ModeVote {
        final IBinder token = new Binder();
        final int display;
        final Display.Mode mode;
        Object peer;
        Method request;
        boolean active;

        ModeVote(int display, Display.Mode mode) {
            this.display = display;
            this.mode = mode;
            if (mode == null) return;
            String api = "android.hardware.display.IDisplayManager";
            try {
                request = Class.forName(api).getMethod("requestDisplayModes", IBinder.class, int.class, int[].class);
                peer = service("display", api);
            } catch (Exception e) {
                Log.d("InterpHost", "Display mode restriction unavailable", e);
            }
        }

        void set(boolean enable) {
            if (peer == null || active == enable) return;
            try {
                // The display service also drops this restriction if the root host dies.
                request.invoke(peer, token, display, enable ? new int[] {mode.getModeId()} : null);
                active = enable;
            } catch (Exception e) {
                Log.w("InterpHost", "Could not update display mode restriction", e);
                if (enable) peer = null;
            }
        }
    }

    private static final class TopTask {
        final Object service, window;
        final Method list, locked;
        final Field visible, top, userId;

        TopTask() throws Exception {
            service = Class.forName("android.app.ActivityTaskManager").getMethod("getService").invoke(null);
            list = Class.forName("android.app.IActivityTaskManager").getMethod("getAllRootTaskInfosOnDisplay", int.class);
            Class<?> info = Class.forName("android.app.ActivityTaskManager$RootTaskInfo");
            visible = info.getField("visible");
            top = info.getField("topActivity");
            userId = info.getField("userId");
            window = service("window", "android.view.IWindowManager");
            locked = Class.forName("android.view.IWindowManager").getMethod("isKeyguardLocked");
        }

        boolean front(int panel, int user, boolean shade, String app) throws Exception {
            for (Object task : (List<?>)list.invoke(service, panel)) {
                ComponentName name = (ComponentName)top.get(task);
                // An opaque shade can mark every application below it as occluded.
                if (name != null && (visible.getBoolean(task) || shade))
                    return userId.getInt(task) == user && app.equals(name.getPackageName());
            }
            return false;
        }
    }

    private static final class Output {
        SurfaceControl layer, root, mirror;
        SurfaceControl.Transaction tx;
        Surface surface, feed;
        Player.Input texture;
        VirtualDisplay capture;
        Method crop;
        long player;
        int w, h, hudSize = -1;
        boolean shown, covered, npuOn;

        void open(Display panel, DisplayManager dm, Object window, AssetManager assets, Point size,
                  int[] fit, int fps, float hz) throws Exception {
            int id = panel.getDisplayId();
            w = fit[0];
            h = fit[1];
            float ratio = Math.max(w, h) / (float)Math.max(size.x, size.y);
            DisplayMetrics metrics = new DisplayMetrics();
            panel.getRealMetrics(metrics);
            texture = new Player.Input();
            texture.setDefaultBufferSize(w, h);
            feed = new Surface(texture);
            float captureHz = fps;
            if (fps == 30 || fps == 0) {
                // A capture rate below the panel's can skip a game frame, and the panel can change modes after launch.
                // Request the highest supported rate.
                for (Display.Mode mode : panel.getSupportedModes())
                    captureHz = Math.max(captureHz, mode.getRefreshRate());
            }
            capture = GameDisp.sink(dm, feed, w, h, Math.max(1, Math.round(metrics.densityDpi * ratio)), captureHz);
            if (capture == null) throw new IOException("Android declined the game capture");
            Class<?> sc = SurfaceControl.class, tr = SurfaceControl.Transaction.class;
            Method stack = tr.getMethod("setLayerStack", sc, int.class);
            Method getStack = Display.class.getMethod("getLayerStack");
            Method resize = tr.getMethod("setScale", sc, float.class, float.class);
            crop = tr.getMethod("setWindowCrop", sc, Rect.class);
            tx = new SurfaceControl.Transaction();

            // Mirror the window tree, because a display recording would include the output overlay.
            mirror = SurfaceControl.class.getConstructor().newInstance();
            if (!Boolean.TRUE.equals(Class.forName("android.view.IWindowManager")
                    .getMethod("mirrorDisplay", int.class, sc).invoke(window, id, mirror)))
                throw new IOException("Cannot mirror the game windows");
            SurfaceControl.Builder builder = new SurfaceControl.Builder().setName("Interp capture root");
            SurfaceControl.Builder.class.getMethod("setContainerLayer").invoke(builder);
            root = builder.build();
            stack.invoke(tx, root, getStack.invoke(capture.getDisplay()));
            resize.invoke(tx, mirror, w / (float)size.x, h / (float)size.y);
            tx.setLayer(root, 1).reparent(mirror, root).setVisibility(mirror, true).setVisibility(root, true).apply();

            layer = new SurfaceControl.Builder().setName("FrameGenAndroid output").setBufferSize(w, h)
                    .setOpaque(true).build();
            String api = "android.view.accessibility.IAccessibilityManager";
            try {
                Class.forName(api).getMethod("attachAccessibilityOverlayToDisplay", int.class, sc)
                        .invoke(service("accessibility", api), id, layer);
            } catch (NoSuchMethodException older) {
                stack.invoke(tx, layer, getStack.invoke(panel));
            }
            tr.getMethod("setTrustedOverlay", sc, boolean.class).invoke(tx, layer, true);
            resize.invoke(tx, layer, size.x / (float)w, size.y / (float)h);
            tx.setLayer(layer, Integer.MAX_VALUE - 1).apply();
            surface = Surface.class.getConstructor(sc).newInstance(layer);
            npuOn = npu;
            player = Player.start(assets, texture, surface, w, h, fps, hz, npuOn);
            if (fps == 0) texture.watch(player);
            Log.i("InterpHost", "Game on display " + id + ", capture " + w + "x" + h);
        }

        boolean differs(int[] fit) {
            // Layer frames are whole pixels, so a reading can be slightly off.
            return Math.abs(fit[0] - w) > w / 100 || Math.abs(fit[1] - h) > h / 100;
        }

        void update(boolean shade) throws Exception {
            boolean on = npu;
            if (on != npuOn) {
                Player.npu(player, on);
                npuOn = on;
            }
            String issue = Player.issue(player);
            if (issue != null) throw new IOException(issue);
            int pct = scale;
            boolean resized = hudSize != pct;
            if (resized) {
                Player.overlay(player, pct);
                hudSize = pct;
            }
            boolean ready = shown || Player.shown(player);
            if (shade != covered) {
                capture.setSurface(shade ? null : feed);
                Log.i("InterpHost", shade ? "Shade opened, showing HUD" : "Shade closed, resuming game frames");
            }
            if (shade != covered || (shade && resized) || (ready && !shown)) {
                Rect box = shade && pct > 0 ? Player.hudRect(w, h, pct) : null;
                crop.invoke(tx, layer, box);
                tx.setVisibility(layer, ready && (!shade || pct > 0)).apply();
            }
            shown = ready;
            covered = shade;
        }

        void close() {
            if (tx != null) {
                if (layer != null) tx.setVisibility(layer, false).reparent(layer, null);
                if (mirror != null && mirror.isValid()) tx.reparent(mirror, null).setVisibility(mirror, false);
                if (root != null) tx.setVisibility(root, false).reparent(root, null);
                tx.apply();
            }
            if (layer != null) layer.release();
            if (mirror != null) mirror.release();
            if (root != null) root.release();
            if (texture != null) texture.unwatch();
            if (capture != null) capture.release();
            if (player != 0) Player.close(player);
            if (surface != null) surface.release();
            if (feed != null) feed.release();
            if (texture != null) texture.release();
            if (tx != null) tx.close();
        }
    }

    private static final class GameWnd implements Consumer<List<?>> {
        final int panel;
        final String app;
        final Object watch;
        final Method remove;
        final Field display, token, visible, name, bounds, focus, trusted;
        static final int AWAY = 0, GAME = 1, SHADE = 2;
        volatile int state;
        volatile IllegalAccessException error;

        GameWnd(int panel, String app) throws Exception {
            this.app = app;
            this.panel = panel;
            Class<?> cls = Class.forName("android.window.WindowInfosListenerForTest");
            Class<?> info = Class.forName(cls.getName() + "$WindowInfo");
            display = info.getField("displayId");
            token = info.getField("windowToken");
            visible = info.getField("isVisible");
            name = info.getField("name");
            bounds = info.getField("bounds");
            focus = Build.VERSION.SDK_INT >= 35 ? info.getField("isFocusable") : null;
            trusted = info.getField("isTrustedOverlay");
            watch = cls.getConstructor().newInstance();
            remove = cls.getMethod("removeWindowInfosListener", Consumer.class);
            cls.getMethod("addWindowInfosListener", Consumer.class).invoke(watch, this);
        }

        public void accept(List<?> windows) {
            int front = AWAY;
            try {
                // Input windows are ordered front to back. The compositor output has no input token.
                for (Object w : windows) {
                    if (display.getInt(w) != panel || !visible.getBoolean(w) || token.get(w) == null ||
                            ((Rect)bounds.get(w)).isEmpty()) continue;
                    String title = (String)name.get(w);
                    boolean system = title.contains("NotificationShade") || title.contains("ControlCenter")
                            || title.endsWith("StatusBar") || title.contains("com.oplus.screenshot/")
                            || title.contains("com.coloros.screenshot/") || title.contains("Screenshot");
                    if (focus != null) {
                        if (!focus.getBoolean(w)) continue;
                    } else if (trusted.getBoolean(w) && !system) {
                        // Android 14 omits focusability; status and navigation bars are trusted surfaces.
                        continue;
                    }
                    if (system) {
                        front = SHADE;
                    } else if (title.startsWith(app + "/") || title.contains(" " + app + "/")) {
                        front = GAME;
                    }
                    break;
                }
            } catch (IllegalAccessException e) {
                error = e;
            }
            synchronized (this) {
                if (state != front || error != null) {
                    state = front;
                    notifyAll();
                }
            }
        }

        synchronized void await(int seen, long ms) throws InterruptedException {
            if (!closed && error == null && state == seen) wait(ms);
        }
    }

    private static void message(String text) {
        System.out.println(text);
        System.out.flush();
    }

    private static void run(Context ctx, int user, int id, int fps, int pick, int edge, boolean launch, String app)
            throws Exception {
        if (Process.myUid() != 0) throw new IOException("Allow FrameGenAndroid in your root manager");
        if (user < 0 || id < 0 || (fps != 0 && fps != 30 && fps != 60) || pick < 0 || pick > 185 ||
                (edge != MainActivity.NATIVE && edge != 0 && edge != 960 && edge != 1280))
            throw new IOException("Invalid session settings");
        DisplayManager dm = (DisplayManager)ctx.getSystemService(Context.DISPLAY_SERVICE);
        Display panel = dm.getDisplay(id);
        if (panel == null) throw new IOException("Output display disconnected");
        AssetManager assets = ctx.createPackageContext("ge.nikka.interp", 0).getAssets();
        TreeMap<Integer, Display.Mode> modes = MainActivity.modes(panel, fps);
        Display.Mode mode = modes.get(pick);
        float fixed = mode == null ? pick : mode.getRefreshRate();
        if (edge == 0) {
            int peak = modes.isEmpty() ? fps : modes.lastKey();
            edge = fps != 30 && (pick == 0 ? peak : Math.round(fixed)) >= 120 ? 960 : 1280;
        }
        TopTask task = new TopTask();
        final GameWnd windows = new GameWnd(id, app);
        ModeVote vote = new ModeVote(id, mode);
        Display.Mode group = mode == null ? panel.getMode() : mode;
        Thread pipe = new Thread(new Runnable() {
            public void run() {
                try {
                    DataInputStream in = new DataInputStream(System.in);
                    while (true) {
                        int size = in.readInt();
                        if (size != 1 && size != 2) throw new IOException("Invalid render settings");
                        int pct = in.readUnsignedByte();
                        if (pct > 200) throw new IOException("Invalid overlay scale");
                        scale = pct;
                        if (size == 2) npu = in.readBoolean();
                    }
                } catch (EOFException end) {
                    Log.d("InterpHost", "Session closed");
                } catch (IOException e) {
                    Log.d("InterpHost", "Session pipe closed", e);
                } finally {
                    synchronized (windows) {
                        closed = true;
                        windows.notifyAll();
                    }
                }
            }
        }, "Interp-stop");
        pipe.setDaemon(true);
        pipe.start();
        Point size = new Point(), next = new Point();
        GameSize drawn = new GameSize(app, binder("SurfaceFlinger"));
        Output output = null;
        try {
            if (launch) RootSide.launch(id, user, app);
            message("READY " + id);
            boolean waiting = false;
            float hz = fixed;
            long sampleAt = 0, reportAt = 0, sizeAt = 0;
            while (!closed && panel.isValid()) {
                int state = windows.state;
                boolean shade = state == GameWnd.SHADE;
                long now = SystemClock.uptimeMillis();
                if (windows.error != null) throw windows.error;
                if (state == GameWnd.AWAY || (shade && output == null) || panel.getState() != Display.STATE_ON ||
                        Boolean.TRUE.equals(task.locked.invoke(task.window)) || !task.front(id, user, shade, app)) {
                    vote.set(false);
                    if (output != null) {
                        output.close();
                        output = null;
                    }
                    if (!waiting) message("STATS Paused until the selected app returns");
                    waiting = true;
                    sampleAt = reportAt = 0;
                    hz = fixed;
                    windows.await(state, 1000);
                    continue;
                }
                waiting = false;
                if (shade) {
                    vote.set(false);
                    output.update(true);
                    windows.await(state, 250);
                    continue;
                }
                Display.Mode active = panel.getMode();
                if (pick != 0 && (active.getPhysicalWidth() != group.getPhysicalWidth() ||
                        active.getPhysicalHeight() != group.getPhysicalHeight())) {
                    // A game's resolution policy can switch to another set of physical mode IDs.
                    vote.set(false);
                    group = active;
                    mode = MainActivity.modes(panel, fps).get(pick);
                    vote = new ModeVote(id, mode);
                    hz = fixed = mode == null ? pick : mode.getRefreshRate();
                    if (output != null) Player.rate(output.player, hz);
                }
                vote.set(true);
                if (sampleAt == 0) sampleAt = now + 1000;
                if (hz == 0f && now >= sampleAt) {
                    hz = active.getRefreshRate();
                    Log.i("InterpHost", "Max sampled display " + id + " at " + hz + " Hz");
                    if (output != null) Player.rate(output.player, hz);
                }
                panel.getRealSize(next);
                if (output != null && now >= sizeAt) {
                    // Each reading holds a compositor lock, so ask rarely once the size has settled.
                    sizeAt = now + (drawn.update(output.w, output.h, now) ? 5000 : 1000);
                }
                int[] fit = drawn.fit(next.x, next.y, edge);
                if (output == null || !size.equals(next) || output.differs(fit)) {
                    if (output != null) output.close();
                    output = new Output();
                    size.set(next.x, next.y);
                    output.open(panel, dm, task.window, assets, size, fit, fps, hz);
                }
                float physical = panel.getMode().getRefreshRate();
                Player.panel(output.player, physical);
                output.update(false);
                if (now >= reportAt && output.shown) {
                    message("STATS " + Player.stats(output.player).replace('\n', ' ') + " / panel " + Math.round(physical) + " Hz");
                    reportAt = now + 3000;
                }
                windows.await(state, 100);
            }
        } finally {
            vote.set(false);
            if (output != null) output.close();
            windows.remove.invoke(windows.watch, windows);
        }
    }

    private static void session(Context ctx, String[] args) {
        try {
            scale = Integer.parseInt(args[6]);
            npu = args.length < 9 || Boolean.parseBoolean(args[8]);
            if (scale < 0 || scale > 200) throw new IOException("Invalid overlay scale");
            run(ctx, Integer.parseInt(args[0]), Integer.parseInt(args[1]), Integer.parseInt(args[2]),
                    Integer.parseInt(args[3]), Integer.parseInt(args[4]), Boolean.parseBoolean(args[5]),
                    Target.name(args.length > 7 ? args[7] : null));
            message("END");
        } catch (Exception e) {
            Throwable why = e instanceof InvocationTargetException && e.getCause() != null ? e.getCause() : e;
            Log.e("InterpHost", "Session ended", why);
            message("ERROR " + why.toString().replace('\n', ' '));
        } catch (LinkageError e) {
            message("ERROR " + e.toString().replace('\n', ' '));
        }
    }

    public static void main(final String[] args) throws Exception {
        Looper.prepareMainLooper();
        final Context ctx = GameDisp.context();
        // Display changes arrive on the system context's main looper.
        new Thread(new Runnable() {
            public void run() {
                session(ctx, args);
                System.exit(0);
            }
        }, "Interp-host").start();
        Looper.loop();
    }
}
