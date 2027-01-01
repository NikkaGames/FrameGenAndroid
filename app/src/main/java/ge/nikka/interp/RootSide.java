package ge.nikka.interp;

import android.os.Looper;
import android.os.Build;
import android.os.Bundle;
import android.hardware.display.VirtualDisplay;
import android.view.Surface;
import android.os.Parcel;
import android.os.ParcelFileDescriptor;
import android.os.Process;
import android.view.InputEvent;
import android.view.MotionEvent;
import java.io.BufferedReader;
import java.io.DataInputStream;
import java.io.EOFException;
import java.io.IOException;
import java.io.InputStreamReader;
import java.lang.reflect.InvocationTargetException;
import java.lang.reflect.Method;
import java.lang.reflect.Field;
import java.util.List;

public final class RootSide {
    static final String GAME = "com.HoYoverse.Nap";
    static final int MAX_EVENT = 1024 * 1024;
    private final Object input;
    private final Method inject;
    private final Method route;

    RootSide() throws Exception {
        Class<?> type;
        try {
            type = Class.forName("android.hardware.input.InputManagerGlobal");
        } catch (ClassNotFoundException olderApi) {
            type = Class.forName("android.hardware.input.InputManager");
        }
        input = type.getMethod("getInstance").invoke(null);
        inject = type.getMethod("injectInputEvent", InputEvent.class, Integer.TYPE);
        route = InputEvent.class.getMethod("setDisplayId", Integer.TYPE);
    }

    void send(InputEvent event, int screen) throws Exception {
        if (screen <= 0) throw new IOException("Invalid game display");
        route.invoke(event, screen);
        if (!Boolean.TRUE.equals(inject.invoke(input, event, 0)))
            throw new IOException("Android rejected input on the game display");
    }

    private static String cmd(String... args) throws Exception {
        java.lang.Process proc = new ProcessBuilder(args).redirectErrorStream(true).start();
        BufferedReader lines = new BufferedReader(new InputStreamReader(proc.getInputStream(), "UTF-8"));
        StringBuilder result = new StringBuilder();
        try {
            String line;
            while ((line = lines.readLine()) != null) result.append(line).append('\n');
            if (proc.waitFor() != 0) throw new IOException(result.toString().trim());
            return result.toString();
        } finally {
            lines.close();
            proc.destroy();
        }
    }

    static boolean onScreen(String tasks, int screen, String app) {
        boolean match = false;
        for (String line : tasks.split("\n")) {
            line = line.trim();
            if (line.startsWith("RootTask id=") || line.startsWith("Stack id=")) {
                match = (line + " ").contains("displayId=" + screen + " ");
            } else if (match && line.startsWith("taskId=") && (line.contains(" " + app + "/") || line.contains("=" + app + "/"))) {
                return true;
            }
        }
        return false;
    }

    private static final class GameTask {
        final int screen;
        final String app;
        Object service;
        Method list;
        Field names;

        GameTask(int screen, String app) throws Exception {
            this.app = app;
            this.screen = screen;
            if (Build.VERSION.SDK_INT >= 31) {
                service = Class.forName("android.app.ActivityTaskManager").getMethod("getService").invoke(null);
                list = Class.forName("android.app.IActivityTaskManager")
                        .getMethod("getAllRootTaskInfosOnDisplay", Integer.TYPE);
                names = Class.forName("android.app.ActivityTaskManager$RootTaskInfo").getField("childTaskNames");
            }
        }

        boolean present() throws Exception {
            if (list == null) return onScreen(cmd("/system/bin/cmd", "activity", "stack", "list"), screen, app);
            for (Object task : (List<?>)list.invoke(service, screen)) {
                String[] children = (String[])names.get(task);
                if (children == null) continue;
                for (String name : children) {
                    if (name != null && (name.equals(app) || name.startsWith(app + "/"))) return true;
                }
            }
            return false;
        }

        void watch() {
            Thread watcher = new Thread(new Runnable() {
                public void run() {
                    try {
                        int misses = 0;
                        while (misses < 2) {
                            Thread.sleep(4000);
                            misses = present() ? 0 : misses + 1;
                        }
                        System.out.println("END");
                        System.out.flush();
                        System.exit(0);
                    } catch (Exception e) {
                        System.out.println("ERROR " + e.toString());
                        System.out.flush();
                        System.exit(1);
                    }
                }
            }, "Interp-task");
            watcher.setDaemon(true);
            watcher.start();
        }
    }

    static void launch(int screen, int user, String app) throws Exception {
        String userId = String.valueOf(user);
        String foundApp = cmd("/system/bin/cmd", "package", "resolve-activity", "--brief",
                "--user", userId, "-a", "android.intent.action.MAIN", "-c",
                "android.intent.category.LAUNCHER", "-p", app);
        String component = null;
        for (String line : foundApp.split("\n")) {
            if (line.trim().startsWith(app + "/")) component = line.trim();
        }
        if (component == null) throw new IOException("No launcher activity for " + app);
        String result = cmd("/system/bin/cmd", "activity", "start-activity", "--user",
                userId, "--display", String.valueOf(screen), "-a", "android.intent.action.MAIN",
                "-c", "android.intent.category.LAUNCHER", "-n", component);
        if (result.contains("Error") || result.contains("Exception"))
            throw new IOException(result.trim());
    }

    private static void play(int screen, int user, String app) throws Exception {
        RootSide relay = new RootSide();
        GameTask task = new GameTask(screen, app);
        launch(screen, user, app);
        boolean found = false;
        for (int i = 0; i < 8 && !found; i++) {
            found = task.present();
            if (!found) Thread.sleep(250);
        }
        if (!found) throw new IOException("Android could not open " + app + " on the game display");
        System.out.println("READY " + screen);
        System.out.flush();
        task.watch();
        DataInputStream pipe = new DataInputStream(System.in);
        while (true) {
            int size;
            try {
                size = pipe.readInt();
            } catch (EOFException closed) {
                return;
            }
            if (size <= 0 || size > MAX_EVENT) throw new IOException("Invalid input packet size");
            byte[] data = new byte[size];
            pipe.readFully(data);
            Parcel buf = Parcel.obtain();
            try {
                buf.unmarshall(data, 0, data.length);
                buf.setDataPosition(0);
                InputEvent event = InputEvent.CREATOR.createFromParcel(buf);
                try {
                    relay.send(event, screen);
                } finally {
                    if (event instanceof MotionEvent) ((MotionEvent)event).recycle();
                }
            } finally {
                buf.recycle();
            }
        }
    }

    private static void run(String key, int user) throws Exception {
        if (Process.myUid() != 0 || user < 0) throw new IOException("Allow FrameGenAndroid in your root manager");
        Looper.prepareMainLooper();
        Bundle cfg = GameDisp.acquire(key, user);
        if (cfg == null) throw new IOException("Missing game surface");
        Surface surface = cfg.getParcelable("surface");
        if (surface == null) throw new IOException("Missing game surface");
        final ParcelFileDescriptor meter = cfg.getParcelable("meter");
        if (meter != null) {
            Thread sensors = new Thread(new Runnable() {
                public void run() {
                    try {
                        Player.serveHud(meter.getFd());
                    } catch (LinkageError e) {
                        android.util.Log.w("Interp", "Root HUD sensors unavailable", e);
                    } finally {
                        try {
                            meter.close();
                        } catch (IOException e) {
                            android.util.Log.d("Interp", "Meter descriptor already closed", e);
                        }
                    }
                }
            }, "Interp-meter");
            sensors.setDaemon(true);
            sensors.start();
        }
        VirtualDisplay screen = null;
        try {
            screen = GameDisp.open(surface, cfg.getInt("width"), cfg.getInt("height"),
                    cfg.getInt("dpi"), cfg.getInt("fps"));
            if (screen == null) throw new IOException("Android declined the game display");
            play(screen.getDisplay().getDisplayId(), user, Target.name(cfg.getString("app")));
        } finally {
            if (screen != null) screen.release();
            surface.release();
        }
    }

    public static void main(String[] args) {
        try {
            run(args[0], Integer.parseInt(args[1]));
        } catch (Exception error) {
            Throwable cause = error instanceof InvocationTargetException ? error.getCause() : error;
            System.out.println("ERROR " + cause.toString().replace('\n', ' '));
            System.out.flush();
            System.exit(1);
        }
    }
}
