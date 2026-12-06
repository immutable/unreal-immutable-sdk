package com.epicgames.unreal;
public class GameActivity extends android.app.Activity {
  public static native void passportRedirect(String url);
  public static native void passportCancelled();
  public static native void audienceDeepLink(String url);
}
