package com.immutable.passport;

import android.app.Activity;
import android.net.Uri;

import androidx.browser.customtabs.CustomTabsIntent;

// Opens the login page in a Custom Tab (the user's real browser, with its saved sessions and passkeys), which is what
// RFC 8252 asks of a native app. The game's own process never sees the page.
public final class PassportBrowser {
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
                    new CustomTabsIntent.Builder()
                            .setShareState(CustomTabsIntent.SHARE_STATE_OFF)
                            .build()
                            .launchUrl(activity, uri);
                }
            });
            return true;
        } catch (Exception e) {
            return false;
        }
    }
}
