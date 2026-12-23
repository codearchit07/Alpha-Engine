package lang;

// lang.Random — Java's java.util.Random / C#'s System.Random /
// Python's random module, minus any actual OS-level entropy source:
// GScript has no native RNG primitive exposed anywhere (no
// interpreter/VM change was needed for this file at all), so this is
// a pure-GScript xorshift32 generator — small, fast, and "random
// enough" for games/simulations/tests, but NOT cryptographically
// secure and NOT suitable for anything security-sensitive (same
// caveat java.util.Random itself carries, and Python's random module
// states explicitly: "not suitable for security purposes").
//
// Default-constructed instances seed from System::timeMilli() (already
// existing — see gs_reginterp.h) XORed with a small instance counter,
// so two Random objects created back-to-back in the same millisecond
// don't produce identical sequences purely by construction-time
// collision; an explicit seed can also be passed for reproducible
// sequences (useful for tests).
//
// Usage:
//     import lang;
//
//     Random rng = new Random();
//     int n = rng.nextInt(100);       // [0, 100)
//     double d = rng.nextDouble();    // [0.0, 1.0)
//     bool b = rng.nextBool();
public class Random {
    private int state;
    private static int instanceCounter = 0;

    public Random() {
        long t = System::TimeMilli();
        Random.instanceCounter = Random.instanceCounter + 1;
        int seed = (int)(t ^ (long)Random.instanceCounter);
        if (seed == 0) seed = 88675123; // xorshift can't recover from a zero state
        this.state = seed;
    }

    public Random(int seed) {
        if (seed == 0) seed = 88675123;
        this.state = seed;
    }

    // xorshift32 — George Marsaglia's algorithm; a full period over
    // all 2^32-1 nonzero states, and cheap enough to call per random
    // value needed without worrying about cost.
    private int NextRaw() {
        int x = this.state;
        x = x ^ (x << 13);
        x = x ^ (x >> 17);
        x = x ^ (x << 5);
        this.state = x;
        return x;
    }

    // nextInt() — any int (including negative).
    public int NextInt() {
        return this.NextRaw();
    }

    // nextInt(bound) — uniform in [0, bound), matching java.util.
    // Random.nextInt(bound) exactly (throws-on-negative is skipped
    // here — a non-positive bound just returns 0, since this project
    // doesn't have this method throw and silently returning 0 is
    // safer than a divide-by-zero/undefined modulo).
    public int NextInt(int bound) {
        if (bound <= 0) return 0;
        int r = this.NextRaw();
        if (r < 0) r = -r;
        return r % bound;
    }

    // nextIntRange(lo, hi) — uniform in [lo, hi) (C#'s Random.Next(min,max)).
    public int NextIntRange(int lo, int hi) {
        if (hi <= lo) return lo;
        return lo + this.NextInt(hi - lo);
    }

    // nextDouble() — uniform in [0.0, 1.0), same range convention as
    // java.util.Random.nextDouble()/Python's random.random().
    public double NextDouble() {
        int r = this.NextRaw();
        if (r < 0) r = -r;
        return (double)r / 2147483648.0; // 2^31, since r's sign was just cleared
    }

    public bool NextBool() {
        return (this.NextRaw() & 1) == 1;
    }

    // Fisher-Yates in-place shuffle — Java's Collections.shuffle /
    // Python's random.shuffle, for a plain int[] (see
    // module/lang/Arrays.gs's own doc comment for why this is
    // int[]-specific rather than generic: no generics over primitive
    // array element types in this language).
    public void ShuffleInts(int[] arr) {
        int i = arr.Length - 1;
        while (i > 0) {
            int j = this.NextInt(i + 1);
            int tmp = arr[i];
            arr[i] = arr[j];
            arr[j] = tmp;
            i = i - 1;
        }
    }
}
