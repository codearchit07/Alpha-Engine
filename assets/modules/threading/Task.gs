package threading;
import threading;

public delegate void Job();
public delegate Object Work();

public class Task<T> {
    // 0 pending, 1 completed, 2 faulted, 3 canceled  (read by the VM's `await`; keep the field names)
    public int state;
    public T result;
    public Exception error;
    private Job[] conts;
    private int contCount;

    public Task() { this.state = 0; this.contCount = 0; }

    public bool IsCompleted { get { return this.state != 0; } }
    public bool IsCompletedSuccessfully { get { return this.state == 1; } }
    public bool IsFaulted { get { return this.state == 2; } }
    public bool IsCanceled { get { return this.state == 3; } }
    public Exception Error { get { return this.error; } }

    // The value of a finished task; throws the task's exception if it failed or was canceled.
    // Reading it from an unfinished task is an error: await it instead (blocking would stall this thread).
    public T GetResult() {
        if (this.state == 1) return this.result;
        if (this.state == 0) throw new TaskNotCompletedException("The task has not completed; use 'await' instead of reading its result");
        throw this.error;
    }
    public T Result { get { return this.GetResult(); } }

    public void SetResult(T value) {
        if (this.state != 0) return;
        this.result = value;
        this.state = 1;
        this.Finish();
    }

    // completes a task that has no result value (Delay, WhenAll, ...)
    public void SetDone() {
        if (this.state != 0) return;
        this.state = 1;
        this.Finish();
    }

    public void SetException(Exception e) {
        if (this.state != 0) return;
        this.error = e;
        OperationCanceledException oce = e as OperationCanceledException;
        if (oce != null) this.state = 3;
        else this.state = 2;
        this.Finish();
    }

    public void SetCanceled() {
        this.SetException(new TaskCanceledException("The task was canceled."));
    }

    private void Finish() {
        int n = this.contCount;
        Job[] cs = this.conts;
        this.conts = null;
        this.contCount = 0;
        for (int i = 0; i < n; i++) Native.Post(cs[i]);
    }

    // `j` runs on this isolate's run loop once the task has finished (immediately queued if it already has)
    public void OnCompleted(Job j) {
        if (this.state != 0) { Native.Post(j); return; }
        if (this.conts == null) this.conts = new Job[4];
        if (this.contCount == this.conts.Length) {
            Job[] bigger = new Job[this.contCount * 2];
            for (int i = 0; i < this.contCount; i++) bigger[i] = this.conts[i];
            this.conts = bigger;
        }
        this.conts[this.contCount] = j;
        this.contCount = this.contCount + 1;
    }

    // ---- creating tasks ----------------------------------------------------------------------------------

    // Runs `fn` on a pool worker thread, in its own isolate. Everything `fn` captures is COPIED to the worker, and its
    // return value is copied back; the two sides share nothing (use a CancellationToken for signals).
    public static Task<T> Run<T>(Work work) {
        Task<T> t = new Task<T>();
        Native.RunOnWorker(work, t);
        return t;
    }

    // Same, but the task finishes as canceled without starting if the token is already canceled. `fn` receives the
    // cancellation by capturing the token and checking it.
    public static Task<T> Run<T>(Work work, CancellationToken token) {
        Task<T> t = new Task<T>();
        if (token.IsCancellationRequested) {
            t.SetException(new TaskCanceledException("The task was canceled before it started."));
            return t;
        }
        Native.RunOnWorker(work, t);
        return t;
    }

    public static Task<T> FromResult<T>(T value) {
        Task<T> t = new Task<T>();
        t.SetResult(value);
        return t;
    }

    // Finishes after `ms` milliseconds without blocking any thread.
    public static Task<T> Delay<T>(int ms) {
        Task<T> t = new Task<T>();
        Native.PostDelayed(() => { t.SetDone(); }, ms);
        return t;
    }

    // ... or as canceled as soon as the token is canceled.
    public static Task<T> Delay<T>(int ms, CancellationToken token) {
        Task<T> t = new Task<T>();
        if (token.IsCancellationRequested) {
            t.SetException(new TaskCanceledException("The delay was canceled."));
            return t;
        }
        long timer = Native.PostDelayed(() => {
            if (token.IsCancellationRequested) t.SetException(new TaskCanceledException("The delay was canceled."));
            else t.SetDone();
        }, ms);
        token.Register(() => {
            Native.CancelTimer(timer);
            t.SetException(new TaskCanceledException("The delay was canceled."));
        });
        return t;
    }

    // Finishes when every task has. If any failed, it fails with the first failure (in array order).
    public static Task<T> WhenAll<T>(Task<T>[] tasks) {
        Task<T> result = new Task<T>();
        if (tasks.Length == 0) { result.SetDone(); return result; }
        WhenState st = new WhenState(tasks.Length, result);
        for (int i = 0; i < tasks.Length; i++) {
            Task<T> t = tasks[i];
            t.OnCompleted(() => {
                if (t.state > 1 && st.first == null) st.first = t.error;
                st.remaining = st.remaining - 1;
                if (st.remaining == 0) {
                    if (st.first != null) st.result.SetException(st.first);
                    else st.result.SetDone();
                }
            });
        }
        return result;
    }

    // fixed-arity forms: Task.WhenAll(a, b), Task.WhenAll(a, b, c), ...
    public static Task<T> WhenAll<T>(Task<T> a, Task<T> b) {
        Task<T>[] all = new Task<T>[2];
        all[0] = a; all[1] = b;
        return Task.WhenAll(all);
    }
    public static Task<T> WhenAll<T>(Task<T> a, Task<T> b, Task<T> c) {
        Task<T>[] all = new Task<T>[3];
        all[0] = a; all[1] = b; all[2] = c;
        return Task.WhenAll(all);
    }
    public static Task<T> WhenAll<T>(Task<T> a, Task<T> b, Task<T> c, Task<T> d) {
        Task<T>[] all = new Task<T>[4];
        all[0] = a; all[1] = b; all[2] = c; all[3] = d;
        return Task.WhenAll(all);
    }
    public static Task<T> WhenAny<T>(Task<T> a, Task<T> b) {
        Task<T>[] all = new Task<T>[2];
        all[0] = a; all[1] = b;
        return Task.WhenAny(all);
    }

    // Finishes with the first task to finish (its Result is that task).
    public static Task<T> WhenAny<T>(Task<T>[] tasks) {
        Task<T> result = new Task<T>();
        WhenState st = new WhenState(tasks.Length, result);
        for (int i = 0; i < tasks.Length; i++) {
            Task<T> t = tasks[i];
            t.OnCompleted(() => {
                if (!st.any) { st.any = true; st.result.SetResult(t); }
            });
        }
        return result;
    }
}
