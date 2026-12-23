package threading;
import threading;

public delegate void Job();

public class CancellationToken {
    public long flag;

    public CancellationToken() { this.flag = 0; }
    public CancellationToken(long flag) { this.flag = flag; }

    // the token that can never be canceled
    public static CancellationToken None() { return new CancellationToken(0); }

    public bool CanBeCanceled() { return this.flag != 0; }

    public bool IsCancellationRequested {
        get { return this.flag != 0 && Native.GetFlag(this.flag); }
    }

    public void ThrowIfCancellationRequested() {
        if (this.flag != 0 && Native.GetFlag(this.flag)) {
            throw new OperationCanceledException("The operation was canceled.");
        }
    }

    // `cb` runs (on this isolate) when the token is canceled; if it already is, it is queued right away
    public void Register(Job cb) {
        if (this.flag == 0) return;
        if (Native.GetFlag(this.flag)) { Native.Post(cb); return; }
        CancelRegistry.Add(this.flag, cb);
    }
}
