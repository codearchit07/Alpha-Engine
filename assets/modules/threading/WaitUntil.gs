package threading;
import threading;
import lang;

public delegate bool Condition();

public class WaitUntil {
    public Condition cond;
    public WaitUntil(Condition cond) { this.cond = cond; }
}
