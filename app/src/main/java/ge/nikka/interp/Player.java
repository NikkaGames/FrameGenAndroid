package ge.nikka.interp;

import android.content.res.AssetManager;
import android.graphics.SurfaceTexture;
import android.graphics.Rect;
import android.os.Handler;
import android.os.Looper;
import android.view.Surface;

final class Player {
    static { System.loadLibrary("interp"); }
    static final class Input extends SurfaceTexture implements SurfaceTexture.OnFrameAvailableListener {
        private long player;

        Input() { super(false); }

        synchronized void watch(long handle) {
            player = handle;
            setOnFrameAvailableListener(this, new Handler(Looper.getMainLooper()));
        }

        synchronized void unwatch() {
            player = 0;
            setOnFrameAvailableListener(null);
        }

        public synchronized void onFrameAvailable(SurfaceTexture input) {
            if (player != 0) arrived(player);
        }
    }

    private static native void arrived(long player);
    static native Rect hudRect(int w, int h, int pct);
    static native void overlay(long player, int pct);
    static native int meterPeer(long player);
    static native void serveHud(int fd);
    static long open(AssetManager assets, SurfaceTexture input, Surface out, int w, int h, int fps, float hz) {
        return start(assets, input, out, w, h, fps, hz, true);
    }

    static native long start(AssetManager assets, SurfaceTexture input, Surface out, int w, int h, int fps, float hz, boolean npu);
    static native void npu(long player, boolean enabled);
    static native void rate(long player, float hz);
    static native void panel(long player, float hz);
    static native boolean shown(long player);
    static native String issue(long player);
    static native String stats(long player);
    static native void close(long player);
}
