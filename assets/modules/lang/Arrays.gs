package lang;

// lang.Arrays — Java's java.util.Arrays / C#'s System.Array static
// helper class, for GScript's plain built-in arrays (int[], double[],
// String[], ...). Per-primitive-type methods rather than one generic
// method per operation — same reason Java's OWN Arrays class does this
// (Arrays.sort(int[]) and Arrays.sort(double[]) are genuinely separate
// overloads there too, since Java has no generics over primitives
// either), made stricter here by GScript's arity-only overload
// resolution: sortInts(int[])/sortDoubles(double[]) have the SAME
// arity (1), so they could never coexist as same-name overloads at
// all (see module/System/Console.gs's own doc comment for the same
// constraint) — hence the distinct Ints/Doubles/Strings suffixes on
// every method here.
//
// Covers int[]/double[]/String[] (this project's three most commonly
// used array element types); not exhaustively duplicated across every
// possible primitive type (long[]/bool[]/char[]/byte[]) to keep this
// file a reasonable size — extend by copying whichever method's
// pattern you need for another element type.
//
// sortInts/sortDoubles/sortStrings are quicksort (median-of-three
// pivot, insertion-sort fallback below 16 elements, recurse-into-
// smaller-side to bound stack depth at O(log n)) — O(n log n) average
// AND resistant to quicksort's classic O(n^2) worst case on already-
// sorted input, upgraded from a plain O(n^2) insertion sort as part of
// a project-wide performance pass (see lang/Dictionary.gs's own header
// comment for the original, larger fix that started it).
public static class Arrays {

    // ── int[] ─────────────────────────────────────────────────────────

    // sortInts — was an O(n^2) insertion sort; upgraded to quicksort
    // (median-of-three pivot, to avoid quicksort's own classic O(n^2)
    // worst case on already-sorted/reverse-sorted input — the single
    // most common real-world input shape an insertion-sort-shaped
    // "first element as pivot" quicksort would silently degrade on)
    // with an insertion-sort fallback for small partitions (<16
    // elements, where insertion sort's low constant overhead beats
    // quicksort's recursion/partition overhead — the standard
    // "introsort-lite" hybrid real standard libraries use). O(n log n)
    // average AND worst-case-resistant, instead of unconditionally
    // O(n^2).
    public static void SortInts(int[] arr) {
        Arrays.QuicksortInts(arr, 0, arr.Length - 1);
    }
    private static void QuicksortInts(int[] arr, int lo, int hi) {
        while (lo < hi) {
            if (hi - lo < 16) {
                Arrays.InsertionSortIntsRange(arr, lo, hi);
                return;
            }
            int p = Arrays.PartitionInts(arr, lo, hi);
            // Recurse into the SMALLER side, loop into the larger one —
            // bounds the recursion depth to O(log n) even in adversarial
            // cases, instead of risking O(n) stack depth.
            if (p - lo < hi - p) {
                Arrays.QuicksortInts(arr, lo, p - 1);
                lo = p + 1;
            } else {
                Arrays.QuicksortInts(arr, p + 1, hi);
                hi = p - 1;
            }
        }
    }
    private static int PartitionInts(int[] arr, int lo, int hi) {
        int mid = lo + (hi - lo) / 2;
        // median-of-three: sort arr[lo], arr[mid], arr[hi] into place,
        // then use arr[mid] (now the median of the three) as the pivot
        // — swapped to `hi` so the partition loop below can use the
        // same "pivot lives at hi" scheme regardless of which of the
        // three positions it started at.
        if (arr[mid] < arr[lo]) { int t = arr[mid]; arr[mid] = arr[lo]; arr[lo] = t; }
        if (arr[hi] < arr[lo]) { int t = arr[hi]; arr[hi] = arr[lo]; arr[lo] = t; }
        if (arr[hi] < arr[mid]) { int t = arr[hi]; arr[hi] = arr[mid]; arr[mid] = t; }
        int pivot = arr[mid];
        int tmp = arr[mid]; arr[mid] = arr[hi]; arr[hi] = tmp;
        int i = lo;
        int j = lo;
        while (j < hi) {
            if (arr[j] < pivot) {
                int t2 = arr[i]; arr[i] = arr[j]; arr[j] = t2;
                i = i + 1;
            }
            j = j + 1;
        }
        int t3 = arr[i]; arr[i] = arr[hi]; arr[hi] = t3;
        return i;
    }
    private static void InsertionSortIntsRange(int[] arr, int lo, int hi) {
        int i = lo + 1;
        while (i <= hi) {
            int key = arr[i];
            int j = i - 1;
            while (j >= lo && arr[j] > key) {
                arr[j + 1] = arr[j];
                j = j - 1;
            }
            arr[j + 1] = key;
            i = i + 1;
        }
    }

    public static int BinarySearchInts(int[] arr, int key) {
        int lo = 0;
        int hi = arr.Length - 1;
        while (lo <= hi) {
            int mid = (lo + hi) / 2;
            if (arr[mid] == key) return mid;
            if (arr[mid] < key) lo = mid + 1; else hi = mid - 1;
        }
        return -1;
    }

    public static void FillInts(int[] arr, int value) {
        int i = 0;
        while (i < arr.Length) { arr[i] = value; i = i + 1; }
    }

    public static int[] CopyOfInts(int[] arr, int newLength) {
        int[] out = new int[newLength];
        int i = 0;
        int n = arr.Length < newLength ? arr.Length : newLength;
        while (i < n) { out[i] = arr[i]; i = i + 1; }
        return out;
    }

    public static bool EqualsInts(int[] a, int[] b) {
        if (a.Length != b.Length) return false;
        int i = 0;
        while (i < a.Length) { if (a[i] != b[i]) return false; i = i + 1; }
        return true;
    }

    public static void ReverseInts(int[] arr) {
        int lo = 0;
        int hi = arr.Length - 1;
        while (lo < hi) {
            int tmp = arr[lo];
            arr[lo] = arr[hi];
            arr[hi] = tmp;
            lo = lo + 1;
            hi = hi - 1;
        }
    }

    public static int MaxInts(int[] arr) {
        int m = arr[0];
        int i = 1;
        while (i < arr.Length) { if (arr[i] > m) m = arr[i]; i = i + 1; }
        return m;
    }

    public static int MinInts(int[] arr) {
        int m = arr[0];
        int i = 1;
        while (i < arr.Length) { if (arr[i] < m) m = arr[i]; i = i + 1; }
        return m;
    }

    public static int SumInts(int[] arr) {
        int s = 0;
        int i = 0;
        while (i < arr.Length) { s = s + arr[i]; i = i + 1; }
        return s;
    }

    public static String ToStringInts(int[] arr) {
        String result = "[";
        int i = 0;
        while (i < arr.Length) {
            if (i > 0) result = result + ", ";
            result = result + arr[i];
            i = i + 1;
        }
        return result + "]";
    }

    // ── double[] ──────────────────────────────────────────────────────

    public static void SortDoubles(double[] arr) {
        Arrays.QuicksortDoubles(arr, 0, arr.Length - 1);
    }
    private static void QuicksortDoubles(double[] arr, int lo, int hi) {
        while (lo < hi) {
            if (hi - lo < 16) {
                Arrays.InsertionSortDoublesRange(arr, lo, hi);
                return;
            }
            int p = Arrays.PartitionDoubles(arr, lo, hi);
            if (p - lo < hi - p) {
                Arrays.QuicksortDoubles(arr, lo, p - 1);
                lo = p + 1;
            } else {
                Arrays.QuicksortDoubles(arr, p + 1, hi);
                hi = p - 1;
            }
        }
    }
    private static int PartitionDoubles(double[] arr, int lo, int hi) {
        int mid = lo + (hi - lo) / 2;
        if (arr[mid] < arr[lo]) { double t = arr[mid]; arr[mid] = arr[lo]; arr[lo] = t; }
        if (arr[hi] < arr[lo]) { double t = arr[hi]; arr[hi] = arr[lo]; arr[lo] = t; }
        if (arr[hi] < arr[mid]) { double t = arr[hi]; arr[hi] = arr[mid]; arr[mid] = t; }
        double pivot = arr[mid];
        double tmp = arr[mid]; arr[mid] = arr[hi]; arr[hi] = tmp;
        int i = lo;
        int j = lo;
        while (j < hi) {
            if (arr[j] < pivot) {
                double t2 = arr[i]; arr[i] = arr[j]; arr[j] = t2;
                i = i + 1;
            }
            j = j + 1;
        }
        double t3 = arr[i]; arr[i] = arr[hi]; arr[hi] = t3;
        return i;
    }
    private static void InsertionSortDoublesRange(double[] arr, int lo, int hi) {
        int i = lo + 1;
        while (i <= hi) {
            double key = arr[i];
            int j = i - 1;
            while (j >= lo && arr[j] > key) {
                arr[j + 1] = arr[j];
                j = j - 1;
            }
            arr[j + 1] = key;
            i = i + 1;
        }
    }

    public static void FillDoubles(double[] arr, double value) {
        int i = 0;
        while (i < arr.Length) { arr[i] = value; i = i + 1; }
    }

    public static double[] CopyOfDoubles(double[] arr, int newLength) {
        double[] out = new double[newLength];
        int i = 0;
        int n = arr.Length < newLength ? arr.Length : newLength;
        while (i < n) { out[i] = arr[i]; i = i + 1; }
        return out;
    }

    public static double MaxDoubles(double[] arr) {
        double m = arr[0];
        int i = 1;
        while (i < arr.Length) { if (arr[i] > m) m = arr[i]; i = i + 1; }
        return m;
    }

    public static double MinDoubles(double[] arr) {
        double m = arr[0];
        int i = 1;
        while (i < arr.Length) { if (arr[i] < m) m = arr[i]; i = i + 1; }
        return m;
    }

    public static double SumDoubles(double[] arr) {
        double s = 0.0;
        int i = 0;
        while (i < arr.Length) { s = s + arr[i]; i = i + 1; }
        return s;
    }

    public static String ToStringDoubles(double[] arr) {
        String result = "[";
        int i = 0;
        while (i < arr.Length) {
            if (i > 0) result = result + ", ";
            result = result + arr[i];
            i = i + 1;
        }
        return result + "]";
    }

    // ── String[] ──────────────────────────────────────────────────────

    public static void SortStrings(String[] arr) {
        Arrays.QuicksortStrings(arr, 0, arr.Length - 1);
    }
    private static void QuicksortStrings(String[] arr, int lo, int hi) {
        while (lo < hi) {
            if (hi - lo < 16) {
                Arrays.InsertionSortStringsRange(arr, lo, hi);
                return;
            }
            int p = Arrays.PartitionStrings(arr, lo, hi);
            if (p - lo < hi - p) {
                Arrays.QuicksortStrings(arr, lo, p - 1);
                lo = p + 1;
            } else {
                Arrays.QuicksortStrings(arr, p + 1, hi);
                hi = p - 1;
            }
        }
    }
    private static int PartitionStrings(String[] arr, int lo, int hi) {
        int mid = lo + (hi - lo) / 2;
        if (arr[mid].CompareTo(arr[lo]) < 0) { String t = arr[mid]; arr[mid] = arr[lo]; arr[lo] = t; }
        if (arr[hi].CompareTo(arr[lo]) < 0) { String t = arr[hi]; arr[hi] = arr[lo]; arr[lo] = t; }
        if (arr[hi].CompareTo(arr[mid]) < 0) { String t = arr[hi]; arr[hi] = arr[mid]; arr[mid] = t; }
        String pivot = arr[mid];
        String tmp = arr[mid]; arr[mid] = arr[hi]; arr[hi] = tmp;
        int i = lo;
        int j = lo;
        while (j < hi) {
            if (arr[j].CompareTo(pivot) < 0) {
                String t2 = arr[i]; arr[i] = arr[j]; arr[j] = t2;
                i = i + 1;
            }
            j = j + 1;
        }
        String t3 = arr[i]; arr[i] = arr[hi]; arr[hi] = t3;
        return i;
    }
    private static void InsertionSortStringsRange(String[] arr, int lo, int hi) {
        int i = lo + 1;
        while (i <= hi) {
            String key = arr[i];
            int j = i - 1;
            while (j >= lo && arr[j].CompareTo(key) > 0) {
                arr[j + 1] = arr[j];
                j = j - 1;
            }
            arr[j + 1] = key;
            i = i + 1;
        }
    }

    public static int IndexOfString(String[] arr, String needle) {
        int i = 0;
        while (i < arr.Length) {
            if (arr[i].Equals(needle)) return i;
            i = i + 1;
        }
        return -1;
    }

    public static bool ContainsString(String[] arr, String needle) {
        return Arrays.IndexOfString(arr, needle) >= 0;
    }

    public static String ToStringStrings(String[] arr) {
        String result = "[";
        int i = 0;
        while (i < arr.Length) {
            if (i > 0) result = result + ", ";
            result = result + arr[i];
            i = i + 1;
        }
        return result + "]";
    }
}
