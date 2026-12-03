package com.immutable.passport;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;

import com.epicgames.unreal.GameActivity;

// Receives the login redirect (custom scheme or verified https App Link), hands the URL to the native core and
// returns to the game. Nothing in the URL is trusted here: the core checks the state and uses the PKCE verifier.
public class PassportRedirectActivity extends Activity {
    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        PassportBrowser.redirectReceived();
        Uri data = getIntent() == null ? null : getIntent().getData();
        if (data != null) {
            try {
                GameActivity.passportRedirect(data.toString());
            } catch (UnsatisfiedLinkError gameNotRunning) {
                // The game process was killed while the browser was open: the login state is gone, so there is
                // nothing to complete. Just bring the game back.
            }
        }
        Intent back = new Intent(this, GameActivity.class);
        back.addFlags(Intent.FLAG_ACTIVITY_REORDER_TO_FRONT | Intent.FLAG_ACTIVITY_SINGLE_TOP);
        startActivity(back);
        finish();
    }
}
