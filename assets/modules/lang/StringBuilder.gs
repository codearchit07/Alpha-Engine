// lang/StringBuilder.gs — accumulates string pieces and joins them once
// in toString(), instead of the O(n^2) cost of repeated `s = s + part;`
// (each '+' on a plain String builds a brand-new combined string, so a
// loop of N appends done that way copies O(n) bytes on average N times
// = O(n^2) total; this collects the parts and joins exactly once).
package lang;
import lang;

public class StringBuilder {
    private List<string> parts;
    private int totalLen;

    public StringBuilder() {
        this.parts = new List<string>();
        this.totalLen = 0;
    }

    public StringBuilder Append(string s) {
        this.parts.Add(s);
        this.totalLen = this.totalLen + s.Length();
        return this;
    }

    public StringBuilder AppendLine(string s) {
        this.Append(s);
        this.Append("\n");
        return this;
    }

    public StringBuilder AppendInt(int n) {
        this.Append("" + n);
        return this;
    }

    public int Length() {
        return this.totalLen;
    }

    public bool IsEmpty() {
        return this.totalLen == 0;
    }

    public void Clear() {
        this.parts = new List<string>();
        this.totalLen = 0;
    }

    // unrequested fix (performance pass, same spirit as the Dictionary
    // rewrite): this used to do `result = result + this.parts[i];` in
    // a straight loop — EXACTLY the O(n^2) pattern this class's own
    // header comment says it exists to avoid ("each '+' on a plain
    // String builds a brand-new combined string, so a loop of N
    // appends done that way copies O(n) bytes on average N times =
    // O(n^2) total"). append() itself was always fine (just a List
    // insertion, O(1) amortized) — the bug was entirely in this single
    // final join. Fixed with a pairwise (tournament-style) merge:
    // repeatedly combine ADJACENT pairs into a new, half-as-long list
    // of larger strings until one remains, rather than growing one
    // string by successive small increments. Each merge "round" copies
    // every byte exactly once (O(totalLen) per round), and there are
    // O(log n) rounds (n = number of appended parts), so total work is
    // O(totalLen * log n) instead of O(totalLen * n) — the same
    // asymptotic improvement a real mutable char-buffer StringBuilder
    // gets from amortized doubling, achieved here without needing one
    // (this language has no native mutable string buffer to build on).
    public override string ToString() {
        List<string> current = this.parts;
        while (current.Size() > 1) {
            List<string> next = new List<string>();
            int i = 0;
            int n = current.Size();
            while (i < n) {
                if (i + 1 < n) next.Add(current[i] + current[i + 1]);
                else next.Add(current[i]); // odd one out this round, carried forward unmerged
                i = i + 2;
            }
            current = next;
        }
        if (current.Size() == 0) return "";
        return current[0];
    }
}
