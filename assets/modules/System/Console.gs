package System;

// System.Console — a thin, real-GScript wrapper class around the
// existing System::println/System::print/System::input builtin
// namespace calls (see gs_reginterp.h — those already do all the real
// stdin/stdout work; this class adds no new interpreter/VM support at
// all), giving them the C#-style `Console.WriteLine`/`Console.
// ReadLine` naming and per-type convenience methods that this
// project's "add more modules, like Java, C#, Python" request asked
// for specifically ("System.Console-style").
//
// Deliberately PascalCase (WriteLine/Write/ReadLine), matching C#'s own
// Console class exactly, rather than this project's usual lowercase
// convention (println/print) — the request was specifically for
// "System.Console-style" naming, and a Console class that didn't
// actually look like C#'s Console would defeat the point. String/
// Object's own APIs (see those files) keep the project's existing
// lowercase convention; this is a deliberate, scoped exception for a
// class whose entire reason to exist is matching a specific external
// convention by name.
//
// unrequested design note: GScript resolves method overloads by
// ARITY ONLY, not by parameter type (see gs_sema.h's "Duplicate
// method" check) — so a C#-style `WriteLine(int)`/`WriteLine(double)`/
// `WriteLine(bool)` family of same-arity overloads is not actually
// possible here, unlike real C#. `WriteLine(String)`/`Write(String)`
// are the primary, idiomatically-named single overload of each
// (matching this project's existing "" + x string-coercion
// convention used everywhere else for turning any value into
// something printable); the distinctly-named WriteLineInt/
// WriteLineDouble/etc. below are the adaptation for anyone who wants
// to pass a primitive directly without writing "" + x themselves.
//
// Usage:
//     import System;
//
//     Console.WriteLine("Hello");
//     Console.WriteLineInt(42);
//     Console.Write("Enter name: ");
//     String name = Console.ReadLine();
//     int age = Console.ReadInt();
public static class Console {

    // ── Output ──────────────────────────────────────────────────────

    public static void WriteLine() {
        System::Println("");
    }
    public static void WriteLine(String s) {
        System::Println(s);
    }
    public static void WriteLineInt(int i) {
        System::Println("" + i);
    }
    public static void WriteLineLong(long l) {
        System::Println("" + l);
    }
    public static void WriteLineDouble(double d) {
        System::Println("" + d);
    }
    public static void WriteLineBool(bool b) {
        System::Println("" + b);
    }
    public static void WriteLineChar(char c) {
        System::Println("" + c);
    }

    public static void Write(String s) {
        System::Print(s);
    }
    public static void WriteInt(int i) {
        System::Print("" + i);
    }
    public static void WriteLong(long l) {
        System::Print("" + l);
    }
    public static void WriteDouble(double d) {
        System::Print("" + d);
    }
    public static void WriteBool(bool b) {
        System::Print("" + b);
    }
    public static void WriteChar(char c) {
        System::Print("" + c);
    }

    // ── Input ───────────────────────────────────────────────────────
    // Matches System::input's own existing prompt/no-prompt shape (see
    // gs_reginterp.h) — ReadLine's prompt overload prints WITHOUT a
    // trailing newline, same reasoning as System::input's own doc
    // comment: a prompt like "Name: " should leave the cursor right
    // after it, not on a line of its own.

    public static String ReadLine() {
        return System::Input();
    }
    public static String ReadLine(String prompt) {
        return System::Input(prompt);
    }

    // Parsed-input convenience wrappers (Java's Scanner.nextInt()/
    // nextDouble(), C#'s int.Parse(Console.ReadLine()) collapsed into
    // one call) — thin wrappers over the built-in String ToInt/ToDouble/ToLong methods.
    public static int ReadInt() {
        return System::Input().ToInt();
    }
    public static int ReadInt(String prompt) {
        return System::Input(prompt).ToInt();
    }
    public static double ReadDouble() {
        return System::Input().ToDouble();
    }
    public static double ReadDouble(String prompt) {
        return System::Input(prompt).ToDouble();
    }
    public static long ReadLong() {
        return System::Input().ToLong();
    }
    public static long ReadLong(String prompt) {
        return System::Input(prompt).ToLong();
    }
}
