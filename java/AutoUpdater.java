package com.alpha.naty;

// =============================================================================
// AutoUpdater.java — LAN dev-server update check
// =============================================================================
// On app start: scans the CURRENT wifi subnet for a host answering on port
// 8012, asks it for the APK's Last-Modified timestamp, compares it to when
// THIS build was installed, and if the server's build is newer, prompts the
// user and installs it. No config file, no hardcoded IP — the phone's own
// IP/netmask (read via WifiManager) tells it which subnet to scan, which is
// the only thing that's actually "the current connectivity IP": your PC's
// address changes across networks/DHCP renewals and can't be baked in.
//
// SERVER SIDE — on your dev PC, in the folder containing your built APK:
//   1. Copy/rename the APK to exactly:  alpha-apk
//   2. Serve it on port 8012, e.g.:  python3 -m http.server 8012
//   (Python's server sends a correct Last-Modified header from the file's
//   mtime automatically — that's the timestamp this class reads.)
//
// PHONE SIDE: nothing to configure. Just be on the same wifi/LAN as the PC.
//
// MANIFEST — already added for you (see AndroidManifest.xml / res/xml/file_paths.xml
// in this drop): INTERNET, REQUEST_INSTALL_PACKAGES, ACCESS_WIFI_STATE,
// ACCESS_NETWORK_STATE permissions, plus the androidx FileProvider entry
// used both here and by MainActivity.shareDebugLog(). Still needs the
// androidx.core:core dependency in your build.gradle if not already present.
// =============================================================================

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.net.ConnectivityManager;
import android.net.LinkAddress;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.Uri;
import android.os.Build;
import android.os.Environment;
import android.provider.Settings;
import android.view.View;
import androidx.core.content.FileProvider;

import java.io.File;
import java.net.HttpURLConnection;
import java.net.Inet4Address;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.net.URL;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.Callable;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.Future;
import java.util.concurrent.TimeUnit;

public class AutoUpdater {

    private static final String TAG = "AutoUpdater";
    private static final int UPDATE_PORT = 8012;
    // Server drives the decision itself via a flag file: GET this, and if
    // the body trims to "true", an update is available.
    private static final String UPDATE_FLAG_ROUTE = "/MT2/update.txt";
    // Note the encoded space (%20) — "ALPHA ENGINE_1.0.apk" has a literal
    // space in it, which is not a legal character in a URL and will 404 or
    // throw if left raw.
    private static final String APK_ROUTE = "/MT2/apks/ALPHA%20ENGINE_1.0.apk";
    private static final int SCAN_THREADS = 32;
    private static final int PORT_PROBE_TIMEOUT_MS = 200;

    /** Call once from MainActivity.onCreate(). Fails silently/no-ops on any
     *  missing wifi, network error, or missing permission — never crashes
     *  the game over a failed update check. */
    public static void check(final Activity activity) {
        new Thread(new Runnable() {
            @Override public void run() {
                try {
                    String hostIp = discoverServerOnLan(activity);
                    if (hostIp == null) {
                        android.util.Log.i(TAG, "No host answered on port " + UPDATE_PORT + " — skipping update check");
                        return;
                    }
                    String base = "http://" + hostIp + ":" + UPDATE_PORT;
                    final String apkUrl = base + APK_ROUTE;
                    String flagUrl = base + UPDATE_FLAG_ROUTE;

                    String flag = fetchText(flagUrl);
                    if (flag == null) {
                        android.util.Log.i(TAG, "Found host but couldn't read " + UPDATE_FLAG_ROUTE + " — skipping");
                        return;
                    }
                    flag = flag.trim();
                    android.util.Log.i(TAG, UPDATE_FLAG_ROUTE + " = \"" + flag + "\" (" + flagUrl + ")");

                    if (flag.equalsIgnoreCase("true")) {
                        // Pre-flight check the APK URL itself BEFORE prompting —
                        // update.txt being reachable says nothing about whether
                        // /MT2/apks/... resolves on the same server. This tells
                        // us definitively (404, connection refused, wrong
                        // content type, etc.) instead of finding out only after
                        // the user taps Update and DownloadManager fails silently.
                        ApkProbe probe = probeApkUrl(apkUrl);
                        android.util.Log.i(TAG, "APK preflight: " + probe);
                        if (!probe.ok) {
                            android.util.Log.i(TAG, "APK URL not usable — not prompting. Check the path/filename on the server.");
                            return;
                        }
                        activity.runOnUiThread(new Runnable() {
                            @Override public void run() { promptUpdate(activity, apkUrl); }
                        });
                    }
                } catch (Exception e) {
                    android.util.Log.i(TAG, "Update check failed (this is non-fatal): " + e);
                }
            }
        }).start();
    }

    /** Reads this device's own IP + real prefix length from
     *  ConnectivityManager/LinkProperties (the modern, non-deprecated
     *  replacement for WifiManager.getDhcpInfo()/getConnectionInfo(),
     *  neither of which is actually gated by any permission per Android's
     *  own docs, but both are commonly unreliable/zeroed-out for regular
     *  apps on Android 12+). Requires no runtime permission at all — only
     *  the already-declared ACCESS_NETWORK_STATE. Derives the subnet the
     *  device is actually on and probes every other host in it on
     *  UPDATE_PORT in parallel. Returns the first host whose port is open,
     *  or null with a logged reason if nothing usable was found. */
    private static String discoverServerOnLan(Activity activity) {
        // Always check localhost first — covers running the dev server on
        // the SAME device as the app (e.g. testing without a second
        // device), which a subnet scan can never find since 127.0.0.1
        // isn't part of any advertised wifi subnet.
        if (isPortOpen("127.0.0.1", UPDATE_PORT)) {
            android.util.Log.i(TAG, "Found server on localhost (same-device test mode)");
            return "127.0.0.1";
        }

        ConnectivityManager cm = (ConnectivityManager) activity.getApplicationContext()
                .getSystemService(Context.CONNECTIVITY_SERVICE);
        if (cm == null) {
            android.util.Log.i(TAG, "No ConnectivityManager — skipping scan");
            return null;
        }

        // Deliberately NOT using getActiveNetwork(): that's only the
        // network chosen for default-route internet traffic, which Android
        // commonly sets to cellular even while wifi is connected (e.g. the
        // wifi has no/slow internet, or the device just prefers cellular
        // for validated internet access). The wifi link is still perfectly
        // usable for LAN traffic even when it's not "active". So instead:
        // look through EVERY connected network for one that's wifi.
        Network[] allNetworks = cm.getAllNetworks();
        Network wifiNet = null;
        StringBuilder seen = new StringBuilder();
        for (Network n : allNetworks) {
            NetworkCapabilities c = cm.getNetworkCapabilities(n);
            if (c == null) continue;
            seen.append(c.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) ? "WIFI " :
                        c.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR) ? "CELLULAR " :
                        c.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET) ? "ETHERNET " : "OTHER ");
            if (wifiNet == null && c.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) {
                wifiNet = n;
            }
        }
        android.util.Log.i(TAG, "Connected networks (" + allNetworks.length + "): " + seen);

        if (wifiNet == null) {
            android.util.Log.i(TAG, "No wifi network connected (localhost also didn't answer) — skipping scan");
            return null;
        }

        LinkProperties lp = cm.getLinkProperties(wifiNet);
        if (lp == null) {
            android.util.Log.i(TAG, "No LinkProperties for the wifi network — skipping scan");
            return null;
        }

        Inet4Address myAddr = null;
        int prefixLen = -1;
        for (LinkAddress la : lp.getLinkAddresses()) {
            if (la.getAddress() instanceof Inet4Address) {
                myAddr = (Inet4Address) la.getAddress();
                prefixLen = la.getPrefixLength();
                break;
            }
        }
        if (myAddr == null || prefixLen < 0) {
            android.util.Log.i(TAG, "No IPv4 link address found — skipping scan");
            return null;
        }

        byte[] b = myAddr.getAddress(); // network byte order (big-endian)
        int myIp = ((b[0] & 0xff) << 24) | ((b[1] & 0xff) << 16) | ((b[2] & 0xff) << 8) | (b[3] & 0xff);
        int netmask = prefixLen == 0 ? 0 : (int) (0xFFFFFFFFL << (32 - prefixLen));
        int netAddr = myIp & netmask;
        int hostBits = ~netmask;
        int hostCount = hostBits >= 0 ? hostBits : Integer.MAX_VALUE;

        android.util.Log.i(TAG, "My IP=" + intToIp(myIp) + "/" + prefixLen +
                " -> scanning " + intToIp(netAddr) + "/" + prefixLen +
                " (" + Math.max(0, hostCount - 1) + " hosts) on port " + UPDATE_PORT);

        if (hostCount <= 0 || hostCount > 4096) {
            android.util.Log.i(TAG, "Subnet too large or invalid (" + hostCount + " hosts) — skipping scan");
            return null;
        }

        List<String> candidates = new ArrayList<>(hostCount);
        for (int h = 1; h < hostCount; h++) { // skip .0 network address, skip broadcast below
            int candidate = netAddr | h;
            if (candidate == (netAddr | hostBits)) continue; // broadcast address
            if (candidate == myIp) continue;                  // skip ourselves
            candidates.add(intToIp(candidate));
        }

        ExecutorService pool = Executors.newFixedThreadPool(SCAN_THREADS);
        try {
            List<Callable<String>> tasks = new ArrayList<>(candidates.size());
            for (final String ip : candidates) {
                tasks.add(new Callable<String>() {
                    @Override public String call() {
                        return isPortOpen(ip, UPDATE_PORT) ? ip : null;
                    }
                });
            }
            List<Future<String>> results = pool.invokeAll(tasks, 15, TimeUnit.SECONDS);
            int found = 0;
            String hit = null;
            for (Future<String> fut : results) {
                try {
                    String ip = fut.get();
                    if (ip != null) { found++; if (hit == null) hit = ip; }
                } catch (Exception ignored) {}
            }
            android.util.Log.i(TAG, "Scan complete: " + candidates.size() + " hosts probed, "
                    + found + " answered on port " + UPDATE_PORT + (hit != null ? " (using " + hit + ")" : ""));
            return hit;
        } catch (InterruptedException ie) {
            Thread.currentThread().interrupt();
            return null;
        } finally {
            pool.shutdownNow();
        }
    }

    private static boolean isPortOpen(String ip, int port) {
        try (Socket s = new Socket()) {
            s.connect(new InetSocketAddress(ip, port), PORT_PROBE_TIMEOUT_MS);
            return true;
        } catch (Exception e) {
            return false;
        }
    }

    /** GETs a small text file and returns its body, or null on any failure
     *  (host down, 404, timeout, etc.) — never throws. */
    private static String fetchText(String url) {
        HttpURLConnection conn = null;
        try {
            conn = (HttpURLConnection) new URL(url).openConnection();
            conn.setRequestMethod("GET");
            conn.setConnectTimeout(3000);
            conn.setReadTimeout(3000);
            conn.connect();
            if (conn.getResponseCode() != 200) return null;
            java.io.BufferedReader r = new java.io.BufferedReader(
                    new java.io.InputStreamReader(conn.getInputStream(), "UTF-8"));
            StringBuilder sb = new StringBuilder();
            String line;
            while ((line = r.readLine()) != null) sb.append(line);
            r.close();
            return sb.toString();
        } catch (Exception e) {
            return null;
        } finally {
            if (conn != null) conn.disconnect();
        }
    }

    /** Result of a pre-flight check against the APK URL, logged in full so
     *  a failure here (404 / wrong content-type / 0-length / connection
     *  refused) is diagnosable from logcat alone instead of only seeing
     *  "0KB downloaded" after the fact from DownloadManager. */
    private static class ApkProbe {
        boolean ok;
        int responseCode = -1;
        long contentLength = -1;
        String contentType = null;
        String error = null;
        @Override public String toString() {
            return ok
                ? ("OK code=" + responseCode + " length=" + contentLength + "B type=" + contentType)
                : ("FAILED code=" + responseCode + " error=" + error);
        }
    }

    private static ApkProbe probeApkUrl(String url) {
        ApkProbe p = new ApkProbe();
        HttpURLConnection conn = null;
        try {
            conn = (HttpURLConnection) new URL(url).openConnection();
            conn.setRequestMethod("GET"); // GET not HEAD: some minimal/custom
                                           // HTTP servers (unlike a full web
                                           // server) don't implement HEAD
                                           // correctly and will 404/hang on it
                                           // even though GET works fine.
            // Ask for only the first byte via Range instead of opening the
            // full body and abandoning it after 1 byte. Opening a 90MB+
            // response and disconnecting almost immediately leaves a
            // persistent (Keep-Alive) connection — and on a small custom
            // server, potentially its request-handling thread — in a bad
            // state, which was hanging the very next real download request
            // to that same server. The server already advertises
            // "Accept-Ranges: bytes", so it never even starts preparing
            // the other 90MB+ we don't want for this check.
            conn.setRequestProperty("Range", "bytes=0-0");
            conn.setRequestProperty("Connection", "close"); // don't pool/reuse this socket at all
            conn.setConnectTimeout(3000);
            conn.setReadTimeout(3000);
            conn.connect();
            p.responseCode = conn.getResponseCode();
            p.contentLength = conn.getContentLengthLong();
            p.contentType = conn.getContentType();
            // 206 = server honored the range (expected here); 200 = it
            // ignored Range and would send the whole body — still fine to
            // treat as reachable, we just won't read from it in that case
            // to avoid the exact problem this rewrite fixes.
            if (p.responseCode == 206) {
                java.io.InputStream in = conn.getInputStream();
                byte[] buf = new byte[1];
                in.read(buf);
                in.close();
                p.ok = true;
            } else if (p.responseCode == 200) {
                p.ok = true; // reachable; skip reading body of a non-ranged response
            } else {
                p.error = "HTTP " + p.responseCode;
            }
        } catch (Exception e) {
            p.error = e.toString();
        } finally {
            if (conn != null) conn.disconnect();
        }
        return p;
    }

    private static String intToIp(int ip) {
        // Big-endian (network byte order) — matches how we build ints from
        // Inet4Address bytes above. NOT the same convention as the old
        // WifiManager/DhcpInfo ints, which were little-endian.
        return String.format("%d.%d.%d.%d",
                (ip >> 24 & 0xff), (ip >> 16 & 0xff), (ip >> 8 & 0xff), (ip & 0xff));
    }

    /** getLastUpdateTime() reflects the most recent install/update of THIS
     *  APK — correct for "was I updated since this build was put on the
     *  server", unlike getFirstInstallTime() which never changes. */
    private static long getInstalledBuildTime(Activity activity) {
        try {
            PackageManager pm = activity.getPackageManager();
            PackageInfo info = pm.getPackageInfo(activity.getPackageName(), 0);
            return info.lastUpdateTime;
        } catch (Exception e) {
            return 0;
        }
    }

    private static void promptUpdate(final Activity activity, final String apkUrl) {
        // Built programmatically (no layout XML resource needed): a message
        // TextView + a horizontal ProgressBar + a percentage TextView, all
        // inside one padded LinearLayout. Progress bar starts hidden and is
        // revealed once the user taps "Update".
        final android.widget.LinearLayout layout = new android.widget.LinearLayout(activity);
        layout.setOrientation(android.widget.LinearLayout.VERTICAL);
        int pad = (int) (20 * activity.getResources().getDisplayMetrics().density);
        layout.setPadding(pad, pad, pad, pad);

        final android.widget.TextView tvMessage = new android.widget.TextView(activity);
        tvMessage.setText("A newer build is available on the dev server.\nDownload and install now?");
        layout.addView(tvMessage);

        final android.widget.ProgressBar progressBar = new android.widget.ProgressBar(
                activity, null, android.R.attr.progressBarStyleHorizontal);
        progressBar.setMax(100);
        progressBar.setPadding(0, pad, 0, pad / 2);
        progressBar.setVisibility(View.GONE);
        layout.addView(progressBar);

        final android.widget.TextView tvPercent = new android.widget.TextView(activity);
        tvPercent.setVisibility(View.GONE);
        layout.addView(tvPercent);

        final AlertDialog dialog = new AlertDialog.Builder(activity)
                .setTitle("Update found")
                .setView(layout)
                .setCancelable(false)
                .setPositiveButton("Update", null)   // wired manually below so tapping it doesn't auto-dismiss
                .setNegativeButton("Later", null)
                .create();

        dialog.setOnShowListener(new android.content.DialogInterface.OnShowListener() {
            @Override public void onShow(android.content.DialogInterface d) {
                dialog.getButton(AlertDialog.BUTTON_POSITIVE).setOnClickListener(new View.OnClickListener() {
                    @Override public void onClick(View v) {
                        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setEnabled(false);
                        dialog.getButton(AlertDialog.BUTTON_NEGATIVE).setVisibility(View.GONE);
                        tvMessage.setText("Downloading update…");
                        progressBar.setVisibility(View.VISIBLE);
                        tvPercent.setVisibility(View.VISIBLE);
                        startDownloadAndInstall(activity, apkUrl, dialog, tvMessage, progressBar, tvPercent);
                    }
                });
            }
        });

        dialog.show();
    }

    private static void startDownloadAndInstall(final Activity activity, String apkUrl,
                                                 final AlertDialog dialog,
                                                 final android.widget.TextView tvMessage,
                                                 final android.widget.ProgressBar progressBar,
                                                 final android.widget.TextView tvPercent) {
        // Android 8+ requires explicit "install unknown apps" permission
        // for this specific app, granted per-source.
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            PackageManager pm = activity.getPackageManager();
            if (!pm.canRequestPackageInstalls()) {
                dialog.dismiss();
                new AlertDialog.Builder(activity)
                        .setTitle("Permission needed")
                        .setMessage("Allow this app to install updates, then press Update again.")
                        .setPositiveButton("Open Settings", new android.content.DialogInterface.OnClickListener() {
                            @Override public void onClick(android.content.DialogInterface d, int w) {
                                Uri uri = Uri.parse("package:" + activity.getPackageName());
                                activity.startActivity(new Intent(
                                        Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, uri));
                            }
                        })
                        .show();
                return;
            }
        }

        final String destName = "alpha-update.apk";
        final File destFile = new File(
                activity.getExternalFilesDir(Environment.DIRECTORY_DOWNLOADS), destName);
        if (destFile.exists()) destFile.delete();

        // Manual streamed download instead of DownloadManager. This is the
        // third distinct DownloadManager-specific quirk hit in a row
        // (VISIBILITY_HIDDEN needing an undeclared permission, the scoped-
        // storage destination bug, and now: DownloadManager is documented
        // to simply hang forever on 127.0.0.1/localhost URLs instead of
        // failing or progressing — matches exactly what you saw). Doing it
        // ourselves sidesteps all three at once and works identically for
        // localhost (same-device testing) and a real LAN IP.
        progressBar.setIndeterminate(true);
        new Thread(new Runnable() {
            @Override public void run() {
                HttpURLConnection conn = null;
                try {
                    conn = (HttpURLConnection) new URL(apkUrl).openConnection();
                    conn.setConnectTimeout(5000);
                    conn.setReadTimeout(15000);
                    conn.setRequestProperty("Connection", "close"); // fresh socket, not a possibly-poisoned pooled one
                    long t0 = System.currentTimeMillis();
                    conn.connect();
                    android.util.Log.i(TAG, "Download: connected in " + (System.currentTimeMillis() - t0) + "ms, code=" + conn.getResponseCode());
                    final long total = conn.getContentLengthLong(); // -1 if unknown
                    android.util.Log.i(TAG, "Download: Content-Length=" + total);

                    java.io.InputStream in = conn.getInputStream();
                    java.io.FileOutputStream out = new java.io.FileOutputStream(destFile);
                    android.util.Log.i(TAG, "Download: streams open, writing to " + destFile);
                    byte[] buf = new byte[16 * 1024];
                    long downloadedTotal = 0;
                    int n;
                    long lastUiUpdate = 0;
                    long lastLog = System.currentTimeMillis();
                    boolean loggedFirstByte = false;
                    while ((n = in.read(buf)) != -1) {
                        if (!loggedFirstByte) {
                            android.util.Log.i(TAG, "Download: first chunk arrived, " + n + " bytes, after " + (System.currentTimeMillis() - t0) + "ms");
                            loggedFirstByte = true;
                        }
                        out.write(buf, 0, n);
                        downloadedTotal += n;
                        long now = System.currentTimeMillis();
                        if (now - lastLog > 2000) { // heartbeat every 2s regardless of UI throttle
                            android.util.Log.i(TAG, "Download: " + (downloadedTotal / 1024) + " KB so far");
                            lastLog = now;
                        }
                        // Throttle UI updates to ~10/sec — posting on every
                        // 16KB chunk on a fast LAN would flood the main thread.
                        if (now - lastUiUpdate > 100) {
                            lastUiUpdate = now;
                            final long d = downloadedTotal;
                            activity.runOnUiThread(new Runnable() {
                                @Override public void run() {
                                    if (total > 0) {
                                        progressBar.setIndeterminate(false);
                                        int pct = (int) (d * 100L / total);
                                        progressBar.setProgress(pct);
                                        tvPercent.setText(pct + "%  (" + (d / 1024) + " KB / " + (total / 1024) + " KB)");
                                    } else {
                                        tvPercent.setText((d / 1024) + " KB downloaded…");
                                    }
                                }
                            });
                        }
                    }
                    out.close();
                    in.close();

                    android.util.Log.i(TAG, "Download SUCCESSFUL: " + downloadedTotal + " bytes -> " + destFile);
                    activity.runOnUiThread(new Runnable() {
                        @Override public void run() {
                            progressBar.setIndeterminate(false);
                            progressBar.setProgress(100);
                            tvPercent.setText("100%");
                            tvMessage.setText("Installing…");
                            dialog.dismiss();
                            installApk(activity, destFile);
                        }
                    });
                } catch (final Exception e) {
                    android.util.Log.i(TAG, "Download failed: " + e);
                    activity.runOnUiThread(new Runnable() {
                        @Override public void run() {
                            progressBar.setIndeterminate(false);
                            tvMessage.setText("Download failed: " + e.getMessage());
                            tvPercent.setText("");
                            dialog.getButton(AlertDialog.BUTTON_POSITIVE).setEnabled(true);
                            dialog.getButton(AlertDialog.BUTTON_POSITIVE).setText("Retry");
                        }
                    });
                } finally {
                    if (conn != null) conn.disconnect();
                }
            }
        }).start();
    }

    /** Fires the install intent, then cleans up the downloaded APK once
     *  the system installer has had time to read it. Deleting immediately
     *  after startActivity() risks a race — the installer reads the file
     *  asynchronously, so an instant delete can pull it out from under a
     *  slow read. 10s is comfortably more than the installer needs (it
     *  reads the whole file up front, well before showing its confirm
     *  screen), while still cleaning up promptly so the update APK doesn't
     *  sit around using storage. deleteLeftoverDownload() below is the
     *  safety net for the rare case this delayed delete doesn't run
     *  (app killed/crashed before the 10s elapsed). */
    private static void installApk(final Activity activity, final File apkFile) {
        try {
            Uri apkUri = FileProvider.getUriForFile(
                    activity, activity.getPackageName() + ".fileprovider", apkFile);
            Intent install = new Intent(Intent.ACTION_VIEW);
            install.setDataAndType(apkUri, "application/vnd.android.package-archive");
            install.addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
            install.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
            activity.startActivity(install);

            new android.os.Handler(activity.getMainLooper()).postDelayed(new Runnable() {
                @Override public void run() {
                    if (apkFile.exists() && apkFile.delete()) {
                        android.util.Log.i(TAG, "Deleted downloaded update APK: " + apkFile);
                    }
                }
            }, 10000);
        } catch (Exception e) {
            android.util.Log.e(TAG, "installApk failed", e);
        }
    }

    /** Call from MainActivity.onCreate(), before/alongside check(). Cleans
     *  up any update APK left over from a previous run where the delayed
     *  delete in installApk() didn't get to fire (app killed/crashed, or
     *  the update replaced/relaunched the app before the 10s elapsed). */
    public static void deleteLeftoverDownload(Activity activity) {
        try {
            File f = new File(activity.getExternalFilesDir(Environment.DIRECTORY_DOWNLOADS), "alpha-update.apk");
            if (f.exists() && f.delete()) {
                android.util.Log.i(TAG, "Cleaned up leftover update APK from a previous run: " + f);
            }
        } catch (Exception ignored) {}
    }
}
