package ge.nikka.interp;

import android.content.Context;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.os.Binder;
import android.os.Build;
import android.os.Bundle;
import android.os.IBinder;
import android.view.Surface;
import java.io.IOException;

final class GameDisp {
    // The same external-provider Binder protocol used by Android's content command.
    static Bundle acquire(String key, int user) throws Exception {
        Class<?> api = Class.forName("android.app.IActivityManager");
        Object am = Class.forName("android.app.ActivityManager").getMethod("getService").invoke(null);
        IBinder token = new Binder();
        Object holder = api.getMethod("getContentProviderExternal", String.class, Integer.TYPE,
                IBinder.class, String.class).invoke(am, FrameFeed.AUTH, user, token, "Interp");
        if (holder == null) throw new IOException("The frame surface provider is unavailable");
        try {
            Object peer = holder.getClass().getField("provider").get(holder);
            Class<?> iface = Class.forName("android.content.IContentProvider");
            if (Build.VERSION.SDK_INT >= 31) {
                Class<?> src = Class.forName("android.content.AttributionSource");
                Object root = src.getConstructor(Integer.TYPE, String.class, String.class)
                        .newInstance(0, "root", null);
                return (Bundle)iface.getMethod("call", src, String.class, String.class, String.class,
                        Bundle.class).invoke(peer, root, FrameFeed.AUTH, "open", key, null);
            }
            if (Build.VERSION.SDK_INT == 30) {
                return (Bundle)iface.getMethod("call", String.class, String.class, String.class,
                        String.class, String.class, Bundle.class)
                        .invoke(peer, "root", null, FrameFeed.AUTH, "open", key, null);
            }
            return (Bundle)iface.getMethod("call", String.class, String.class, String.class,
                    String.class, Bundle.class).invoke(peer, "root", FrameFeed.AUTH, "open", key, null);
        } finally {
            api.getMethod("removeContentProviderExternalAsUser", String.class, IBinder.class,
                    Integer.TYPE).invoke(am, FrameFeed.AUTH, token, user);
        }
    }

    static Context context() throws Exception {
        Class<?> at = Class.forName("android.app.ActivityThread");
        Object thread = at.getMethod("systemMain").invoke(null);
        return (Context)at.getMethod("getSystemContext").invoke(thread);
    }

    static VirtualDisplay sink(DisplayManager dm, Surface feed, int w, int h, int dpi, float hz)
            throws Exception {
        Class<?> cfg = Class.forName("android.hardware.display.VirtualDisplayConfig");
        Class<?> builder = Class.forName(cfg.getName() + "$Builder");
        Object b = builder.getConstructor(String.class, Integer.TYPE, Integer.TYPE, Integer.TYPE)
                .newInstance(GameSize.CAPTURE, w, h, dpi);
        builder.getMethod("setSurface", Surface.class).invoke(b, feed);
        builder.getMethod("setFlags", Integer.TYPE).invoke(b, DisplayManager.VIRTUAL_DISPLAY_FLAG_OWN_CONTENT_ONLY);
        builder.getMethod("setRequestedRefreshRate", Float.TYPE).invoke(b, hz);
        return (VirtualDisplay)dm.getClass().getMethod("createVirtualDisplay", cfg)
                .invoke(dm, builder.getMethod("build").invoke(b));
    }

    static VirtualDisplay open(Surface surface, int w, int h, int dpi, int fps) throws Exception {
        Context ctx = context();
        DisplayManager dm = (DisplayManager)ctx.getSystemService(Context.DISPLAY_SERVICE);
        // Play Games Services needs to look up the display from another UID.
        int flags = DisplayManager.VIRTUAL_DISPLAY_FLAG_PUBLIC |
                DisplayManager.VIRTUAL_DISPLAY_FLAG_OWN_CONTENT_ONLY | (1 << 8); // Destroy tasks on removal.
        if (Build.VERSION.SDK_INT >= 30) flags |= 1 << 10; // TRUSTED, granted to the root creator.
        if (Build.VERSION.SDK_INT >= 34) {
            // OWN_FOCUS lets Unity keep rendering while the physical display handles the user's touch.
            flags |= 1 << 14;
            if (Build.VERSION.SDK_INT >= 35) flags |= 1 << 16; // STEAL_TOP_FOCUS_DISABLED
            Class<?> cfg = Class.forName("android.hardware.display.VirtualDisplayConfig");
            Class<?> builder = Class.forName(cfg.getName() + "$Builder");
            Object b = builder.getConstructor(String.class, Integer.TYPE, Integer.TYPE, Integer.TYPE)
                    .newInstance("Interp game", w, h, dpi);
            builder.getMethod("setSurface", Surface.class).invoke(b, surface);
            builder.getMethod("setFlags", Integer.TYPE).invoke(b, flags);
            builder.getMethod("setRequestedRefreshRate", Float.TYPE).invoke(b, (float)fps);
            return (VirtualDisplay)dm.getClass().getMethod("createVirtualDisplay", cfg)
                    .invoke(dm, builder.getMethod("build").invoke(b));
        }
        return dm.createVirtualDisplay("Interp game", w, h, dpi, surface, flags);
    }
}
