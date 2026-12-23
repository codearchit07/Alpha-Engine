package com.alpha.naty;

import android.app.Activity;
import android.content.res.AssetManager;

public class Qua {
    static {
        // ── Load c++_shared first — libmain.so depends on it ──────────────────
        try {
            System.loadLibrary("c++_shared");
            android.util.Log.e("NATIVE", "c++_shared loaded");
        } catch (Throwable e) {
            android.util.Log.e("NATIVE", "c++_shared FAILED: " + e.toString());
            // Not fatal on some devices — continue
        }

        // ── libpng16 and libfreetype are statically linked into libmain.so.  ──
        // They do NOT exist as .so files on device.
        // Loading them here causes UnsatisfiedLinkError which would prevent
        // libmain.so from ever loading.  DO NOT attempt to load them.

        // ── Load the engine ───────────────────────────────────────────────────
        try {
            System.loadLibrary("main");
            android.util.Log.e("NATIVE", "libmain.so loaded OK");
        } catch (Throwable e) {
            android.util.Log.e("NATIVE", "libmain.so LOAD FAILED: " + e.toString());
            android.util.Log.e("NATIVE", android.util.Log.getStackTraceString(e));
        }
    }

    public native void setDensity(float d);
    public native void init(AssetManager assetManager, Activity act, float density);
    public native void reinit();
    public native void resize(int w, int h);
    public native void render();
    public static native void notifyWebHidden();
    public native void touchMulti(float[] xs, float[] ys, int[] ids, int[] actions, int count);
    // Scripts' input: full touch phases (0 began, 1 moved, 3 ended, 4 cancelled) + pressure + event time, and keys (action 0 down / 1 up).
    // key() returns true when a script consumed the key (the Activity then swallows it).
    public native void inputTouch(float[] xs, float[] ys, int[] ids, int[] phases, float[] pressures, long timeMs, int count);
    public native boolean key(int action, int keyCode, int metaState, int unicode, boolean repeat, long timeMs);
    public native void pause();
    public native void resume();
    public native void destroy();
    public native void nativeOnTextChanged(String text);
    public native void nativeOnSubmit();

    // True once the engine core (renderer booted, fonts loaded, caches ready)
    // has finished initializing in Qua_init(). Does NOT mean world/match data
    // is loaded yet — that's tracked separately by the in-engine loading
    // screen. Polled by MainActivity's splash overlay to decide when it's
    // safe to dismiss (see MainActivity.SplashController).
    public static native boolean isCoreReady();
}
