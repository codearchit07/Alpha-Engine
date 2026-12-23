package threading;
import threading;
import lang;

// A minimal main loop for scripts and demos: each frame it runs ready continuations (awaits, timers, worker results)
// and ticks the coroutines, then sleeps to hold `fps`. Returns when nothing is left to do.
public class MainLoop {
    public static int RunFrames(int fps, int maxFrames) {
        int frameMs = 1000 / fps;
        double dt = 1.0 / fps;
        int frames = 0;
        long next = Native.NowMs();
        while (frames < maxFrames) {
            Native.Pump();
            Coroutines.Tick(dt);
            frames = frames + 1;
            if (Coroutines.Count == 0 && Native.Pump() == 0) {
                // nothing runnable: finish when no timer/worker is outstanding either
                Native.RunLoop();
                if (Coroutines.Count == 0) return frames;
            }
            next = next + frameMs;
            long now = Native.NowMs();
            if (next > now) Native.Sleep((int)(next - now));
        }
        return frames;
    }
}
