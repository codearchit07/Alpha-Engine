package threading;
import threading;

public delegate void Job();

// callbacks registered on a flag in this isolate
public class CancelRegistry {
    public static long[] flags;
    public static Job[] callbacks;
    public static int count = 0;

    public static void Add(long flag, Job cb) {
        int n = CancelRegistry.count;
        long[] fl = CancelRegistry.flags;
        Job[] cbs = CancelRegistry.callbacks;
        if (n == 0) { fl = new long[8]; cbs = new Job[8]; }
        if (n == fl.Length) {
            long[] f2 = new long[n * 2];
            Job[] c2 = new Job[n * 2];
            for (int i = 0; i < n; i++) { f2[i] = fl[i]; c2[i] = cbs[i]; }
            fl = f2;
            cbs = c2;
        }
        fl[n] = flag;
        cbs[n] = cb;
        CancelRegistry.flags = fl;
        CancelRegistry.callbacks = cbs;
        CancelRegistry.count = n + 1;
    }

    // run and drop every callback registered on `flag`
    public static void Fire(long flag) {
        int n = CancelRegistry.count;
        if (n == 0) return;
        long[] fl = CancelRegistry.flags;
        Job[] cbs = CancelRegistry.callbacks;
        Job[] todo = new Job[n];
        int k = 0;
        int w = 0;
        for (int i = 0; i < n; i++) {
            if (fl[i] == flag) { todo[k] = cbs[i]; k = k + 1; }
            else { fl[w] = fl[i]; cbs[w] = cbs[i]; w = w + 1; }
        }
        CancelRegistry.count = w;
        for (int j = 0; j < k; j++) { Job cb = todo[j]; cb(); }
    }
}
