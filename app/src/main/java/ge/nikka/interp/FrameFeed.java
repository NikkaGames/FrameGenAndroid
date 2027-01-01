package ge.nikka.interp;

import android.content.ContentProvider;
import android.content.ContentValues;
import android.database.Cursor;
import android.net.Uri;
import android.os.Binder;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.view.Surface;
import java.util.UUID;

public class FrameFeed extends ContentProvider {
    static final String AUTH = "ge.nikka.interp.frames";
    private static String ticket;
    private static Bundle feed;

    static synchronized String offer(Surface surface, int w, int h, int dpi, int fps, String app, ParcelFileDescriptor meter) {
        ticket = UUID.randomUUID().toString();
        feed = new Bundle();
        feed.putParcelable("surface", surface);
        feed.putParcelable("meter", meter);
        feed.putInt("width", w);
        feed.putInt("height", h);
        feed.putInt("dpi", dpi);
        feed.putInt("fps", fps);
        feed.putString("app", app);
        return ticket;
    }

    static synchronized void cancel(String key) {
        if (key != null && key.equals(ticket)) {
            feed = null;
            ticket = null;
        }
    }

    @Override public Bundle call(String method, String key, Bundle extras) {
        if (Binder.getCallingUid() != 0) throw new SecurityException("Root required");
        synchronized (FrameFeed.class) {
            if (!"open".equals(method) || key == null || !key.equals(ticket))
                throw new IllegalStateException("The game session has ended");
            Bundle result = feed;
            cancel(key);
            return result;
        }
    }

    @Override public boolean onCreate() { return true; }

    @Override public Cursor query(Uri u, String[] p, String s, String[] a, String o) {
        throw new UnsupportedOperationException();
    }

    @Override public String getType(Uri u) { return null; }
    @Override public Uri insert(Uri u, ContentValues v) { throw new UnsupportedOperationException(); }
    @Override public int delete(Uri u, String s, String[] a) { throw new UnsupportedOperationException(); }

    @Override public int update(Uri u, ContentValues v, String s, String[] a) {
        throw new UnsupportedOperationException();
    }
}
