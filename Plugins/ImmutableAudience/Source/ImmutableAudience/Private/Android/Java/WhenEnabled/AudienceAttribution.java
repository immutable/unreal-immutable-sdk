package com.immutable.audience;

import android.content.Context;

import com.android.installreferrer.api.InstallReferrerClient;
import com.android.installreferrer.api.InstallReferrerStateListener;
import com.google.android.gms.ads.identifier.AdvertisingIdClient;

import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

// Reads the Android advertising ID for this launch (kept in memory by AudienceAdIdFiles, never on disk) and fetches the
// Play Install Referrer into the cache for the next launch. The ad-ID call must not run on the main thread. Only in
// builds where mobile attribution was on, because it needs the two Google Play libraries.
public final class AudienceAttribution {
    private static final ExecutorService POOL = Executors.newSingleThreadExecutor();

    private AudienceAttribution() {}

    // Called only at Full consent.
    public static void refresh(final Context ctx) {
        final int mine = AudienceAdIdFiles.currentEpoch();
        final int ticket = AudienceAdIdFiles.beginRead();
        try {
            POOL.execute(new Runnable() {
                @Override
                public void run() {
                    String id = null;
                    boolean limited = false;
                    try {
                        // The referrer connects without blocking, so it goes first and a slow ad-ID read does not delay it.
                        try {
                            fetchReferrer(ctx, mine);
                        } catch (Throwable t) {
                            // No referrer this launch; the ad-ID read still runs.
                        }
                        AdvertisingIdClient.Info info = AdvertisingIdClient.getAdvertisingIdInfo(ctx);
                        if (info != null && info.getId() != null) {
                            // Both or neither: an ID without its limit flag must never be kept.
                            String gotId = info.getId();
                            boolean gotLimited = info.isLimitAdTrackingEnabled();
                            id = gotId;
                            limited = gotLimited;
                        }
                    } catch (Throwable t) {
                        // Play services missing or ad ID unavailable: no answer.
                    } finally {
                        // Always, so the core does not wait out the whole hold for a read that died.
                        AudienceAdIdFiles.finishRead(ticket, id, limited);
                    }
                }
            });
        } catch (Throwable t) {
            AudienceAdIdFiles.finishRead(ticket, null, false);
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
                                AudienceAdIdFiles.write(ctx, "install_referrer", ref, mine);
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
}
