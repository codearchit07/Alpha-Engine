package com.alpha.naty;

import android.content.Context;
import android.os.Build;
import android.os.Environment;
import java.io.*;

public class StorageExporter {

    public static void exportAll(Context context) {
        File source = context.getExternalFilesDir(null); // /Android/data/...
        File dest = new File(Environment.getExternalStoragePublicDirectory(
                Environment.DIRECTORY_DOWNLOADS), "ALPHA_DAT");

        if (!dest.exists()) dest.mkdirs();

        copyRecursive(source, dest);
    }

    private static void copyRecursive(File src, File dst) {
        if (src == null || !src.exists()) return;

        if (src.isDirectory()) {
            if (!dst.exists()) dst.mkdirs();

            File[] files = src.listFiles();
            if (files != null) {
                for (File file : files) {
                    copyRecursive(file, new File(dst, file.getName()));
                }
            }
        } else {
            copyFile(src, dst);
        }
    }

    private static void copyFile(File src, File dst) {
        try (InputStream in = new FileInputStream(src);
             OutputStream out = new FileOutputStream(dst)) {

            byte[] buffer = new byte[8192];
            int len;
            while ((len = in.read(buffer)) > 0) {
                out.write(buffer, 0, len);
            }

        } catch (Exception e) {
            e.printStackTrace();
        }
    }
}