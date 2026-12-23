package threading;
import threading;
import lang;

public class IEnumerator {
    public native bool MoveNext();
    public native Object GetCurrent();
    public Object Current { get { return this.GetCurrent(); } }
}
