package ge.nikka.interp;

import android.content.res.AssetManager;
import android.graphics.SurfaceTexture;
import android.graphics.Rect;
import android.view.Surface;

final class Player {
    static { System.loadLibrary("interp"); }
    static native Rect hudRect(int w, int h, int pct);
    static native void overlay(long player, int pct);
    static native long open(AssetManager assets, SurfaceTexture input, Surface out, int w, int h, int fps, float hz);
    static native void rate(long player, float hz);
    static native void panel(long player, float hz);
    static native boolean shown(long player);
    static native String issue(long player);
    static native String stats(long player);
    static native void close(long player);
}
