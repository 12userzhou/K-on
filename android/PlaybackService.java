package org.qingyin.player;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.media.AudioAttributes;
import android.media.AudioFocusRequest;
import android.media.AudioManager;
import android.media.MediaMetadata;
import android.media.session.MediaSession;
import android.media.session.PlaybackState;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;

// The player remains in Qt. Only transport commands and display metadata
// cross this boundary. The service never receives media URLs or account data.
public final class PlaybackService extends Service {
    private static final String CHANNEL = "playback";
    private static final int NOTIFICATION = 11;
    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static final int IMMUTABLE = PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT;
    private static final AudioAttributes MUSIC = new AudioAttributes.Builder()
        .setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MUSIC).build();
    private static native void control(String action, long position);

    private static final class Focus implements AudioManager.OnAudioFocusChangeListener {
        final AudioManager manager;
        final AudioFocusRequest request = new AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN)
            .setAudioAttributes(MUSIC).setOnAudioFocusChangeListener(this, MAIN).build();

        Focus(Context context) {
            manager = context.getApplicationContext().getSystemService(AudioManager.class);
        }

        @Override public void onAudioFocusChange(int change) {
            if (change != AudioManager.AUDIOFOCUS_LOSS && change != AudioManager.AUDIOFOCUS_LOSS_TRANSIENT) return;
            synchronized (PlaybackService.class) {
                if (owner != this) return;
                abandon();
            }
            control("pause", 0);
        }
    }
    private static Focus owner;

    // Called synchronously on the Qt thread before decoding or resuming.
    public static synchronized boolean focus(Context context) {
        if (owner != null) return true;
        Focus f = new Focus(context);
        if (f.manager == null || f.manager.requestAudioFocus(f.request) != AudioManager.AUDIOFOCUS_REQUEST_GRANTED)
            return false;
        owner = f;
        return true;
    }

    private static synchronized void abandon() {
        if (owner == null) return;
        Focus old = owner;
        owner = null;
        old.manager.abandonAudioFocusRequest(old.request);
    }

    // All service and media session state below lives on the Android main thread.
    private static PlaybackService active;
    private static boolean starting;
    private static Snapshot latest;
    private MediaSession session;
    private PendingIntent open;
    private boolean foreground;
    private final Runnable expirePause = () -> {
        if (active == this && latest != null && latest.state == PlaybackState.STATE_PAUSED) shutdown();
    };
    private final BroadcastReceiver headphones = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) {
            if (AudioManager.ACTION_AUDIO_BECOMING_NOISY.equals(intent.getAction()) &&
                    latest != null && latest.state == PlaybackState.STATE_PLAYING) control("pause", 0);
        }
    };

    private static final class Snapshot {
        final int state;
        final String title, artist;
        final long duration, position;
        final boolean seekable;

        Snapshot(int state, String title, String artist, long duration, long position, boolean seekable) {
            this.state = state;
            this.title = title;
            this.artist = artist;
            this.duration = duration;
            this.position = position;
            this.seekable = seekable;
        }
    }

    public static void publish(Context context, int state, String title, String artist,
                               long duration, long position, boolean seekable) {
        Context app = context.getApplicationContext();
        if (state == PlaybackState.STATE_STOPPED || state == PlaybackState.STATE_PAUSED) abandon();
        MAIN.post(() -> {
            if (state == PlaybackState.STATE_STOPPED) {
                shutdown();
                return;
            }
            if (state == PlaybackState.STATE_PAUSED && active == null && !starting) return;
            latest = new Snapshot(state, title, artist, duration, position, seekable);
            if (active != null) active.render();
            else if (!starting) {
                try {
                    app.startForegroundService(new Intent(app, PlaybackService.class));
                    starting = true;
                } catch (IllegalStateException | SecurityException ex) {
                    // Android can reject a background launch. Never restart the
                    // app or continue playing without its visible controls.
                    latest = null;
                    control("stop", 0);
                }
            }
        });
    }

    public static void finishPlayback() {
        abandon();
        MAIN.post(PlaybackService::shutdown);
    }

    private static void shutdown() {
        latest = null;
        if (active == null) return;
        PlaybackService service = active;
        active = null;
        service.session.setActive(false);
        service.stopForeground(STOP_FOREGROUND_REMOVE);
        service.foreground = false;
        service.stopSelf();
    }

    private static void transport(String action, long position) {
        if (latest == null) return;
        if ("pause".equals(action) && latest.state == PlaybackState.STATE_BUFFERING) action = "stop";
        control(action, position);
    }

    @Override public void onCreate() {
        super.onCreate();
        NotificationChannel channel = new NotificationChannel(CHANNEL, "音乐播放", NotificationManager.IMPORTANCE_LOW);
        channel.setShowBadge(false);
        getSystemService(NotificationManager.class).createNotificationChannel(channel);
        Intent launch = getPackageManager().getLaunchIntentForPackage(getPackageName());
        if (launch != null) {
            launch.addFlags(Intent.FLAG_ACTIVITY_REORDER_TO_FRONT | Intent.FLAG_ACTIVITY_SINGLE_TOP);
            open = PendingIntent.getActivity(this, 0, launch, IMMUTABLE);
        }
        session = new MediaSession(this, getApplicationInfo().loadLabel(getPackageManager()).toString());
        session.setPlaybackToLocal(MUSIC);
        session.setSessionActivity(open);
        session.setCallback(new MediaSession.Callback() {
            @Override public void onPlay() { transport("play", 0); }
            @Override public void onPause() { transport("pause", 0); }
            @Override public void onStop() { transport("stop", 0); }
            @Override public void onSkipToPrevious() { transport("previous", 0); }
            @Override public void onSkipToNext() { transport("next", 0); }
            @Override public void onSeekTo(long position) { transport("seek", position); }
        }, MAIN);
        IntentFilter filter = new IntentFilter(AudioManager.ACTION_AUDIO_BECOMING_NOISY);
        if (Build.VERSION.SDK_INT >= 33) registerReceiver(headphones, filter, Context.RECEIVER_NOT_EXPORTED);
        else registerReceiver(headphones, filter);
    }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        starting = false;
        if (latest == null) {
            stopSelf(startId);
            return START_NOT_STICKY;
        }
        active = this;
        if (!foreground) render();
        if (intent != null && intent.getAction() != null) transport(intent.getAction(), 0);
        return START_NOT_STICKY;
    }

    private Notification.Action action(int icon, String name, String command) {
        Intent intent = new Intent(this, PlaybackService.class).setAction(command);
        PendingIntent pending = PendingIntent.getService(this, 0, intent, IMMUTABLE);
        return new Notification.Action.Builder(android.graphics.drawable.Icon.createWithResource(this, icon),
                name, pending).build();
    }

    private void render() {
        Snapshot s = latest;
        boolean paused = s.state == PlaybackState.STATE_PAUSED;
        boolean loading = s.state == PlaybackState.STATE_BUFFERING;
        long actions = PlaybackState.ACTION_PLAY_PAUSE | PlaybackState.ACTION_PLAY |
                PlaybackState.ACTION_PAUSE | PlaybackState.ACTION_SKIP_TO_PREVIOUS |
                PlaybackState.ACTION_SKIP_TO_NEXT | PlaybackState.ACTION_STOP;
        if (s.seekable) actions |= PlaybackState.ACTION_SEEK_TO;
        session.setMetadata(new MediaMetadata.Builder()
                .putString(MediaMetadata.METADATA_KEY_TITLE, s.title)
                .putString(MediaMetadata.METADATA_KEY_ARTIST, s.artist)
                .putLong(MediaMetadata.METADATA_KEY_DURATION, s.duration).build());
        session.setPlaybackState(new PlaybackState.Builder().setActions(actions)
                .setState(s.state, s.position, s.state == PlaybackState.STATE_PLAYING ? 1f : 0f).build());
        session.setActive(true);
        Notification.Builder builder = new Notification.Builder(this, CHANNEL);
        if (Build.VERSION.SDK_INT >= 31)
            builder.setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE);
        Notification notification = builder
                .setStyle(new Notification.MediaStyle().setMediaSession(session.getSessionToken())
                        .setShowActionsInCompactView(0, 1, 2))
                .setSmallIcon(android.R.drawable.ic_media_play)
                .setContentTitle(s.title).setContentText(loading ? "正在加载…" : s.artist)
                .setContentIntent(open).setVisibility(Notification.VISIBILITY_PRIVATE)
                .setOnlyAlertOnce(true).setOngoing(!paused).setShowWhen(false)
                .setCategory(Notification.CATEGORY_TRANSPORT)
                .addAction(action(android.R.drawable.ic_media_previous, "上一首", "previous"))
                .addAction(paused ? action(android.R.drawable.ic_media_play, "播放", "play")
                                  : action(android.R.drawable.ic_media_pause, "暂停", "pause"))
                .addAction(action(android.R.drawable.ic_media_next, "下一首", "next"))
                .addAction(action(android.R.drawable.ic_menu_close_clear_cancel, "停止", "stop")).build();
        if (!foreground) {
            startForeground(NOTIFICATION, notification);
            foreground = true;
        } else {
            getSystemService(NotificationManager.class).notify(NOTIFICATION, notification);
        }
        MAIN.removeCallbacks(expirePause);
        if (paused) MAIN.postDelayed(expirePause, 5 * 60_000L);
    }

    @Override public void onTaskRemoved(Intent rootIntent) {
        transport("stop", 0);
        finishPlayback();
        super.onTaskRemoved(rootIntent);
    }

    @Override public void onDestroy() {
        MAIN.removeCallbacks(expirePause);
        unregisterReceiver(headphones);
        session.release();
        if (active == this) {
            active = null;
            transport("stop", 0);
            latest = null;
            abandon();
        }
        super.onDestroy();
    }

    @Override public IBinder onBind(Intent intent) { return null; }
}
