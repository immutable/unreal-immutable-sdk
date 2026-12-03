package com.immutable.audience;

import android.content.Context;

import com.android.installreferrer.api.InstallReferrerClient;
import com.android.installreferrer.api.InstallReferrerStateListener;
import com.google.android.gms.ads.identifier.AdvertisingIdClient;

import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.Charset;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

// Android advertising ID and Play Install Referrer, cached on disk for the NEXT launch: both calls finish after
// game_launch has gone out, and the ad-ID call must not run on the main thread. The core decides who may read them
// (Full consent only); this class just fetches, caches and deletes.
public final class AudienceAttribution {
    private static final Charset UTF8 = Charset.forName("UTF-8");
    private static final ExecutorService POOL = Executors.newSingleThreadExecutor();
    private static final Object LOCK = new Object();
    private static int epoch;  // bumped by clear(): a fetch that started before it must write nothing

    private AudienceAttribution() {}

    private static File dir(Context ctx) {
        File d = new File(ctx.getFilesDir(), "imtbl_audience");
        if (!d.isDirectory()) {
            d.mkdirs();
        }
        return d;
    }

    // "gaid": "<id>\n<0|1>" or empty. "install_referrer": the referrer string or empty.
    public static String readCached(Context ctx, String name) {
        try {
            File f = new File(dir(ctx), safe(name));
            if (!f.isFile()) {
                return "";
            }
            java.io.FileInputStream in = new java.io.FileInputStream(f);
            try {
                byte[] buf = new byte[(int) Math.min(f.length(), 8192)];
                int n = in.read(buf);
                return n <= 0 ? "" : new String(buf, 0, n, UTF8);
            } finally {
                in.close();
            }
        } catch (Exception e) {
            return "";
        }
    }

    // Fetches both values in the background. Call only at Full consent.
    public static void refresh(final Context ctx) {
        final int mine;
        synchronized (LOCK) {
            mine = epoch;
        }
        POOL.execute(new Runnable() {
            @Override
            public void run() {
                try {
                    AdvertisingIdClient.Info info = AdvertisingIdClient.getAdvertisingIdInfo(ctx);
                    if (info != null && info.getId() != null) {
                        write(ctx, "gaid", info.getId() + "\n" + (info.isLimitAdTrackingEnabled() ? "1" : "0"), mine);
                    }
                } catch (Exception e) {
                    // Play services missing or ad ID unavailable: nothing to cache.
                }
                fetchReferrer(ctx, mine);
            }
        });
    }

    // Consent fell below Full: delete the cache. The core keeps its own "referrer already sent" marker.
    public static void clear(Context ctx) {
        synchronized (LOCK) {
            epoch++;
            new File(dir(ctx), "gaid").delete();
            new File(dir(ctx), "install_referrer").delete();
        }
    }

    private static void fetchReferrer(final Context ctx, final int mine) {
        try {
            final InstallReferrerClient client = InstallReferrerClient.newBuilder(ctx).build();
            client.startConnection(new InstallReferrerStateListener() {
                @Override
                public void onInstallReferrerSetupFinished(int code) {
                    try {
                        if (code == InstallReferrerClient.InstallReferrerResponse.OK) {
                            String ref = client.getInstallReferrer().getInstallReferrer();
                            if (ref != null && !ref.isEmpty()) {
                                write(ctx, "install_referrer", ref, mine);
                            }
                        }
                    } catch (Exception e) {
                        // Not available on this device.
                    } finally {
                        try {
                            client.endConnection();
                        } catch (Exception ignored) {
                        }
                    }
                }

                @Override
                public void onInstallReferrerServiceDisconnected() {}
            });
        } catch (Exception e) {
            // No Play Store: no referrer.
        }
    }

    private static void write(Context ctx, String name, String value, int mine) throws java.io.IOException {
        synchronized (LOCK) {
            if (mine != epoch) {
                return;  // consent dropped while this fetch was running
            }
            File tmp = new File(dir(ctx), name + ".tmp");
            FileOutputStream out = new FileOutputStream(tmp);
            try {
                out.write(value.getBytes(UTF8));
                out.getFD().sync();
            } finally {
                out.close();
            }
            if (!tmp.renameTo(new File(dir(ctx), name))) {
                tmp.delete();
            }
        }
    }

    private static String safe(String name) {
        return "gaid".equals(name) ? "gaid" : "install_referrer";
    }
}
