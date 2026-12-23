package threading;
import threading;
import lang;

public delegate bool Condition();

public class WaitWhile {
    public Condition cond;
    public WaitWhile(Condition cond) { this.cond = cond; }
}
