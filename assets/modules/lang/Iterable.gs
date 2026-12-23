// lang/Iterable.gs — the standard iterator-protocol interfaces (like
// Java's java.lang.Iterable<T>/java.util.Iterator<T>, or C#'s
// IEnumerable<T>/IEnumerator<T>). Shared by every collection in this
// library (List, Dictionary/HashMap, ...) — see each of their own
// files for how they implement it.
//
// NOTE: this exact file is DUPLICATED at modules_src/lang/Iterable.gs.
// System.String used to also implement Iterable<char> and needed this
// interface's source reachable from ITS OWN project root (modules_src)
// for gs_sema.h's/gs_regirgen.h's cross-module interface scan
// (scanInterfacesFromUsing) to recognize "Iterable" as an interface
// during String's own compile — modules_src/ and libs_src/ are separate
// source trees with separate project roots, so one copy couldn't serve
// both via `import lang;`'s normal dotted-path resolution.
// UPDATE: System.String has been removed (see
// CHANGES_this_session.md — strings are a primitive Value now, not a
// class), so this duplication may no longer be needed at all; verify
// against your modules_src tree (not present in this export) before
// deleting the modules_src copy, in case something else there still
// needs it. Keep both copies identical for as long as both exist.
//
// Any class that implements Iterable<T> (directly, or via inheriting
// from a class that does) can be used as the collection in a
// `for (T item in obj)` loop — the compiler detects this automatically
// at compile time (see gs_regirgen.h's compileForEach/
// classImplementsInterface) and emits:
//
//   var __it = obj.iterator();
//   while (__it.hasNext()) { T item = __it.next(); <loop body> }
//
// To use this from another file: `import lang;` then
// `class MyThing : Iterable<T> { ... }`. This works across the
// `import` boundary (unlike a class's runtime members, an
// interface has zero runtime representation — see
// gs_regirgen.h's scanInterfacesFromUsing for exactly how this file's
// declarations still reach every importing file's own compile-time
// interface-name table).
package lang;

public interface Iterable<T> {
    Iterator<T> Iterator();
}

public interface Iterator<T> {
    bool HasNext();
    T Next();
}
