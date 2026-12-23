// lang/Dictionary.gs — pure declaration file. Every table-touching
// method below is `native`; the real implementation (a packed,
// open-addressing hash table — GSDict/DictEntry, see gs_gsdict.h) lives
// entirely in C++ (gs_reginterp.h's nativeDict* methods + gs_types.h's
// DictObj). This file exists only so the compiler has a type/method-
// signature surface to check calls against — see gs_regirgen.h's
// method-resolution code, which needs a declared signature for every
// method call site regardless of whether the body is interpreted or
// native.
//
// v11.37 rewrite: this file used to ALSO carry the table's actual
// STORAGE as GScript-visible fields (buckets/bucketCount/count/
// tombstones) even after the table's logic went fully native — every
// native method reached into those fields via hand-resolved slot
// indices. That coupling caused a real crash the moment a compiled
// call site and this file's field layout drifted out of sync
// ("Dictionary class missing buckets/bucketCount/count/tombstones
// fields") — nothing enforced they'd ever match, since a compiled
// Collatz.gsrc from an OLDER build of this file has no way to know
// this file's fields changed shape. Removing the fields removes that
// whole class of bug: a Dictionary/HashMap instance is now a DictObj
// (see gs_types.h), a real GC object with its own native `GSDict
// table` member — there is no GScript-visible field layout for
// anything to drift out of sync WITH anymore. (KeyNotFoundException,
// DictionaryIterator, and HashMap below still carry their own small
// amount of ordinary glue logic — a cursor, an exception's base-class
// delegation — since none of that participates in the table's own
// storage layout the way the removed fields did.)
//
// Requires: gscript's indexer-operator feature — public V operator[](K)
// and public void operator[]=(K, V) — see gs_parser.cpp's "operator["
// handling and gs_regirgen.h's compileIndexGet/compileIndexAssign for
// how dict["key"] compiles down to a real method call, not a raw
// array-element opcode.
package lang;
import System;
import lang;

public class KeyNotFoundException : Exception {
    public KeyNotFoundException(string msg) : base(msg) {}
}

public class Dictionary<K, V> : Iterable<Tuple> {
    // No fields — see this file's own header comment. `new
    // Dictionary<K,V>()`/`new HashMap<K,V>()` is special-cased in
    // ROp::NewObj (gs_reginterp.h) to allocate a DictObj instead of a
    // plain StructObj; its native `table` (a GSDict, zero-initialized —
    // capacity 0 until the first put()) needs no constructor-side setup.
    public Dictionary() { }

    public native void Put(K key, V value);
    public native V Get(K key);
    public native V GetOrDefault(K key, V fallback);
    public native bool ContainsKey(K key);
    public native bool Remove(K key);
    public native int Size();
    public native bool IsEmpty();
    public native void Clear();
    // Pre-sizes the table for `capacity` entries in one allocation,
    // skipping the doubling-rehash cascade a dict otherwise pays for
    // as it grows from empty. Call it right after construction when
    // you know (or can estimate) the final entry count.
    public native void EnsureCapacity(int capacity);

    // One hash+probe that returns both "found" and the value, via a
    // caller-supplied length-1 array standing in for an out-parameter
    // (the language has no ref/out params). Create the holder ONCE
    // outside a loop and reuse it — that's what keeps this allocation-
    // free on repeated calls. Replaces the classic
    //   while (!d.containsKey(x)) { ... }
    //   use(d[x]);
    // double-lookup (hash+probe for x twice) with a single lookup:
    //   V[] slot = new V[1];
    //   while (!d.tryGet(x, slot)) { ... }
    //   use(slot[0]);
    public native bool TryGet(K key, V[] outHolder);

    // ── Indexer syntax: dict["key"] = value; value = dict["key"]; ────
    public native V operator[](K key);
    public native void operator[]=(K key, V value);

    // Snapshots every live entry into an array of (key, value) Tuples,
    // for iterator() below — see DictionaryIterator's own comment for
    // why a snapshot rather than a live cursor over the table.
    public native Tuple[] EntriesSnapshot();

    // ── Iterable<Tuple> — order is bucket order, NOT insertion order.
    public override Iterator<Tuple> Iterator() {
        return new DictionaryIterator<K, V>(this.EntriesSnapshot());
    }
}

// Companion iterator for Dictionary<K,V> — walks a pre-built snapshot
// array of (key, value) Tuples (see entriesSnapshot() above) by plain
// index, so a put()/remove() mid-iteration can't corrupt the walk the
// way mutating a live hash table under an in-progress iterator
// normally can (the tradeoff — same one Java's own fail-fast iterators
// exist to avoid — is that the snapshot won't reflect mutations made
// after iterator() was called).
public class DictionaryIterator<K, V> : Iterator<Tuple> {
    private Tuple[] entries;
    private int pos;

    public DictionaryIterator(Tuple[] entries) {
        this.entries = entries;
        this.pos = 0;
    }

    public override bool HasNext() {
        return this.pos < this.entries.Length;
    }

    public override Tuple Next() {
        Tuple entry = this.entries[this.pos];
        this.pos = this.pos + 1;
        return entry;
    }
}

// lang/HashMap.gs's content lives here too (single file, same reasoning
// as lang/List.gs's own ListIterator co-location) — a name-compatible
// alias for code that expects a `HashMap` type specifically. Inherits
// EVERYTHING from Dictionary<K,V>, including Iterable<Tuple> (via the
// base-class chain) and the DictObj representation — ROp::NewObj's own
// ancestor walk recognizes HashMap as a Dictionary subclass, so it gets
// a DictObj too, not a plain StructObj.
public class HashMap<K, V> : Dictionary<K, V> {
    public HashMap() = default;
}
