package com.alpha.naty;

import android.app.Activity;
import android.opengl.GLSurfaceView;
import android.os.Build;
import android.os.Bundle;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowManager;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;
import android.content.res.AssetManager;
import java.io.File;
import android.content.Intent;
import android.net.Uri;
import android.text.Editable;
import android.text.TextWatcher;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.widget.ImageView;
import android.os.Handler;
import android.os.Looper;
import java.io.InputStream;

import javax.microedition.khronos.egl.EGL10;
import javax.microedition.khronos.egl.EGLConfig;
import javax.microedition.khronos.egl.EGLDisplay;
import javax.microedition.khronos.opengles.GL10;

// ─────────────────────────────────────────────────────────────────────────────
// MainActivity — Android entry point for the AlphaUI engine.
//
// Multi-touch design:
//   MotionEvent carries multiple pointers.  For each frame we iterate all
//   active pointers and classify each one as DOWN / MOVE / UP based on the
//   event's action and the pointer index that triggered the action.
//
//   The per-pointer data is packed into parallel float[]/int[] arrays and
//   sent to the native layer in a single JNI call (touchMulti) to avoid
//   repeated JNI crossings per finger.
//
//   Primary pointer (id == 0) also drives the legacy single-touch path so
//   that Views that don't care about multi-touch continue to work normally.
// ─────────────────────────────────────────────────────────────────────────────
public class MainActivity extends Activity {

    private Qua ui;
    private GLSurfaceView glView;
    private WebView webView;
    private EditText hiddenEdit;
    private FrameLayout root;

    // ── Splash screen ────────────────────────────────────────────────────
    // Shown from assets://splash_screen.jpg the instant the window is up,
    // stays on screen for at least SPLASH_MIN_MS and until the native engine
    // core (Qua.isCoreReady()) has finished booting — whichever is longer.
    // "Ready" means the FIRST SCENE is loaded (or failed to load): the engine
    // draws no loading UI of its own, the splash covers the whole start-up.
    // Later scene switches show the script-driven loading screen (Loading.gs).
    private static final long SPLASH_MIN_MS   = 1400L;
    private static final long SPLASH_POLL_MS  = 50L;
    private ImageView splashView;
    private long       splashStartMs;
    private final Handler splashHandler = new Handler(Looper.getMainLooper());
    private final Runnable splashPoll = new Runnable() {
        @Override public void run() {
            boolean minTimeElapsed = (System.currentTimeMillis() - splashStartMs) >= SPLASH_MIN_MS;
            boolean coreReady;
            try {
                coreReady = Qua.isCoreReady();
            } catch (Throwable e) {
                // Native lib not loaded yet / method missing — keep waiting
                // rather than crash; will retry on the next poll.
                coreReady = false;
            }
            if (minTimeElapsed && coreReady) {
                dismissSplash();
            } else {
                splashHandler.postDelayed(this, SPLASH_POLL_MS);
            }
        }
    };

    // Decodes assets://splash_screen.jpg and shows it full-screen, on top of
    // everything else added to `root` so far. Safe no-op if the asset is
    // missing (logs and just skips the splash rather than crashing launch).
    // Mandatory: something covers the screen for at least SPLASH_MIN_MS no
    // matter what — if assets://splash_screen.jpg can't be decoded, fall
    // back to a plain branded background instead of skipping the splash
    // (skipping used to mean splashStartMs/splashPoll never even started).
    private void showSplash() {
        Bitmap bmp = null;
        try (InputStream in = getAssets().open("splash_screen.jpg")) {
            bmp = BitmapFactory.decodeStream(in);
        } catch (Exception e) {
            android.util.Log.e("Splash", "assets://splash_screen.jpg missing/unreadable: " + e);
        }

        splashView = new ImageView(this);
        if (bmp != null) {
            splashView.setScaleType(ImageView.ScaleType.CENTER_CROP);
            splashView.setImageBitmap(bmp);
        }
        splashView.setBackgroundColor(0xFF1A1226); // brand dark fallback — always visible even without the jpg

        root.addView(splashView, new FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.MATCH_PARENT,
                FrameLayout.LayoutParams.MATCH_PARENT));

        splashStartMs = System.currentTimeMillis();
        splashHandler.postDelayed(splashPoll, SPLASH_POLL_MS);
    }

    // Fades the splash out and removes it, handing the screen over to the
    // GL surface (which by now shows the first scene).
    private void dismissSplash() {
        if (splashView == null) return;
        final ImageView v = splashView;
        splashView = null;
        v.animate().alpha(0f).setDuration(250).withEndAction(() -> {
            if (v.getParent() == root) root.removeView(v);
        }).start();
    }
    // ── EGL config chooser ────────────────────────────────────────────────
    // WHY: GLSurfaceView's built-in chooser asks for depth >= 16 and prefers an
    // EXACT depth match. eglChooseConfig lists smaller depth first, so wherever
    // a D16 config exists (Adreno: GL_DUMP shows "Depth bits: 16, Stencil: 0")
    // you get a 16-bit depth buffer. Mali exposes no D16 config, so the Poco
    // silently got D24S8 (GL_DUMP: "Depth bits: 24, Stencil: 8"). Only 3D uses
    // the depth buffer — 2D/UI/sky don't — which matches "3D-only differs".
    // (compat/EGLSafety.cpp asks for D24 but has no callers, so it never ran.)
    // Tiers: D24 -> D16 -> any ES config. Never throws where the default wouldn't.
    private static final class DepthPreferringChooser implements GLSurfaceView.EGLConfigChooser {
        private final int renderableBit;
        DepthPreferringChooser(int ctxVersion) {
            renderableBit = (ctxVersion >= 3) ? 0x0040 /* EGL_OPENGL_ES3_BIT_KHR */
                                              : 0x0004 /* EGL_OPENGL_ES2_BIT */;
        }
        private static int attr(EGL10 egl, EGLDisplay d, EGLConfig c, int a) {
            int[] v = new int[1];
            return egl.eglGetConfigAttrib(d, c, a, v) ? v[0] : 0;
        }
        @Override
        public EGLConfig chooseConfig(EGL10 egl, EGLDisplay display) {
            final int[] depthTiers = { 24, 16 };
            for (int minDepth : depthTiers) {
                int[] spec = {
                    EGL10.EGL_RED_SIZE, 8, EGL10.EGL_GREEN_SIZE, 8, EGL10.EGL_BLUE_SIZE, 8,
                    EGL10.EGL_DEPTH_SIZE, minDepth,
                    EGL10.EGL_RENDERABLE_TYPE, renderableBit,
                    EGL10.EGL_NONE };
                int[] num = new int[1];
                if (!egl.eglChooseConfig(display, spec, null, 0, num) || num[0] <= 0) continue;
                EGLConfig[] cfgs = new EGLConfig[num[0]];
                if (!egl.eglChooseConfig(display, spec, cfgs, num[0], num)) continue;
                EGLConfig best = null; int bestScore = Integer.MAX_VALUE;
                for (int i = 0; i < num[0]; i++) {
                    EGLConfig c = cfgs[i]; if (c == null) continue;
                    if (attr(egl, display, c, EGL10.EGL_RED_SIZE)   != 8) continue;
                    if (attr(egl, display, c, EGL10.EGL_GREEN_SIZE) != 8) continue;
                    if (attr(egl, display, c, EGL10.EGL_BLUE_SIZE)  != 8) continue;
                    // prefer: closest depth, no alpha, no stencil, no MSAA
                    int score = (attr(egl, display, c, EGL10.EGL_DEPTH_SIZE) - minDepth)
                              +  attr(egl, display, c, EGL10.EGL_ALPHA_SIZE)
                              +  attr(egl, display, c, EGL10.EGL_STENCIL_SIZE)
                              +  attr(egl, display, c, EGL10.EGL_SAMPLES) * 4;
                    if (score < bestScore) { bestScore = score; best = c; }
                }
                if (best != null) return best;
            }
            // Last resort: any config for this GLES version (default behaviour).
            int[] any = { EGL10.EGL_RENDERABLE_TYPE, renderableBit, EGL10.EGL_NONE };
            int[] num = new int[1];
            EGLConfig[] one = new EGLConfig[1];
            if (egl.eglChooseConfig(display, any, one, 1, num) && num[0] > 0) return one[0];
            throw new IllegalArgumentException("No usable EGL config");
        }
    }

    private boolean firstCreate = true;
    private boolean syncingText = false;

    // ── Reusable arrays for multi-touch batching (avoid per-event allocation)
    private static final int MAX_PTRS = 10;
    private final float[] ptX = new float[MAX_PTRS];
    private final float[] ptY = new float[MAX_PTRS];
    private final int[] ptId = new int[MAX_PTRS];
    private final int[] ptAction = new int[MAX_PTRS];

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        // LogcatWriter.start(this);              // start everything
        // LogcatWriter.runDelayedDiagnostics(this); // optional (4s dump)
        // StorageExporter.exportAll(getApplicationContext());

        // ── Edge-to-edge: extend GL surface behind notch and status bar ───────
        // Must be set BEFORE setContentView so the window is correctly sized.
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN
                | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        getWindow().setSoftInputMode(
                WindowManager.LayoutParams.SOFT_INPUT_ADJUST_NOTHING
        );

        // Android P+: tell the system to render INTO the display cutout (notch)
        // instead of letterboxing around it. SHORT_EDGES extends both short sides.
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            WindowManager.LayoutParams lp = getWindow().getAttributes();
            lp.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES;
            getWindow().setAttributes(lp);
        }

        ui = new Qua();

        // Non-fatal: no-ops if wifi is off/disconnected or nobody answers
        // on port 8012 on the current LAN. See AutoUpdater.java.
        // Uses ConnectivityManager (not WifiManager), so no runtime
        // permission is needed here.
        AutoUpdater.deleteLeftoverDownload(this); // cleans up any APK left from a prior run
        AutoUpdater.check(this);

        // ── Hidden keyboard bridge ─────────────────────────
        hiddenEdit = new EditText(this);

        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
        FrameLayout.LayoutParams.MATCH_PARENT,
        FrameLayout.LayoutParams.WRAP_CONTENT
        );

        lp.gravity = android.view.Gravity.BOTTOM;

        hiddenEdit.setLayoutParams(lp);

        hiddenEdit.setSingleLine(true);
        hiddenEdit.setMaxLines(1);

        hiddenEdit.setBackgroundColor(0xFFFFFFFF); // white bar

        hiddenEdit.setTextColor(0xFF000000); // black text

        hiddenEdit.setHint("Type here...");
        hiddenEdit.setHintTextColor(0xFF888888);

        hiddenEdit.setPadding(20, 20, 20, 20);

        hiddenEdit.setImeOptions(
                android.view.inputmethod.EditorInfo.IME_FLAG_NO_EXTRACT_UI
        );

        hiddenEdit.setInputType(
                android.text.InputType.TYPE_CLASS_TEXT
        );
        hiddenEdit.setVisibility(View.GONE);

        hiddenEdit.addTextChangedListener(new TextWatcher() {

            @Override
            public void afterTextChanged(Editable s) {

                if (syncingText)
                    return;

                ui.nativeOnTextChanged(s.toString());
            }

            @Override
            public void beforeTextChanged(
                    CharSequence s,
                    int start,
                    int count,
                    int after) {}

            @Override
            public void onTextChanged(
                    CharSequence s,
                    int start,
                    int before,
                    int count) {}
        });

        hiddenEdit.setOnEditorActionListener((v, actionId, event) -> {
            ui.nativeOnSubmit();
            return false;
        });
        // ── GL surface ────────────────────────────────────────────────────────
        glView = new GLSurfaceView(this);

        // Try GLES 3.0 context; fall back to 2.0 on Android 7 (API 24) and older
        // devices that don't support it.  The native GPUCompat layer will detect
        // the actual version via glGetString and adjust the tier accordingly.
        // NOTE: setEGLContextClientVersion(2) on a device that supports GLES3
        // still creates a GLES2 context — GLES3 entry-points are NOT available
        // through it on some Android 7 Mali drivers, causing GL_INVALID_OPERATION
        // when the engine calls GLES3 functions like glBlitFramebuffer.
        if (android.os.Build.VERSION.SDK_INT >= 18) {
            try {
                glView.setEGLContextClientVersion(3);
            } catch (Exception e) {
                glView.setEGLContextClientVersion(2);
            }
        } else {
            glView.setEGLContextClientVersion(2);
        }
        // Must be called before setRenderer(). Version must match the context
        // version requested above so the config's RENDERABLE_TYPE is compatible.
        glView.setEGLConfigChooser(new DepthPreferringChooser(
                android.os.Build.VERSION.SDK_INT >= 18 ? 3 : 2));
        try {
            glView.setPreserveEGLContextOnPause(true);
        } catch (Exception e) {
            // Some Android 7 OEM drivers throw here — not fatal, context loss
            // is handled by the reinit() path.
        }

        glView.setRenderer(new GLSurfaceView.Renderer() {
            @Override
            public void onSurfaceCreated(GL10 gl, EGLConfig config) {
                // --- DISABLE VSYNC ---
    try {
        // EGL14 way - works on Android 4.3+ (API 17+), your Poco is way above this
        android.opengl.EGL14.eglSwapInterval(
            android.opengl.EGL14.eglGetCurrentDisplay(), 
            1 // 0 = VSYNC OFF, 1 = VSYNC ON
        );
    } catch (Exception e) {
        android.util.Log.e("VSync", "Failed to disable vsync: " + e);
    }
    android.util.Log.i("Lifecycle", "GLSurfaceView.onSurfaceCreated: new GL context (firstCreate=" + firstCreate + ")");
                float density = getResources().getDisplayMetrics().density;
                if (firstCreate) {
                    firstCreate = false;
                    // init() sets up CPU-side state (TDWorld, audio, asset manager).
                    // It does NOT call CompatRenderer::boot() because at the time init()
                    // was originally designed, it ran before the EGL context was current.
                    ui.init(getAssets(), MainActivity.this, density);
                }
                // FIX: Always call reinit() on every onSurfaceCreated — both the first
                // create and any subsequent context recreations.
                //
                // Root cause of the black screen: CompatRenderer::frameBegin() returns
                // false until CompatRenderer::boot() (or reboot()) sets s_booted = true.
                // With the old code, the first-create path only called init(), which never
                // calls boot(). s_booted stayed false, frameBegin() returned false on every
                // frame, the render loop exited before issuing any draw call, and the screen
                // was permanently black.
                //
                // reinit() → CompatRenderer::reboot() probes GPU capabilities, initialises
                // the safe shader cache, and starts the render watchdog. All of these require
                // a live EGL context. onSurfaceCreated is the correct and only safe place to
                // call them because the GL context is guaranteed current when this fires.
                //
                // CompatRenderer::reboot() is safe on a fresh (first) boot: the
                // SafeShaderCache::onContextLost() and RenderWatchdog::stop() calls it
                // makes internally are both no-ops when nothing has been initialised yet.
                ui.reinit();
            }

            @Override
            public void onSurfaceChanged(GL10 gl, int w, int h) {
                android.util.Log.i("Lifecycle", "GLSurfaceView.onSurfaceChanged " + w + "x" + h);
                ui.resize(w, h);
            }

            @Override
            public void onDrawFrame(GL10 gl) {
                ui.render();
            }
        });
        glView.setRenderMode(GLSurfaceView.RENDERMODE_CONTINUOUSLY);

        // ── Multi-touch listener ──────────────────────────────────────────────
        glView.setOnTouchListener((v, e) -> {
            handleMotionEvent(e);
            return true;
        });

        // ── WebView overlay ──────────────────────────────────────────────────
        webView = new WebView(this);
        WebSettings ws = webView.getSettings();
        ws.setJavaScriptEnabled(true);
        ws.setDomStorageEnabled(true);
        ws.setLoadWithOverviewMode(true);
        ws.setUseWideViewPort(true);
        webView.setWebViewClient(new WebViewClient());
        webView.setVisibility(View.GONE);

        // ── Root frame ───────────────────────────────────────────────────────
        root = new FrameLayout(this);

        // Both the root and glView must opt-out of system window inset fitting
        // so the GL surface physically starts at pixel (0,0) behind the cutout.
        root.setFitsSystemWindows(false);
        glView.setFitsSystemWindows(false);

        root.addView(glView, new FrameLayout.LayoutParams(
        FrameLayout.LayoutParams.MATCH_PARENT,
        FrameLayout.LayoutParams.MATCH_PARENT));
        root.addView(webView, new FrameLayout.LayoutParams(
        FrameLayout.LayoutParams.MATCH_PARENT,
        FrameLayout.LayoutParams.MATCH_PARENT));
        root.addView(hiddenEdit);

        setContentView(root);

        // Splash goes on top of everything else in `root`, added last so it
        // draws over the (still-black) GL surface until the engine core is
        // ready. It comes down once the first scene is ready.
        showSplash();
        // root.getViewTreeObserver().addOnGlobalLayoutListener(() -> {
        // android.graphics.Rect r = new android.graphics.Rect();
        // root.getWindowVisibleDisplayFrame(r);

        // int screenHeight = root.getRootView().getHeight();
        // int keyboardHeight = screenHeight - r.bottom;

        // FrameLayout.LayoutParams params = (FrameLayout.LayoutParams)
        // hiddenEdit.getLayoutParams();

        // // keyboard visible
        // if (keyboardHeight > screenHeight * 0.15f) {
        // params.bottomMargin = keyboardHeight;
        // } else {
        // params.bottomMargin = 0;
        // }

        // hiddenEdit.setLayoutParams(params);
        // });
        setImmersive(); // called after setContentView but flags were pre-applied above
    }

    // ── Multi-touch event handler ─────────────────────────────────────────────
    //
    // Strategy:
    //   • Determine the "active index" — the pointer that changed action this frame.
    //   • All OTHER pointers are MOVE events (they are still down and may have moved).
    //   • Pack everything into arrays and send in one JNI call.
    //
    public void showKeyboard() {

        runOnUiThread(() -> {
            hiddenEdit.setVisibility(View.VISIBLE);

            hiddenEdit.requestFocus();

            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {

                root.setOnApplyWindowInsetsListener((v, insets) -> {
                    int imeHeight = insets.getInsets(
                            android.view.WindowInsets.Type.ime()
                    ).bottom;

                    FrameLayout.LayoutParams lp = (FrameLayout.LayoutParams) hiddenEdit.getLayoutParams();

                    lp.gravity = android.view.Gravity.BOTTOM;
                    lp.bottomMargin = imeHeight;

                    hiddenEdit.setLayoutParams(lp);

                    return insets;
                });
            }

            InputMethodManager imm = (InputMethodManager) getSystemService(
                    Context.INPUT_METHOD_SERVICE
                    );

            imm.showSoftInput(
                    hiddenEdit,
                    InputMethodManager.SHOW_IMPLICIT
            );
        });
    }

    public void hideKeyboard() {

        runOnUiThread(() -> {
            InputMethodManager imm = (InputMethodManager) getSystemService(
                    Context.INPUT_METHOD_SERVICE
                    );

            imm.hideSoftInputFromWindow(
                    hiddenEdit.getWindowToken(),
                    0
            );

            FrameLayout.LayoutParams lp = (FrameLayout.LayoutParams) hiddenEdit.getLayoutParams();

            lp.bottomMargin = 0;

            hiddenEdit.setLayoutParams(lp);

            hiddenEdit.setVisibility(View.GONE);

            hiddenEdit.clearFocus();
        });
    }

    public void syncKeyboardText(String text) {

        runOnUiThread(() -> {
            syncingText = true;

            hiddenEdit.setText(text);

            hiddenEdit.setSelection(
                    hiddenEdit.getText().length()
            );

            syncingText = false;
        });
    }
    
    public void showCompatibilityError(String message) {
       CompatPatch.showCompatibilityError(this, message);
    }

    public void showAlert(String message) {
        CompatPatch.showCompatibilityError(this, message);
    }

    // ── Debug log export — NO adb, NO PC, NO extra device access needed ────────
    // Called once from native (GLState_Dump.h) right after the last GL dump
    // checkpoint finishes. Pops Android's native "Share via..." sheet so
    // whoever is holding the phone just taps WhatsApp/Gmail/Drive/etc. and
    // sends the file back to you.
    //
    // Shared as a FILE attachment (via FileProvider), not inline text: the
    // log can be larger than what some apps/Intent transactions accept as
    // EXTRA_TEXT (WhatsApp truncates long text, and Binder has a ~1MB
    // total transaction limit across ALL extras in the Intent — a big log
    // can throw TransactionTooLargeException as text but is fine as a
    // stream Uri, since only the small Uri crosses that limit, not the
    // file content itself).
    public void shareDebugLog(String path) {
        try {
            File f = new File(path);
            if (!f.exists()) {
                android.util.Log.e("MainActivity", "shareDebugLog: file not found: " + path);
                return;
            }
            Uri logUri = androidx.core.content.FileProvider.getUriForFile(
                    this, getPackageName() + ".fileprovider", f);

            Intent send = new Intent(Intent.ACTION_SEND);
            send.setType("text/plain");
            send.putExtra(Intent.EXTRA_STREAM, logUri);
            send.putExtra(Intent.EXTRA_SUBJECT, "GL_Dump.log");
            send.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);

            Intent chooser = Intent.createChooser(send, "Send debug log to developer");
            chooser.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            startActivity(chooser);
        } catch (Exception e) {
            android.util.Log.e("MainActivity", "shareDebugLog failed", e);
        }
    }

    // Every key (keyboard, gamepad, volume, back...) goes to the engine. Only keys a script consumed (Input.ConsumeKey) are swallowed;
    // everything else continues to the normal Activity handling, so system behaviour is unchanged by default.
    @Override
    public boolean dispatchKeyEvent(KeyEvent ev) {
        try {
            final int action = ev.getAction() == KeyEvent.ACTION_UP ? 1 : 0;
            if (ev.getAction() == KeyEvent.ACTION_DOWN || ev.getAction() == KeyEvent.ACTION_UP) {
                boolean consumed = ui.key(action, ev.getKeyCode(), ev.getMetaState(), ev.getUnicodeChar(), ev.getRepeatCount() > 0, ev.getEventTime());
                if (consumed) return true;
            }
        } catch (Throwable t) {
            android.util.Log.e("MainActivity", "key forwarding failed", t);
        }
        return super.dispatchKeyEvent(ev);
    }

    private void handleMotionEvent(MotionEvent e) {
        int maskedAction = e.getActionMasked();
        // Deliver this gesture's MOVEs as they happen instead of batched to the next vsync: the look drag reaches the camera with less delay.
        if (maskedAction == MotionEvent.ACTION_DOWN && glView != null) {
            try { glView.requestUnbufferedDispatch(e); } catch (Throwable ignored) { /* older devices: batched dispatch */ }
        }
        int activeIdx = e.getActionIndex(); // index of the pointer that acted
        int count = Math.min(e.getPointerCount(), MAX_PTRS);

        // Classify the active pointer's action
        int activeAction;
        switch (maskedAction) {
            case MotionEvent.ACTION_DOWN:
            case MotionEvent.ACTION_POINTER_DOWN:
                activeAction = 0; // DOWN
                break;
            case MotionEvent.ACTION_UP:
            case MotionEvent.ACTION_POINTER_UP:
            case MotionEvent.ACTION_CANCEL:
                activeAction = 1; // UP
                break;
            default:
                activeAction = 2; // MOVE (ACTION_MOVE covers all pointers)
                break;
        }

        // Pack all pointers
        for (int i = 0; i < count; i++) {
            ptX[i] = e.getX(i);
            ptY[i] = e.getY(i);
            ptId[i] = e.getPointerId(i);
            // Every pointer is MOVE unless it is the one that changed action.
            ptAction[i] = (i == activeIdx) ? activeAction : 2;
        }

        // Fire on the GL thread so we don't race with onDrawFrame.
        final float[] xs = ptX.clone();
        final float[] ys = ptY.clone();
        final int[] ids = ptId.clone();
        final int[] actions = ptAction.clone();
        final int cnt = count;

        // The same MotionEvent with its real phases, for AlphaInput (gestures, per-finger phases, pressure, CANCEL).
        final float[] pr = new float[count];
        final int[] ph = new int[count];
        for (int i = 0; i < count; i++) {
            pr[i] = e.getPressure(i);
            if (maskedAction == MotionEvent.ACTION_CANCEL) ph[i] = 4;
            else if (i == activeIdx && (maskedAction == MotionEvent.ACTION_DOWN || maskedAction == MotionEvent.ACTION_POINTER_DOWN)) ph[i] = 0;
            else if (i == activeIdx && (maskedAction == MotionEvent.ACTION_UP || maskedAction == MotionEvent.ACTION_POINTER_UP)) ph[i] = 3;
            else ph[i] = 1;
        }
        final long tms = e.getEventTime();
        glView.queueEvent(() -> { ui.touchMulti(xs, ys, ids, actions, cnt); ui.inputTouch(xs, ys, ids, ph, pr, tms, cnt); });
    }

    // ── WebView control (called from C++ via JNI) ────────────────────────────

    public void webCreate(int x, int y, int w, int h) {
        runOnUiThread(() -> webSetRect(x, y, w, h));
    }

    public void webShow() {
        runOnUiThread(() -> {
            webView.setVisibility(View.VISIBLE);
            webView.bringToFront();
        });
    }

    public void webHide() {
        runOnUiThread(() -> webView.setVisibility(View.GONE));
    }

    public void webLoadUrl(String url) {
        runOnUiThread(() -> webView.loadUrl(url));
    }

    public void webLoadHtml(String html) {
        runOnUiThread(() -> webView.loadData(html, "text/html", "utf-8"));
    }

    public void webEvalJS(String js) {
        runOnUiThread(() -> webView.evaluateJavascript(js, null));
    }

    public void webSetRect(int x, int y, int w, int h) {
        runOnUiThread(() -> {
            FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(w, h);
            lp.leftMargin = x;
            lp.topMargin = y;
            lp.gravity = android.view.Gravity.TOP | android.view.Gravity.LEFT;
            webView.setLayoutParams(lp);
        });
    }

    // ── Back button ──────────────────────────────────────────────────────────

    @Override
    public void onBackPressed() {
        if (webView.getVisibility() == View.VISIBLE) {
            if (webView.canGoBack()) {
                webView.goBack();
            } else {
                webView.setVisibility(View.GONE);
                glView.queueEvent(() -> ui.notifyWebHidden());
            }
        } else {
            super.onBackPressed();
        }
    }

    // ── Lifecycle ────────────────────────────────────────────────────────────

    @Override
    protected void onResume() {
        super.onResume();
        android.util.Log.i("Lifecycle", "Activity.onResume: resuming the existing engine (no init / reload / UI rebuild here)");
        glView.onResume();
        // Qua.resume() flips the native AppState back to RUNNING, resumes audio,
        // and resets the fixed-update accumulator/clock so the first frame after
        // resume doesn't see a huge stale dt. Must run on the GL thread since it
        // touches AUDIO/TDWorld state that the render thread also touches.
        glView.queueEvent(() -> ui.resume());
        setImmersive();
    }

    @Override
    protected void onPause() {
        super.onPause();
        android.util.Log.i("Lifecycle", "Activity.onPause: suspending (engine state is kept)");
        // Qua.pause() must run BEFORE glView.onPause() blocks the GL thread,
        // otherwise this queued event never runs until resume — audio keeps
        // playing in the background and gAppState never leaves RUNNING.
        glView.queueEvent(() -> ui.pause());
        glView.onPause();
    }

    @Override
    protected void onDestroy() {
        super.onDestroy();
        splashHandler.removeCallbacks(splashPoll);
        // The native engine (scene, UI, scripts, game state) lives in this PROCESS, not in this Activity. An Activity can be
        // destroyed while the process lives on (configuration change, the OS reclaiming a background Activity, the user
        // pressing Back and coming back later). Tearing the engine down here left it half-dead for the next Activity, so it
        // is left alone: the next Activity re-attaches (Qua.init is idempotent) and Qua.reinit() rebuilds the GPU side.
        // When the process itself dies, the OS frees everything and the next start is a normal cold start (selected weapon
        // etc. come back from engine/Prefs). The old explicit teardown (ui.destroy()) was removed on purpose.
        android.util.Log.i("Lifecycle", "Activity.onDestroy: finishing=" + isFinishing() + " (native engine kept alive for the next Activity)");
    }

    // ── Full immersive mode ──────────────────────────────────────────────────
    @SuppressWarnings("deprecation")
    private void setImmersive() {
        // Hide status bar, navigation bar and let our layout go edge-to-edge.
        // The deprecated flags still work on all API levels we target.
        View decor = getWindow().getDecorView();
        decor.setSystemUiVisibility(
                View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY
                        | View.SYSTEM_UI_FLAG_FULLSCREEN
                        | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                        | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                        | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN
        );

        // Consume insets so the GLSurfaceView fills the entire screen buffer
        // (including the notch/cutout area on P+) without any padding offset.
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            getWindow().setDecorFitsSystemWindows(false);
        }
    }
}
