package com.immutable.passport;

import android.app.Activity;
import android.app.Application;
import android.net.Uri;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;

import androidx.browser.customtabs.CustomTabsIntent;

import com.epicgames.unreal.GameActivity;

// Opens the login page in a Custom Tab (the user's real browser, with its saved sessions and passkeys), which is what
// RFC 8252 asks of a native app. The game's own process never sees the page.
//
// A Custom Tab gives no "closed" signal. Instead: if the game comes back to the foreground after the tab was
// shown and no redirect arrives within a short grace period, the player abandoned the login.
public final class PassportBrowser {
    // Long enough for a redirect to be delivered before the game resumes, short enough to feel immediate.
    static final long GRACE_MS = 1500;

    private static final Handler MAIN = new Handler(Looper.getMainLooper());
    private static boolean watching;       // main thread only
    private static boolean leftGame;       // the game was paused after the tab opened
    private static boolean registered;
    private static int generation;         // invalidates a pending check when a new login starts or a redirect lands

    private PassportBrowser() {}

    public static boolean open(final Activity activity, final String url) {
        try {
            final Uri uri = Uri.parse(url);
            if (!"https".equals(uri.getScheme())) {
                return false;
            }
            activity.runOnUiThread(new Runnable() {
                @Override
                public void run() {
                    watch(activity);
                    try {
                        new CustomTabsIntent.Builder()
                                .setShareState(CustomTabsIntent.SHARE_STATE_OFF)
                                .build()
                                .launchUrl(activity, uri);
                    } catch (RuntimeException noBrowser) {
                        // No browser installed (some TV and headset builds): end the login instead of crashing the game.
                        stopWatching();
                        try {
                            GameActivity.passportCancelled();
                        } catch (UnsatisfiedLinkError gameNotRunning) {
                            // Nothing to cancel if the native side is gone.
                        }
                    }
                }
            });
            return true;
        } catch (Exception e) {
            return false;
        }
    }

    private static String stashed;

    public static synchronized void stashRedirect(String url) {
        stashed = url;
    }

    // Returns the redirect that arrived before the game was running, once.
    public static synchronized String takeStashedRedirect() {
        String s = stashed;
        stashed = null;
        return s;
    }

    // Called by PassportRedirectActivity before it forwards the URL: the login is not abandoned.
    public static void redirectReceived() {
        MAIN.post(new Runnable() {
            @Override
            public void run() {
                stopWatching();
            }
        });
    }

    private static void watch(final Activity game) {
        watching = true;
        leftGame = false;
        generation++;
        if (registered) {
            return;
        }
        registered = true;
        game.getApplication().registerActivityLifecycleCallbacks(new Application.ActivityLifecycleCallbacks() {
            @Override
            public void onActivityPaused(Activity a) {
                if (watching && a == game) {
                    leftGame = true;
                }
            }

            @Override
            public void onActivityResumed(Activity a) {
                if (!watching || !leftGame || a != game) {
                    return;
                }
                final int mine = ++generation;
                MAIN.postDelayed(new Runnable() {
                    @Override
                    public void run() {
                        if (watching && generation == mine) {
                            stopWatching();
                            try {
                                GameActivity.passportCancelled();
                            } catch (UnsatisfiedLinkError gameNotRunning) {
                                // Nothing to cancel if the native side is gone.
                            }
                        }
                    }
                }, GRACE_MS);
            }

            @Override public void onActivityCreated(Activity a, Bundle b) {}
            @Override public void onActivityStarted(Activity a) {}
            @Override public void onActivityStopped(Activity a) {}
            @Override public void onActivitySaveInstanceState(Activity a, Bundle b) {}
            @Override public void onActivityDestroyed(Activity a) {}
        });
    }

    private static void stopWatching() {
        watching = false;
        leftGame = false;
        generation++;
    }
}
