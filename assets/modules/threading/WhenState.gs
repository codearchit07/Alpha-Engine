package threading;
import threading;

// shared bookkeeping for WhenAll / WhenAny
public class WhenState {
    public int remaining;
    public Task result;
    public Exception first;
    public bool any;
    public WhenState(int n, Task result) { this.remaining = n; this.result = result; this.first = null; this.any = false; }
}
