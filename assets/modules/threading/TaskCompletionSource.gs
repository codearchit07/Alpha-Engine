package threading;
import threading;

// Lets code that is not async produce a Task by hand: complete it with SetResult / SetException.
public class TaskCompletionSource<T> {
    private Task<T> task;
    public TaskCompletionSource() { this.task = new Task<T>(); }
    public Task<T> Task { get { return this.task; } }
    public void SetResult(T value) { this.task.SetResult(value); }
    public void SetException(Exception e) { this.task.SetException(e); }
    public void SetCanceled() { this.task.SetCanceled(); }
}
