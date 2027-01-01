package ge.nikka.interp;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.os.IBinder;
import android.util.Log;
import android.widget.Toast;

public final class PlaySvc extends Service implements RootLink.Monitor, SharedPreferences.OnSharedPreferenceChangeListener {
    private static final String CHANNEL = "play";
    private static final int NOTICE = 1;
    static boolean running;
    private RootLink link;
    private String appLabel;
    private NotificationManager notes;
    private SharedPreferences options;

    static void channel(Context ctx) {
        NotificationManager mgr = (NotificationManager)ctx.getSystemService(NOTIFICATION_SERVICE);
        mgr.createNotificationChannel(new NotificationChannel(CHANNEL, "Frame generation",
                NotificationManager.IMPORTANCE_LOW));
    }

    public void onCreate() {
        super.onCreate();
        channel(this);
        notes = (NotificationManager)getSystemService(NOTIFICATION_SERVICE);
        options = getSharedPreferences("options", MODE_PRIVATE);
        options.registerOnSharedPreferenceChangeListener(this);
    }

    private Notification notice(String text) {
        Intent stop = new Intent(this, PlaySvc.class).setAction("stop");
        PendingIntent end = PendingIntent.getService(this, 0, stop, PendingIntent.FLAG_IMMUTABLE);
        return new Notification.Builder(this, CHANNEL).setSmallIcon(R.drawable.notice)
                .setContentTitle(appLabel + " · Frame generation").setContentText(text).setOnlyAlertOnce(true)
                .setStyle(new Notification.BigTextStyle().bigText(text))
                .setOngoing(true).addAction(android.R.drawable.ic_media_pause, "End session", end).build();
    }

    public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent == null || "stop".equals(intent.getAction())) {
            stopSelf();
            return START_NOT_STICKY;
        }
        boolean recover = (flags & (START_FLAG_REDELIVERY | START_FLAG_RETRY)) != 0;
        boolean launch = !recover && intent.getBooleanExtra("launch", true);
        if (link != null) link.close();
        String target = Target.name(intent.getStringExtra("app") != null ? intent.getStringExtra("app") :
                options.getString("app", RootSide.GAME));
        appLabel = Target.label(getPackageManager(), target);
        running = true;
        startForeground(NOTICE, notice((launch ? "Starting " : "Waiting for ") + appLabel));
        link = new RootLink(getApplicationInfo(), android.os.Process.myUid() / 100000,
                intent.getIntExtra("panel", 0), intent.getIntExtra("fps", 0),
                intent.getIntExtra("hz", MainActivity.MAX), intent.getIntExtra("edge", MainActivity.NATIVE),
                launch, options.getInt("overlay", MainActivity.HUD_SIZE), target, options.getBoolean("npu", true), this);
        link.start();
        return START_REDELIVER_INTENT;
    }

    public void ready(int display) { status("Waiting for game frames"); }

    public void onSharedPreferenceChanged(SharedPreferences prefs, String name) {
        if (("overlay".equals(name) || "npu".equals(name)) && link != null)
            link.settings(prefs.getInt("overlay", MainActivity.HUD_SIZE), prefs.getBoolean("npu", true));
    }

    public void status(String text) { notes.notify(NOTICE, notice(text)); }
    public void ended() { stopSelf(); }

    public void failed(String reason) {
        Log.e("Interp", reason);
        Toast.makeText(this, "Frame generation ended. " + reason, Toast.LENGTH_LONG).show();
        stopSelf();
    }

    public void onDestroy() {
        running = false;
        options.unregisterOnSharedPreferenceChangeListener(this);
        if (link != null) link.close();
        stopForeground(STOP_FOREGROUND_REMOVE);
        super.onDestroy();
    }

    public IBinder onBind(Intent intent) { return null; }
}
