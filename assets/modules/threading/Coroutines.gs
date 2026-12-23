package threading;
import threading;
import lang;

// The scheduler. Call Tick(dt) once per frame from the engine's main loop.
public class Coroutines {
    private static Coroutine[] active;
    private static int count = 0;

    public static Coroutine Start(IEnumerator routine) {
        Coroutine c = new Coroutine(routine);
        int n = Coroutines.count;
        Coroutine[] list = Coroutines.active;
        if (n == 0) { list = new Coroutine[8]; }                 // (a null static array does not compare equal to null here)
        if (n == list.Length) {
            Coroutine[] bigger = new Coroutine[n * 2];
            for (int i = 0; i < n; i++) bigger[i] = list[i];
            list = bigger;
        }
        list[n] = c;
        Coroutines.active = list;
        Coroutines.count = n + 1;
        return c;
    }

    public static void Stop(Coroutine c) { c.stopped = true; c.finished = true; }

    public static void StopAll() {
        int n = Coroutines.count;
        if (n == 0) return;
        Coroutine[] list = Coroutines.active;
        for (int i = 0; i < n; i++) { list[i].stopped = true; list[i].finished = true; }
    }

    public static int Count { get { return Coroutines.count; } }

    // one frame: step every running coroutine, then drop the finished ones
    public static void Tick(double dt) {
        int n = Coroutines.count;
        if (n == 0) return;
        Coroutine[] list = Coroutines.active;                           // coroutines started during this frame first run next frame
        for (int i = 0; i < n; i++) {
            Coroutine c = list[i];
            if (!c.finished) c.Step(dt);
        }
        list = Coroutines.active;                           // Start() may have grown the array
        int total = Coroutines.count;
        int w = 0;
        for (int j = 0; j < total; j++) {
            Coroutine c2 = list[j];
            if (!c2.finished) { list[w] = c2; w = w + 1; }
        }
        for (int k = w; k < total; k++) list[k] = null;
        Coroutines.count = w;
    }
}
