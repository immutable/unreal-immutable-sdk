package com.immutable.passport;

import android.app.Activity;
import android.content.Context;
import android.content.SharedPreferences;
import android.os.Build;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Base64;

import java.nio.charset.StandardCharsets;
import java.security.KeyStore;
import java.util.Arrays;

import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.SecretKey;
import javax.crypto.spec.GCMParameterSpec;

// Secret storage for the refresh token: an AES-256-GCM key that never leaves the Android Keystore (hardware-backed
// where the device has it) encrypts each value; only the ciphertext is stored, in app-private SharedPreferences.
// The key name is bound in as authenticated data, so a value cannot be swapped under another name.
//
// Every failure is reported as "not stored" / "absent"; callers fail closed. A restored backup brings back
// ciphertext whose key is gone: that reads as absent and the user logs in again.
public final class PassportKeystore {
    private static final String ALIAS = "com.immutable.passport.refresh.v1";
    private static final String PREFS = "com.immutable.passport.store";
    private static final int IV_BYTES = 12;

    private PassportKeystore() {}

    private static SharedPreferences prefs(Context c) {
        return c.getSharedPreferences(PREFS, Context.MODE_PRIVATE);
    }

    private static synchronized SecretKey key(boolean create) throws Exception {
        KeyStore ks = KeyStore.getInstance("AndroidKeyStore");
        ks.load(null);
        if (ks.containsAlias(ALIAS)) {
            try {
                SecretKey existing = (SecretKey) ks.getKey(ALIAS, null);
                if (existing != null) {
                    return existing;
                }
            } catch (Exception invalidated) {
                // fall through: an invalidated key (lock-screen change, restore) is replaced below
            }
            if (!create) {
                return null;
            }
            ks.deleteEntry(ALIAS);  // old ciphertext becomes unreadable; the user simply logs in again
        }
        if (!create) {
            return null;
        }
        if (Build.VERSION.SDK_INT >= 28) {
            try {
                return generate(true);
            } catch (Exception strongBoxUnavailable) {
                // fall through to the regular Keystore
            }
        }
        return generate(false);
    }

    private static SecretKey generate(boolean strongBox) throws Exception {
        KeyGenParameterSpec.Builder b = new KeyGenParameterSpec.Builder(
                ALIAS, KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
                .setBlockModes(KeyProperties.BLOCK_MODE_GCM)
                .setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE)
                .setKeySize(256)
                .setRandomizedEncryptionRequired(true);
        if (strongBox && Build.VERSION.SDK_INT >= 28) {
            b.setIsStrongBoxBacked(true);
        }
        KeyGenerator g = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        g.init(b.build());
        return g.generateKey();
    }

    public static boolean set(Activity activity, String name, String value) {
        try {
            Cipher c = Cipher.getInstance("AES/GCM/NoPadding");
            c.init(Cipher.ENCRYPT_MODE, key(true));  // the Keystore picks a fresh random IV
            c.updateAAD(name.getBytes(StandardCharsets.UTF_8));
            byte[] iv = c.getIV();
            byte[] ct = c.doFinal(value.getBytes(StandardCharsets.UTF_8));
            byte[] blob = new byte[iv.length + ct.length];
            System.arraycopy(iv, 0, blob, 0, iv.length);
            System.arraycopy(ct, 0, blob, iv.length, ct.length);
            // commit(), not apply(): the caller must know the write is durable before it reports login success.
            return prefs(activity).edit().putString(name, Base64.encodeToString(blob, Base64.NO_WRAP)).commit();
        } catch (Exception e) {
            return false;
        }
    }

    public static String get(Activity activity, String name) {
        try {
            String s = prefs(activity).getString(name, null);
            SecretKey k = key(false);
            if (s == null || k == null) {
                return null;
            }
            byte[] blob = Base64.decode(s, Base64.NO_WRAP);
            if (blob.length <= IV_BYTES) {
                return null;
            }
            Cipher c = Cipher.getInstance("AES/GCM/NoPadding");
            c.init(Cipher.DECRYPT_MODE, k, new GCMParameterSpec(128, Arrays.copyOfRange(blob, 0, IV_BYTES)));
            c.updateAAD(name.getBytes(StandardCharsets.UTF_8));
            return new String(c.doFinal(blob, IV_BYTES, blob.length - IV_BYTES), StandardCharsets.UTF_8);
        } catch (Exception e) {
            return null;
        }
    }

    // True when the value is gone afterwards.
    public static boolean erase(Activity activity, String name) {
        try {
            return prefs(activity).edit().remove(name).commit();
        } catch (Exception e) {
            return false;
        }
    }
}
