package threading;
import threading;

public class TaskCanceledException : OperationCanceledException {
    public TaskCanceledException(string msg) : base(msg) {}
}
