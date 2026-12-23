// lang/Tuple.gs — a fixed-size, IMMUTABLE, index-accessed collection
// (like Python's tuple, or C#'s ValueTuple used positionally). Unlike
// the language's other generic collections (List<T>, Dictionary<K,V>),
// Tuple is NOT generic — it holds a fixed-size Object[] internally, so
// one Tuple can freely mix element types:
//
//   Tuple point  = new Tuple(10, 20);
//   Tuple person = new Tuple("Alice", 25, true);
//   Tuple mixed  = new Tuple(10, "hello", true, 3.14);
//
//   System.println(point[0]);   // 10
//   System.println(person[1]);  // 25
//
// Access is by INDEX only — tuple[0], tuple[1], ... — not by a named
// item1/item2 accessor, and there is no operator[]= (no setter): once
// constructed, a Tuple's contents can never change. Immutability comes
// from TWO things together: the `elements` array is `readonly` (see
// upgrades.md "readonly") so it can never be REBOUND to a different
// array after construction, AND it's `private` with no exposed setter,
// so nothing outside this file can reach in and mutate an individual
// slot either (`readonly Object[] elements` alone would only stop
// reassigning the ARRAY REFERENCE itself, not writing through it —
// exactly like C#'s own `readonly` on an array field — so encapsulation
// is doing the other half of the immutability guarantee here).
//
// Implements Iterable<Object> (see lang/Iterable.gs) so
// `for (Object item in someTuple)` also works, walking elements in
// order — see examples/TupleExample.gs, and
// examples/IterableDictTupleExample.gs for Dictionary<K,V>/
// HashMap<K,V> using a 2-element Tuple as their iteration entry type
// (entry[0] = key, entry[1] = value).
//
// NOTE: `Tuple t = (10, "Hello", true);` (a bare parenthesized literal
// constructing a Tuple, as opposed to `new Tuple(10, "Hello", true)`)
// is planned but not yet implemented — this file is the underlying
// class that syntax will eventually target; for now, construct a Tuple
// explicitly via `new Tuple(...)`, same as any other class.
package lang;
import lang;

public class TupleIndexException : Exception {
    public TupleIndexException(string msg) : base(msg) {}
}

public class Tuple : Iterable<Object> {
    private readonly Object[] Elements;

    public Tuple(Object a) {
        this.Elements = new Object[1];
        this.Elements[0] = a;
    }
    public Tuple(Object a, Object b) {
        this.Elements = new Object[2];
        this.Elements[0] = a;
        this.Elements[1] = b;
    }
    public Tuple(Object a, Object b, Object c) {
        this.Elements = new Object[3];
        this.Elements[0] = a;
        this.Elements[1] = b;
        this.Elements[2] = c;
    }
    public Tuple(Object a, Object b, Object c, Object d) {
        this.Elements = new Object[4];
        this.Elements[0] = a;
        this.Elements[1] = b;
        this.Elements[2] = c;
        this.Elements[3] = d;
    }
    public Tuple(Object a, Object b, Object c, Object d, Object e) {
        this.Elements = new Object[5];
        this.Elements[0] = a;
        this.Elements[1] = b;
        this.Elements[2] = c;
        this.Elements[3] = d;
        this.Elements[4] = e;
    }
    public Tuple(Object a, Object b, Object c, Object d, Object e, Object f) {
        this.Elements = new Object[6];
        this.Elements[0] = a;
        this.Elements[1] = b;
        this.Elements[2] = c;
        this.Elements[3] = d;
        this.Elements[4] = e;
        this.Elements[5] = f;
    }

    // Fixed after construction — see this file's header comment.
    public int Size() {
        return this.Elements.Length();
    }

    // tuple[index] — read-only (no operator[]= — see header comment).
    public Object operator[](int index) {
        if (index < 0 || index >= this.Elements.Length()) {
            throw new TupleIndexException("Tuple index out of range: " + index
                + " (size " + this.Elements.Length() + ")");
        }
        return this.Elements[index];
    }

    // ── Iterable<Object> — see this file's header comment. Lets
    //    `for (Object item in someTuple)` walk elements in order.
    public override Iterator<Object> Iterator() {
        return new TupleIterator(this);
    }

    public override string ToString() {
        string result = "(";
        for (int i in 0..this.Elements.Length()) {
            if (i > 0) result = result + ", ";
            result = result + this.Elements[i];
        }
        return result + ")";
    }
}

// Companion iterator for Tuple — a simple index-based cursor over the
// tuple's own PUBLIC api (operator[]/size()).
public class TupleIterator : Iterator<Object> {
    private Tuple source;
    private int pos;

    public TupleIterator(Tuple source) {
        this.source = source;
        this.pos = 0;
    }

    public override bool HasNext() {
        return this.pos < this.source.Size();
    }

    public override Object Next() {
        Object value = this.source[this.pos];
        this.pos = this.pos + 1;
        return value;
    }
}
