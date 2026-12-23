// lang/List.gs — a growable, dynamically-sized array (like Java's
// ArrayList / C#'s List<T>). Supports both indexer syntax
// (list[i] = value / value = list[i]) and an explicit method API
// (add/get/set/removeAt/size/contains), plus a couple of common
// convenience helpers (first/last/clear/isEmpty). Backed by a plain
// GScript array that doubles in capacity when full.
//
// Implements the shared Iterable<T> (see lang/Iterable.gs) so
// `for (T item in someList)` works directly.
package lang;
import lang;

public class IndexOutOfRangeException2 : Exception {
    public IndexOutOfRangeException2(string msg) : base(msg) {}
}

public class List<T> : Iterable<T> {
    private T[] items;
    private int Count;
    private int cap;

    public List() {
        this.cap = 8;
        this.Count = 0;
        this.items = new T[this.cap];
    }

    private void EnsureCapacity(int needed) {
        if (needed <= this.cap) return;
        int newCap = this.cap * 2;
        if (newCap < needed) newCap = needed;
        T[] bigger = new T[newCap];
        for (int i = 0; i < this.Count; i++) {
            bigger[i] = this.items[i];
        }
        this.items = bigger;
        this.cap = newCap;
    }

    private void CheckBounds(int i) {
        if (i < 0 || i >= this.Count) {
            throw new IndexOutOfRangeException2("List index " + i + " out of range (size=" + this.Count + ")");
        }
    }

    public void Add(T value) {
        this.EnsureCapacity(this.Count + 1);
        this.items[this.Count] = value;
        this.Count = this.Count + 1;
    }

    public T Get(int i) {
        this.CheckBounds(i);
        return this.items[i];
    }

    public void Set(int i, T value) {
        this.CheckBounds(i);
        this.items[i] = value;
    }

    public void InsertAt(int i, T value) {
        if (i < 0 || i > this.Count) {
            throw new IndexOutOfRangeException2("List insert index " + i + " out of range (size=" + this.Count + ")");
        }
        this.EnsureCapacity(this.Count + 1);
        for (int j = this.Count; j > i; j--) {
            this.items[j] = this.items[j - 1];
        }
        this.items[i] = value;
        this.Count = this.Count + 1;
    }

    public T RemoveAt(int i) {
        this.CheckBounds(i);
        T removed = this.items[i];
        for (int j = i; j < this.Count - 1; j++) {
            this.items[j] = this.items[j + 1];
        }
        this.Count = this.Count - 1;
        return removed;
    }

    public bool Contains(T value) {
        for (int i = 0; i < this.Count; i++) {
            if (this.items[i] == value) return true;
        }
        return false;
    }

    public int IndexOf(T value) {
        for (int i = 0; i < this.Count; i++) {
            if (this.items[i] == value) return i;
        }
        return -1;
    }

    public int Size() {
        return this.Count;
    }

    public bool IsEmpty() {
        return this.Count == 0;
    }

    public void Clear() {
        this.Count = 0;
    }

    public T First() {
        this.CheckBounds(0);
        return this.items[0];
    }

    public T Last() {
        this.CheckBounds(this.Count - 1);
        return this.items[this.Count - 1];
    }

    // ── Indexer syntax: list[i] = value; value = list[i]; ─────────────
    public T operator[](int i) {
        return this.Get(i);
    }
    public void operator[]=(int i, T value) {
        this.Set(i, value);
    }

    // ── Iterable<T> — see this file's header comment. Lets
    //    `for (T item in someList)` work directly, instead of needing
    //    an index-based `for (int i = 0; i < someList.size(); i++)`
    //    loop. Uses PUBLIC accessors (get/size), not direct field
    //    access, since ListIterator is a separate class from List.
    public override Iterator<T> Iterator() {
        return new ListIterator<T>(this);
    }
}

// Companion iterator for List<T> — a simple index-based cursor over
// the list's PUBLIC api (get/size), so it works regardless of how
// List<T> stores its elements internally.
public class ListIterator<T> : Iterator<T> {
    private List<T> source;
    private int pos;

    public ListIterator(List<T> source) {
        this.source = source;
        this.pos = 0;
    }

    public override bool HasNext() {
        return this.pos < this.source.Size();
    }

    public override T Next() {
        T value = this.source.Get(this.pos);
        this.pos = this.pos + 1;
        return value;
    }
}
