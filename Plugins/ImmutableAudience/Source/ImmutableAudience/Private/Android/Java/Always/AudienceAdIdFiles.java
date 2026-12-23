package com.immutable.audience;

import android.content.Context;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.Charset;

// The Play Install Referrer cache file, and this launch's advertising ID read. This class needs no Google Play library
// and is in every Android build, so a build with mobile attribution off can still delete what an earlier build cached.
// The advertising ID is never written to disk: it lives in memory for this process only, and is read again at each
// launch. The core decides who may read the values (Full consent only); this class only stores and deletes them.
public final class AudienceAdIdFiles {
    private static final Charset UTF8 = Charset.forName("UTF-8");
    private static final Object LOCK = new Object();
    // The only names this class ever touches. A name from anywhere else is ignored.
    private static final String[] NAMES = {"gaid", "gaid.tmp", "install_referrer", "install_referrer.tmp"};
    private static int epoch;  // bumped by every delete: a fetch that started before it must write nothing

    private static final int NO_READ = 0;
    private static final int READING = 1;
    private static final int READ_DONE = 2;
    private static final String ZERO_ID = "00000000-0000-0000-0000-000000000000";
    // The advertising ID read of this process, all guarded by LOCK. readId tells reads apart: a delete or a newer read
    // invalidates the older one.
    private static int readId;
    private static int readState = NO_READ;
    private static String readValue = "";   // empty when limited or the read failed
    private static boolean readLimited;
    private static boolean readOk;

    private AudienceAdIdFiles() {}

    // Outside the backup set, so a restore onto another device never brings back this device's advertising ID.
    private static File dir(Context ctx, boolean create) {
        File base = ctx.getNoBackupFilesDir();
        if (base == null) {
            base = ctx.getFilesDir();
        }
        File d = new File(base, "imtbl_audience");
        if (create && !d.isDirectory()) {
            d.mkdirs();
        }
        return d;
    }

    private static boolean isKnown(String name) {
        for (String known : NAMES) {
            if (known.equals(name)) {
                return true;
            }
        }
        return false;
    }

    // The cached install referrer string, or empty.
    public static String readReferrer(Context ctx) {
        try {
            File f = new File(dir(ctx, false), "install_referrer");
            if (!f.isFile()) {
                return "";
            }
            FileInputStream in = new FileInputStream(f);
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

    // This launch's advertising ID read: "pending" while it runs, "" when it finished with no answer (or none was
    // started), otherwise "<id>\n<0|1>" (the id is empty when the user limits ad tracking, and 1 means limited).
    public static String readGaid() {
        synchronized (LOCK) {
            if (readState == READING) {
                return "pending";
            }
            if (readState != READ_DONE || !readOk) {
                return "";
            }
            return readValue + "\n" + (readLimited ? "1" : "0");
        }
    }

    // Marks a new read as running and returns its ticket. The previous read's result is dropped, never reused.
    static int beginRead() {
        synchronized (LOCK) {
            readState = READING;
            readValue = "";
            readLimited = false;
            readOk = false;
            return ++readId;
        }
    }

    // Records the read's result unless a delete or a newer read replaced it. id is null when there was no answer. The
    // all-zeros id, which Android returns after the user deletes it, counts as limited, and a limited id is not kept.
    static void finishRead(int ticket, String id, boolean limited) {
        synchronized (LOCK) {
            if (ticket != readId || readState != READING) {
                return;
            }
            readOk = id != null;
            readLimited = limited || ZERO_ID.equals(id);
            readValue = readOk && !readLimited ? id : "";
            readState = READ_DONE;
        }
    }

    // Deletes the named files, one name per line, and returns the names that are still there, one per line. An unknown
    // name is skipped. A name that could not be checked counts as still there. Also stops any fetch that is running and
    // forgets the advertising ID read.
    public static String deleteNamed(Context ctx, String names) {
        StringBuilder left = new StringBuilder();
        synchronized (LOCK) {
            epoch++;
            readId++;
            readState = NO_READ;
            readValue = "";
            readLimited = false;
            readOk = false;
            for (String name : names.split("\n")) {
                if (!isKnown(name)) {
                    continue;
                }
                try {
                    File f = new File(dir(ctx, false), name);
                    if (f.exists() && !f.delete() && f.exists()) {
                        left.append(name).append('\n');
                    }
                } catch (Exception e) {
                    left.append(name).append('\n');
                }
            }
        }
        return left.toString();
    }

    // Starts reading the advertising ID for this launch and fetching the install referrer for the next one.
    // AudienceAttribution is in the build only when mobile attribution was on when the game was built, so it is looked
    // up here and a build without it does nothing (readGaid then reports no answer).
    public static void refresh(Context ctx) {
        try {
            Class.forName("com.immutable.audience.AudienceAttribution").getMethod("refresh", Context.class).invoke(null, ctx);
        } catch (Throwable t) {
            // Attribution is not in this build.
        }
    }

    static int currentEpoch() {
        synchronized (LOCK) {
            return epoch;
        }
    }

    // Writes through a .tmp, so a reader never sees half a value. Only the install referrer is ever written.
    static void write(Context ctx, String name, String value, int mine) throws IOException {
        synchronized (LOCK) {
            if (mine != epoch || !"install_referrer".equals(name)) {
                return;  // consent dropped while this fetch was running
            }
            File tmp = new File(dir(ctx, true), name + ".tmp");
            FileOutputStream out = new FileOutputStream(tmp);
            try {
                out.write(value.getBytes(UTF8));
                out.getFD().sync();
            } finally {
                out.close();
            }
            if (!tmp.renameTo(new File(dir(ctx, true), name))) {
                tmp.delete();
            }
        }
    }
}
