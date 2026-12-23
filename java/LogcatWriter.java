package com.alpha.naty;

import android.content.Context;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import java.io.File;
import java.io.FileWriter;
import java.io.IOException;
import java.io.InputStream;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

public class LogcatWriter {
	
	private static final String TAG = "LogcatWriter";
	private static final String LOG_FOLDER = "/logs/";
	private static volatile boolean isLogging = false;
	
	private static Thread logThread;
	private static Thread triggerThread;
	
	private static long lastDumpTime = 0;
	
	// ─────────────────────────────────────────────
	// START ALL SYSTEMS
	// ─────────────────────────────────────────────
	public static void start(Context context) {
		startContinuousLogging(context);
		startCrashTriggerMonitor(context);
	}
	
	// ─────────────────────────────────────────────
	// CONTINUOUS FULL LOGCAT
	// ─────────────────────────────────────────────
	public static void startContinuousLogging(Context context) {
		if (isLogging) return;
		isLogging = true;
		
		File logDir = new File(context.getExternalFilesDir(null), LOG_FOLDER);
		if (!logDir.exists()) logDir.mkdirs();
		
		logThread = new Thread(() -> {
			File logFile = new File(logDir, getTime("full"));
			
			try {
				java.lang.Process process = Runtime.getRuntime().exec("logcat -v time *:V");
				InputStream in = process.getInputStream();
				FileWriter writer = new FileWriter(logFile, true);
				
				writeHeader(writer, "logcat -v time *:V");
				
				byte[] buf = new byte[1024];
				int len;
				
				while (isLogging && (len = in.read(buf)) != -1) {
					writer.write(new String(buf, 0, len));
					writer.flush();
				}
				
				writer.close();
				in.close();
			} catch (Exception e) {
				Log.e(TAG, "Full logcat error: " + e.getMessage());
			}
		});
		
		logThread.start();
	}
	
	// ─────────────────────────────────────────────
	// REAL-TIME CRASH TRIGGER MONITOR
	// ─────────────────────────────────────────────
	public static void startCrashTriggerMonitor(Context context) {
		if (triggerThread != null) return;
		
		triggerThread = new Thread(() -> {
			try {
				java.lang.Process process = Runtime.getRuntime().exec("logcat -v time");
				InputStream in = process.getInputStream();
				
				byte[] buffer = new byte[1024];
				StringBuilder builder = new StringBuilder();
				
				int len;
				while ((len = in.read(buffer)) != -1) {
					String chunk = new String(buffer, 0, len);
					builder.append(chunk);
					
					int index;
					while ((index = builder.indexOf("\n")) != -1) {
						String line = builder.substring(0, index);
						builder.delete(0, index + 1);
						
						if (isCrashSignal(line) && shouldTrigger()) {
							Log.e(TAG, "⚠️ Crash trigger detected");
							dumpAllDiagnostics(context);
						}
					}
				}
				
			} catch (Exception e) {
				Log.e(TAG, "Trigger monitor error: " + e.getMessage());
			}
		});
		
		triggerThread.start();
	}
	
	// ─────────────────────────────────────────────
	// CRASH SIGNAL DETECTION
	// ─────────────────────────────────────────────
	private static boolean isCrashSignal(String line) {
		return line.contains("FATAL") ||
		line.contains("Fatal signal") ||
		line.contains("signal ") ||
		line.contains("backtrace") ||
		line.contains("Abort message") ||
		line.contains("libc") ||
		line.contains("DEBUG") ||
		line.contains("ANR") ||
		line.contains("native crash") ||
		line.contains("EGL") ||
		line.contains("OpenGL") ||
		line.contains("gralloc") ||
		line.contains("SIGSEGV") ||
		line.contains("SIGABRT");
	}
	
	// ─────────────────────────────────────────────
	// DEBOUNCE (avoid spam)
	// ─────────────────────────────────────────────
	private static boolean shouldTrigger() {
		long now = System.currentTimeMillis();
		if (now - lastDumpTime < 5000) return false;
		lastDumpTime = now;
		return true;
	}
	
	// ─────────────────────────────────────────────
	// DUMP ALL LOGS INSTANTLY
	// ─────────────────────────────────────────────
	private static void dumpAllDiagnostics(Context context) {
		File logDir = new File(context.getExternalFilesDir(null), LOG_FOLDER);
		if (!logDir.exists()) logDir.mkdirs();
		
		int pid = android.os.Process.myPid();
		
		runCommandToFile(logDir,
		"logcat -d -t 200",
		"instant_full");
		
		runCommandToFile(logDir,
		"logcat -d --pid=" + pid,
		"instant_pid");
		
		runCommandToFile(logDir,
		"logcat -d *:E | tail -80",
		"instant_errors");
		
		runCommandToFile(logDir,
		"logcat -d | grep -E 'FATAL|signal|backtrace|Abort' | tail -60",
		"instant_crash");
		
		runCommandToFile(logDir,
		"run-as com.alpha.naty ls /data/tombstones/ 2>/dev/null || ls /data/tombstones/",
		"instant_tombstones");
		
		runCommandToFile(logDir,
		"cat /data/tombstones/tombstone_00",
		"instant_tombstone_00");
	}
	
	// ─────────────────────────────────────────────
	// DELAYED DIAGNOSTICS (4 sec)
	// ─────────────────────────────────────────────
	public static void runDelayedDiagnostics(Context context) {
		File logDir = new File(context.getExternalFilesDir(null), LOG_FOLDER);
		
		new Handler(Looper.getMainLooper()).postDelayed(() -> {
			
			int pid = android.os.Process.myPid();
			
			runCommandToFile(logDir,
			"logcat -d | grep -E 'FATAL|signal|fault|backtrace|threed|TDWorld' | tail -40",
			"crash");
			
			runCommandToFile(logDir,
			"logcat -d --pid=" + pid,
			"pid");
			
			runCommandToFile(logDir,
			"logcat -d *:E | grep -v 'mali_gralloc\\|chromium\\|WebView\\|cr_' | tail -60",
			"errors");
			
			runCommandToFile(logDir,
			"run-as com.alpha.naty ls /data/tombstones/ 2>/dev/null || ls /data/tombstones/",
			"tombstones_list");
			
			runCommandToFile(logDir,
			"cat /data/tombstones/tombstone_00",
			"tombstone_00");
			
		}, 4000);
	}
	
	// ─────────────────────────────────────────────
	// RUN SHELL → FILE
	// ─────────────────────────────────────────────
	private static void runCommandToFile(File dir, String command, String tag) {
		new Thread(() -> {
			File file = new File(dir, getTime(tag));
			
			try {
				String[] cmd = {"sh", "-c", command};
				java.lang.Process process = Runtime.getRuntime().exec(cmd);
				InputStream in = process.getInputStream();
				
				FileWriter writer = new FileWriter(file, true);
				
				writeHeader(writer, command);
				
				byte[] buf = new byte[1024];
				int len;
				
				while ((len = in.read(buf)) != -1) {
					writer.write(new String(buf, 0, len));
				}
				
				writer.close();
				in.close();
				
				Log.i(TAG, "Saved: " + tag);
			} catch (IOException e) {
				Log.e(TAG, "Error [" + tag + "]: " + e.getMessage());
			}
		}).start();
	}
	
	// ─────────────────────────────────────────────
	// HEADER WRITER
	// ─────────────────────────────────────────────
	private static void writeHeader(FileWriter writer, String command) throws IOException {
		writer.write("========================================\n");
		writer.write("COMMAND: " + command + "\n");
		writer.write("TIME: " + new Date().toString() + "\n");
		writer.write("========================================\n\n");
		writer.flush();
	}
	
	private static String getTime(String suffix) {
		String time = new SimpleDateFormat("yyyy-MM-dd_HH-mm-ss_SSS",
		Locale.getDefault()).format(new Date());
		
		return time + "_" + suffix + ".log";
	}
	
	// ─────────────────────────────────────────────
	// STOP
	// ─────────────────────────────────────────────
	public static void stop() {
		isLogging = false;
		
		if (logThread != null) {
			logThread.interrupt();
			logThread = null;
		}
		
		if (triggerThread != null) {
			triggerThread.interrupt();
			triggerThread = null;
		}
	}
}
