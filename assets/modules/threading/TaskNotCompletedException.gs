package threading;
import threading;

// Result of an unfinished task was read: use `await` (or check IsCompleted) instead of blocking.
public class TaskNotCompletedException : Exception {
    public TaskNotCompletedException(string msg) : base(msg) {}
}
