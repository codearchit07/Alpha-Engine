package threading;
import threading;

public class CancellationTokenSource {
    private long flag;

    public CancellationTokenSource() { this.flag = Native.NewFlag(); }

    public CancellationToken Token {
        get { return new CancellationToken(this.flag); }
    }

    public bool IsCancellationRequested {
        get { return Native.GetFlag(this.flag); }
    }

    public void Cancel() {
        if (Native.GetFlag(this.flag)) return;
        Native.SetFlag(this.flag);
        CancelRegistry.Fire(this.flag);
    }

    // request cancellation after `ms` milliseconds
    public void CancelAfter(int ms) {
        CancellationTokenSource self = this;
        Native.PostDelayed(() => { self.Cancel(); }, ms);
    }
}
