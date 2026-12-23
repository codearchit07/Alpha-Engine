// =============================================================================
// MainActivity_CompatPatch.java
// =============================================================================
// ADD these methods to your existing Activity (Qua.java / MainActivity.java).
// They are called by GPUCompat::showFailureDialog() via JNI.
//
// The dialog is shown on the UI thread, blocks input, and only offers "Exit".
// It is intentionally non-dismissible — the environment is unsupported.
// =============================================================================

package com.alpha.naty;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.DialogInterface;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

public class CompatPatch {
    private static final String TAG = "CompatPatch";

    /**
     * Called from C++ via JNI: GPUCompat::showFailureDialog()
     * Signature: (Ljava/lang/String;)V
     *
     * Shows a non-dismissible AlertDialog explaining why the device is
     * unsupported, then finishes the Activity on "Exit".
     */
    public static void showCompatibilityError(final Activity activity,
                                               final String message) {
        Log.e(TAG, "showCompatibilityError: " + message);

        // Must run on UI thread — post if called from GL/JNI thread
        new Handler(Looper.getMainLooper()).post(new Runnable() {
            @Override
            public void run() {
                try {
                    if (activity.isFinishing() || activity.isDestroyed()) return;

                    new AlertDialog.Builder(activity)
                        .setTitle("Device Not Supported")
                        .setMessage(message)
                        .setCancelable(false)  // cannot dismiss by back/touch-outside
                        .setPositiveButton("Exit", new DialogInterface.OnClickListener() {
                            @Override
                            public void onClick(DialogInterface dialog, int which) {
                                activity.finishAndRemoveTask();
                                System.exit(0);
                            }
                        })
                        .show();

                } catch (Exception e) {
                    Log.e(TAG, "Dialog show failed: " + e.getMessage());
                    // Last resort: just kill the process
                    activity.finish();
                }
            }
        });
    }

    /**
     * Generic alert fallback (also called from JNI if showCompatibilityError
     * is not found by method lookup).
     * Signature: (Ljava/lang/String;)V
     */
    public static void showAlert(final Activity activity, final String message) {
        showCompatibilityError(activity, message);
    }
}

// =============================================================================
// INTEGRATION INSTRUCTIONS
// =============================================================================
//
// In your existing Qua.java (or MainActivity.java), add these instance methods:
//
//   // Called by JNI / GPUCompat::showFailureDialog
//   public void showCompatibilityError(String message) {
//       CompatPatch.showCompatibilityError(this, message);
//   }
//
//   public void showAlert(String message) {
//       CompatPatch.showCompatibilityError(this, message);
//   }
//
// That's the only change needed on the Java side.
// The C++ side auto-discovers these methods via GetMethodID.
// =============================================================================
