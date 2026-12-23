// lang/Object.gs — the implicit root of every class that doesn't
// declare its own base class (see gs_regirgen.h's compileClass, which
// sets this as the base automatically). Every class's constructor
// calls its base constructor — for a class with no explicit base,
// that's Object's, via CallDirect (see compileCtor's implicit
// zero-arg base-call logic) — so ultimately every object's
// construction chain runs through here, exactly like Java's implicit
// `extends Object` / C#'s implicit `: object`.
//
// This file is auto-linked into EVERY compilation (see RegIRGen::
// compile()) — you never need `import lang;` yourself, the same
// way you'd never write `using java.lang.Object;` in Java.
package lang;

public class Object {
    public Object() = default;

    // Overridable string representation — override this in your own
    // classes for meaningful output; the default just names the
    // runtime type (see getClassName()'s doc comment for why that one
    // specifically needs native support and the others don't).
    public virtual string ToString() {
        return this.GetClassName();
    }

    // Default equality is REFERENCE identity (same object, not same
    // field values) — matches every mainstream OOP language's default
    // Object.equals(); override in your own classes for value equality.
    public virtual bool Equals(Object other) {
        return this == other;
    }

    // No real identity-hash primitive is exposed to GScript (no
    // pointer-to-int conversion at the language level), so the default
    // is a constant — override in your own classes if you actually
    // need hashCode() to distinguish instances (e.g. for use as a
    // lang.Dictionary key type, though Dictionary's own indexOf
    // currently compares keys with == directly rather than hashing).
    public virtual int GetHashCode() {
        return 0;
    }

    // The runtime class name, e.g. "Test" for a `new Test()` instance
    // referenced through an Object-typed variable — needs
    // gs_reginterp.h's native support (StructObj.typeName isn't
    // observable from pure GScript any other way), see that file's
    // tryBuiltinCall for the implementation. NOT virtual — always
    // reports the ACTUAL runtime type regardless of any override
    // shadowing further down the chain (there's nothing meaningful to
    // override here; unlike toString/equals/hashCode, there's no
    // "custom" class-name logic a subclass could sensibly provide).
    public native string GetClassName();

    // ── Static helpers (C#'s static Object.Equals/Object.ReferenceEquals) ──
    // Added as STATIC methods only — nothing above this line changes,
    // and nothing here can affect any subclass's own overriding of
    // toString/equals/hashCode, since these don't participate in
    // virtual dispatch at all (matching C#'s own object.ReferenceEquals/
    // object.Equals(object,object), which are static for exactly this
    // reason: you can call them even when one or both arguments might
    // be an overridden-equals() type, or null, without any virtual
    // dispatch surprises).

    // referenceEquals — identity comparison, ALWAYS (bypasses any
    // overridden instance equals() entirely, unlike this.equals(other)
    // above). Useful when you specifically need to know "are these the
    // literal same object" regardless of what a subclass's equals()
    // does.
    public static bool ReferenceEquals(Object a, Object b) {
        return a == b;
    }

    // equals(a, b) — null-safe static equality (C#'s static
    // object.Equals(object, object)): true if both are the same
    // reference (covers both-null too), false if exactly one is null,
    // otherwise defers to a's own (possibly overridden) instance
    // equals(). Saves the caller from writing the same
    // both-null/one-null guard themselves before calling a.equals(b).
    public static bool EqualsStatic(Object a, Object b) {
        if (a == b) return true;
        if (a == null || b == null) return false;
        return a.Equals(b);
    }
}
