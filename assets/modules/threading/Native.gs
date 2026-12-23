// threading/Native.gs -- the primitives of the task runtime. Everything else in package `threading` is ordinary
// G# built on these. They are implemented natively by the VM (gs_vm_threads.inc) and by the AOT runtime, on top of
// the shared C++ thread pool in gs_task_rt.h.
//
// Execution model: every OS thread that runs G# code is an ISOLATE with its own heap. There is no shared memory and
// no global lock. A closure given to RunOnWorker is deep-copied into a worker isolate; the worker's result is
// deep-copied back and delivered to the Task on the originating isolate's own thread.
package threading;
import threading;

public delegate void Job();
public delegate Object Work();

public class Native {
    // queue `j` on this isolate's run loop (it runs on this thread, later)
    public static native void Post(Job j);
    // same, after `ms` milliseconds; returns a timer id for CancelTimer
    public static native long PostDelayed(Job j, int ms);
    public static native void CancelTimer(long id);
    // run `fn` on a pool worker (in its own isolate); the result completes `task` back on this isolate
    public static native void RunOnWorker(Work work, Object task);
    // run what is ready (timers, continuations, worker results) once; returns how many items ran
    public static native int Pump();
    // pump until nothing is queued, no timer is pending and no worker result is outstanding
    public static native void RunLoop();
    // cancellation flags: process-wide atomics, so every isolate's copy of a token sees the same state
    public static native long NewFlag();
    public static native void SetFlag(long id);
    public static native bool GetFlag(long id);
    public static native long NowMs();
    // blocks only the calling OS thread
    public static native void Sleep(int ms);
    // 0 = the main isolate, 1.. = worker isolates
    public static native int ThreadId();
    public static native bool IsWorker();
    public static native int WorkerCount();
}
