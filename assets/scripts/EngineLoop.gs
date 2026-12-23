package AlphaGame;

import AlphaEngine;
import threading;

// EngineLoop.gs - the engine's own per-tick hook for the G# task runtime. NOT attached to any node ("$library").
//
// The engine calls Frame(dt) once per simulation tick, on the thread that runs scripts. It
//   * Native.Pump():     runs what is ready on this thread: `await` continuations, timers, finished worker (Task.Run) results
//   * Coroutines.Tick(): advances every coroutine started with Coroutines.Start(IEnumerator) (`yield return ...`)
// so an `await` in a script always resumes on the script thread, never on a worker, and neither blocks the frame.
public class EngineLoop {
    public static void Frame(float dt) {
        Native.Pump();
        Coroutines.Tick(dt);
    }
}
