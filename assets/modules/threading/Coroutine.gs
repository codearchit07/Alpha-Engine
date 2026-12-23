package threading;
import threading;
import lang;

public delegate bool Condition();

public class Coroutine {
    public IEnumerator routine;
    public Coroutine parent;          // the coroutine waiting on this one (yield return otherCoroutine)
    public IEnumerator[] stack;       // nested iterators: `yield return SubRoutine();` runs it to completion first
    public int depth;
    public double waitLeft;
    public Condition waitCond;
    public bool waitCondValue;
    public bool finished;
    public bool stopped;
    public Coroutine waitingFor;
    public bool started;

    public Coroutine(IEnumerator routine) {
        this.routine = routine;
        this.stack = new IEnumerator[4];
        this.stack[0] = routine;
        this.depth = 1;
        this.finished = false;
        this.stopped = false;
        this.waitLeft = 0.0;
        this.waitCond = null;
        this.waitingFor = null;
        this.started = false;
    }

    public bool IsFinished { get { return this.finished; } }

    private void Push(IEnumerator e) {
        if (this.depth == this.stack.Length) {
            IEnumerator[] bigger = new IEnumerator[this.depth * 2];
            for (int i = 0; i < this.depth; i++) bigger[i] = this.stack[i];
            this.stack = bigger;
        }
        this.stack[this.depth] = e;
        this.depth = this.depth + 1;
    }

    // true while this coroutine still has to wait before it may run again
    private bool Blocked(double dt) {
        if (this.waitingFor != null) {
            if (this.waitingFor.finished) { this.waitingFor = null; return false; }
            return true;
        }
        if (this.waitCond != null) {
            Condition c = this.waitCond;
            bool v = c();
            if (v == this.waitCondValue) { this.waitCond = null; return false; }
            return true;
        }
        if (this.waitLeft > 0.0) {
            this.waitLeft = this.waitLeft - dt;
            if (this.waitLeft > 0.0) return true;
            this.waitLeft = 0.0;
        }
        return false;
    }

    // advance by one frame of `dt` seconds
    public void Step(double dt) {
        if (this.finished) return;
        if (this.started && this.Blocked(dt)) return;
        this.started = true;
        while (this.depth > 0) {
            IEnumerator top = this.stack[this.depth - 1];
            if (!top.MoveNext()) {
                this.stack[this.depth - 1] = null;
                this.depth = this.depth - 1;
                continue;                                  // the sub-routine finished: resume its parent in this frame
            }
            Object cur = top.Current;
            if (cur == null) return;                       // yield return null: next frame
            WaitForSeconds ws = cur as WaitForSeconds;
            if (ws != null) { this.waitLeft = ws.seconds; return; }
            WaitUntil wu = cur as WaitUntil;
            if (wu != null) { this.waitCond = wu.cond; this.waitCondValue = true; return; }
            WaitWhile ww = cur as WaitWhile;
            if (ww != null) { this.waitCond = ww.cond; this.waitCondValue = false; return; }
            WaitForNextFrame wf = cur as WaitForNextFrame;
            if (wf != null) return;
            IEnumerator sub = cur as IEnumerator;
            if (sub != null) { this.Push(sub); continue; }
            Coroutine other = cur as Coroutine;
            if (other != null) { this.waitingFor = other; return; }
            throw new Exception("A coroutine yielded something it cannot wait for. 'yield' waits for engine conditions (WaitForSeconds, WaitUntil, WaitWhile, null, a coroutine, an IEnumerator); to wait for a Task use 'await' in an async method.");
        }
        this.finished = true;
    }
}
