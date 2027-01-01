package ge.nikka.interp;

import android.os.IBinder;
import android.os.ParcelFileDescriptor;
import android.os.RemoteException;
import android.util.Log;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.util.Arrays;

/** Follows the resolution an app draws at. The compositor reports it for every layer on the capture display. */
final class GameSize {
    static final String CAPTURE = "Interp capture";
    // The motion search is tuned for captures of at least this long edge.
    private static final int LEAST = 960;
    private final String app;
    private IBinder peer;
    private int[] last, drawn;
    private long hold, until;

    GameSize(String app, IBinder compositor) {
        this.app = app;
        peer = compositor;
    }

    /** Reads the layers on a capture of w by h pixels. Returns whether the size has settled. */
    boolean update(int w, int h, long now) {
        if (peer == null) return true;
        try {
            return take(parse(report(), app, w, h), now);
        } catch (IOException | RemoteException e) {
            Log.w("InterpHost", "Could not read the game resolution", e);
            peer = null;
            return true;
        }
    }

    /** Accepts a size once it repeats, because transitions scale layers. */
    boolean take(int[] seen, long now) {
        boolean same = seen != null && Arrays.equals(seen, last);
        last = seen;
        if (!same) return false;
        if (drawn != null && (seen[0] > drawn[0] || seen[1] > drawn[1])) {
            // Every change reopens the capture. Back off when the app keeps adding and removing detailed layers.
            hold = 2 * hold + 30000;
            until = now + hold;
            drawn = seen;
        } else if (now >= until) {
            drawn = seen;
        }
        return true;
    }

    private String report() throws IOException, RemoteException {
        ParcelFileDescriptor[] pipe = ParcelFileDescriptor.createPipe();
        InputStream in = new ParcelFileDescriptor.AutoCloseInputStream(pipe[0]);
        try {
            // A synchronous dump would deadlock once the report outgrows the pipe buffer.
            peer.dumpAsync(pipe[1].getFileDescriptor(), new String[] {"--comp-displays"});
            pipe[1].close();
            ByteArrayOutputStream text = new ByteArrayOutputStream();
            byte[] part = new byte[8192];
            for (int count = in.read(part); count > 0; count = in.read(part)) text.write(part, 0, count);
            return text.toString("UTF-8");
        } finally {
            pipe[1].close();
            in.close();
        }
    }

    /**
     * Picks the capture size for a display of w by h pixels. Pixels beyond the app's own only add GPU work.
     * A positive edge caps the long side.
     */
    int[] fit(int w, int h, int edge) {
        return fit(w, h, drawn, edge);
    }

    static int[] fit(int w, int h, int[] drawn, int edge) {
        int major = Math.max(w, h), minor = Math.min(w, h);
        float across = 1f, down = 1f;
        if (drawn != null) {
            float grow = Math.max(1f, LEAST / (float)drawn[0]);
            across = Math.min(1f, drawn[0] * grow / major);
            down = Math.min(1f, drawn[1] * grow / minor);
        }
        if (edge > 0) {
            float cut = Math.min(1f, edge / (across * major));
            across *= cut;
            down *= cut;
        }
        major = side(major, across);
        minor = side(minor, down);
        return w >= h ? new int[] {major, minor} : new int[] {minor, major};
    }

    private static int side(int full, float part) {
        return part == 1f ? full : Math.max(2, Math.round(full * part / 2) * 2);
    }

    /**
     * Returns the long and short side that keep every pixel the app draws, or null when the report shows none of
     * its layers. Layer frames use the w by h pixels of the capture.
     */
    static int[] parse(String report, String app, int w, int h) {
        boolean inside = false, ours = false;
        float major = 0f, minor = 0f;
        for (String line : report.split("\n")) {
            if (line.startsWith("Display ")) {
                inside = line.contains('"' + CAPTURE + '"');
            } else if (line.contains("- Output Layer ")) {
                ours = line.contains(app + "/");
            } else if (inside && ours && line.contains("displayFrame=[")) {
                float[] shown = box(line, "displayFrame=["), crop = box(line, "sourceCrop=[");
                if (shown == null || crop == null) continue;
                // A buffer can be rotated against its frame, so match the sides by length.
                major = Math.max(major, Math.max(crop[0], crop[1]) / Math.max(shown[0], shown[1]));
                minor = Math.max(minor, Math.min(crop[0], crop[1]) / Math.min(shown[0], shown[1]));
            }
        }
        if (major == 0f) return null;
        return new int[] {Math.round(major * Math.max(w, h)), Math.round(minor * Math.min(w, h))};
    }

    /** Returns the width and height of a box printed as left, top, right and bottom, or null if it has no area. */
    private static float[] box(String line, String key) {
        int from = line.indexOf(key), to = line.indexOf(']', from);
        if (from < 0 || to < 0) return null;
        String[] part = line.substring(from + key.length(), to).trim().split(" +");
        if (part.length != 4) return null;
        try {
            float w = Float.parseFloat(part[2]) - Float.parseFloat(part[0]);
            float h = Float.parseFloat(part[3]) - Float.parseFloat(part[1]);
            return w > 0f && h > 0f ? new float[] {w, h} : null;
        } catch (NumberFormatException e) {
            // Layers without a buffer can print values that are not numbers.
            return null;
        }
    }
}
