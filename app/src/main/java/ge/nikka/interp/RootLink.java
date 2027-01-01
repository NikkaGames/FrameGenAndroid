package ge.nikka.interp;

import android.os.Handler;
import android.content.pm.ApplicationInfo;
import android.os.Looper;
import android.os.Parcel;
import android.view.InputEvent;
import android.util.Log;
import java.io.BufferedReader;
import java.io.DataOutputStream;
import java.io.IOException;
import java.io.InputStreamReader;
import java.util.concurrent.ArrayBlockingQueue;

final class RootLink {
    interface Client {
        void ready(int display);
        void ended();
        void failed(String reason);
    }
    interface Monitor extends Client {
        void status(String text);
    }

    private final Handler main = new Handler(Looper.getMainLooper());
    private final ArrayBlockingQueue<byte[]> events = new ArrayBlockingQueue<byte[]>(96);
    private final Client client;
    private final String command;
    private Process child;
    private Thread writer;
    private volatile boolean closed;
    private volatile boolean ready;
    private int scale;
    private boolean npu;

    RootLink(ApplicationInfo app, String ticket, int user, Client client) {
        this.client = client;
        command = "export CLASSPATH='" + app.sourceDir.replace("'", "'\\''") +
                "'; exec /system/bin/app_process '-Djava.library.path=" +
                app.nativeLibraryDir.replace("'", "'\\''") + "' /system/bin " + RootSide.class.getName() +
                " " + ticket + " " + user;
    }

    RootLink(ApplicationInfo app, int user, int panel, int fps, int hz, int edge, boolean launch, int scale,
             String target, boolean npu, Monitor client) {
        this.client = client;
        this.scale = scale;
        this.npu = npu;
        command = "export CLASSPATH='" + app.sourceDir.replace("'", "'\\''") +
                "'; exec /system/bin/app_process '-Djava.library.path=" +
                app.nativeLibraryDir.replace("'", "'\\''") + "' /system/bin " + GameHost.class.getName() +
                " " + user + " " + panel + " " + fps + " " + hz + " " + edge + " " + launch + " " + scale + " " +
                Target.name(target) + " " + npu;
    }

    void start() {
        new Thread(new Runnable() {
            public void run() {
                monitor();
            }
        }, "Interp-root").start();
    }

    private void monitor() {
        try {
            Process proc = new ProcessBuilder("su", "-c", command).redirectErrorStream(true).start();
            synchronized (this) {
                if (closed) {
                    proc.destroy();
                    return;
                }
                child = proc;
            }
            BufferedReader lines = new BufferedReader(new InputStreamReader(proc.getInputStream(), "UTF-8"));
            String last = "Root access was denied or the helper exited";
            try {
                String line;
                while ((line = lines.readLine()) != null) {
                    if (line.startsWith("READY ")) {
                        beginIO(proc, Integer.parseInt(line.substring(6)));
                    } else if (line.startsWith("STATS ") && client instanceof Monitor) {
                        final String info = line.substring(6);
                        main.post(new Runnable() {
                            public void run() { if (!closed) ((Monitor)client).status(info); }
                        });
                    } else if ("END".equals(line)) {
                        main.post(new Runnable() {
                            public void run() {
                                if (!closed) {
                                    close();
                                    client.ended();
                                }
                            }
                        });
                        return;
                    } else if (line.startsWith("ERROR ")) {
                        last = line.substring(6);
                        break;
                    } else if (line.trim().length() != 0) {
                        last = line;
                    }
                }
            } finally {
                lines.close();
            }
            fail(last);
        } catch (Exception e) {
            fail(e.toString());
        }
    }

    private synchronized void beginIO(final Process proc, final int display) {
        if (closed || ready) return;
        ready = true;
        startIO(proc);
        if (client instanceof Monitor) settings(scale, npu);
        main.post(new Runnable() {
            public void run() {
                if (!closed) client.ready(display);
            }
        });
    }

    synchronized void settings(int pct, boolean on) {
        scale = pct;
        npu = on;
        if (closed || !ready) return;
        events.clear();
        events.offer(new byte[] {(byte)pct, (byte)(on ? 1 : 0)});
    }

    private void startIO(final Process proc) {
        writer = new Thread(new Runnable() {
            public void run() {
                try {
                    DataOutputStream out = new DataOutputStream(proc.getOutputStream());
                    try {
                        while (!closed) {
                            byte[] data = events.take();
                            out.writeInt(data.length);
                            out.write(data);
                            out.flush();
                        }
                    } finally {
                        out.close();
                    }
                } catch (InterruptedException e) {
                    Thread.currentThread().interrupt();
                } catch (IOException e) {
                    fail(e.toString());
                }
            }
        }, "Interp-input");
        writer.start();
    }

    void send(InputEvent event) {
        if (closed || !ready) return;
        Parcel buf = Parcel.obtain();
        try {
            event.writeToParcel(buf, 0);
            if (!events.offer(buf.marshall())) fail("The game input connection stalled");
        } finally {
            buf.recycle();
        }
    }

    private void fail(final String why) {
        main.post(new Runnable() {
            public void run() {
                if (!closed) {
                    close();
                    client.failed(why);
                }
            }
        });
    }

    synchronized void close() {
        closed = true;
        if (writer != null) {
            writer.interrupt();
        } else if (child != null) {
            try {
                child.getOutputStream().close();
            } catch (IOException e) {
                Log.d("Interp", "Root input pipe already closed", e);
            }
        }
        if (child != null) child.destroy();
        events.clear();
    }
}
