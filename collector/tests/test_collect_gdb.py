"""Tests the GDB collector on the programs in tests/programs and a few small ones.

Run from the repo root (needs gcc, g++ and gdb):
    python3 collector/tests/test_collect_gdb.py
"""
import json
import os
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
COLLECTOR = REPO / "collector" / "fixit_collect_gdb.py"
PROGRAMS = REPO / "tests" / "programs"

# The same compilers as in client/src/compile.cpp.
C_COMPILER, CPP_COMPILER = ("clang", "clang++") if sys.platform == "darwin" else ("gcc", "g++")

# The warning when there is nothing to show. It is the same in the LLDB collector.
NO_FRAMES = ("No frames are listed: the call stack could not be read, or it has none of the "
             "user's code.")


def read_info(path):
    """Reads the "key: value" lines of an _info.txt file."""
    lines = path.read_text(encoding="utf-8").splitlines()
    return dict(line.split(": ", 1) for line in lines if ": " in line)


def build(source, program, debug_info=True, optimize="-O0"):
    compiler = [C_COMPILER] if source.suffix == ".c" else [CPP_COMPILER, "-std=c++17"]
    flags = [optimize, "-fno-omit-frame-pointer", "-w"] + (["-g"] if debug_info else [])
    subprocess.run(compiler + flags + [str(source), "-o", str(program)], check=True)


def collect(program, folder, text="", timeout=60, collector=COLLECTOR):
    """Runs the collector. Returns (report or None, what was printed)."""
    report = Path(folder) / "report.json"
    # The same GDB settings as client/src/run.cpp.
    command = ["gdb", "-batch", "-nx", "-ex", "set debuginfod enabled off",
               "-ex", "set startup-with-shell off", "-x", str(collector), str(program)]
    try:
        done = subprocess.run(command, input=text.encode(), stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, timeout=timeout,
                              env={**os.environ, "FIXIT_OUT": str(report)})
        output = done.stdout.decode(errors="replace")
    except subprocess.TimeoutExpired:
        output = "timeout"
    return (json.loads(report.read_text()) if report.exists() else None), output


def collect_code(code, suffix=".c", debug_info=True, optimize="-O0", timeout=60):
    """Builds a small program from text and runs the collector on it."""
    with tempfile.TemporaryDirectory() as folder:
        source = Path(folder) / ("small" + suffix)
        source.write_text(code)
        build(source, Path(folder) / "small", debug_info, optimize)
        return collect(Path(folder) / "small", folder, timeout=timeout)


def functions(report):
    return [frame["function"] for frame in report["frames"]]


def places(report):
    """Returns the frames without their variables."""
    return [{key: frame[key] for key in ("function", "file", "line")}
            for frame in report["frames"]]


def all_texts(report):
    """Returns the text of every variable in the report."""
    return [text for frame in report["frames"] for text in frame["locals"].values()]


def is_cut_off(report):
    return any(text.startswith("Stack trace truncated") for text in report["warnings"])


def marked_line(report):
    """Returns the crash line from source_context, without its number."""
    marked = [line for line in report["source_context"].split("\n") if line.startswith(">")]
    return marked[0].split(": ", 1)[1] if len(marked) == 1 else None


def source_line(path, number):
    return path.read_text(encoding="utf-8").split("\n")[number - 1].rstrip()


def check_program(info):
    """Runs one program from tests/programs. Returns "" if the report is right."""
    source = PROGRAMS / (info["name"] + "_buggy." + info["language"])
    text = "" if info["input"] == "none" else info["input"] + "\n"
    hangs = info["category"] == "hang"
    with tempfile.TemporaryDirectory() as folder:
        build(source, Path(folder) / "program")
        report, output = collect(Path(folder) / "program", folder, text, 3 if hangs else 60)

    if hangs:
        right = report is None and output == "timeout"
    elif info["category"] == "no_crash":
        right = report == {"signal": None, "exit_code": 0}
    else:
        frames = (report or {}).get("frames") or [{}]
        frame = frames[0]
        right = (report is not None
                 and report["signal"] in info["expected_signal"].split(" or ")
                 and frame.get("file") == source.name
                 and str(frame.get("line")) in info["crash_line"].split(" or ")
                 and report["crash_frame"] == frame
                 and marked_line(report) == source_line(source, frame["line"])
                 and all(isinstance(text, str) for text in all_texts(report))
                 # Every call stack ends in main, unless it was cut off.
                 and (frames[-1]["function"] == "main") != is_cut_off(report))
    return "" if right else "%s: %s\n%s" % (info["name"], report, output)


class CollectorTest(unittest.TestCase):
    def test_all_programs(self):
        infos = [read_info(path) for path in sorted(PROGRAMS.glob("*_info.txt"))]
        infos = [info for info in infos if info["category"] != "compile_error"]
        self.assertTrue(infos, "the test programs are found")
        with ThreadPoolExecutor(os.cpu_count()) as pool:
            problems = [problem for problem in pool.map(check_program, infos) if problem]
        self.assertEqual(problems, [])
        print("Checked %d programs" % len(infos))

    def test_full_report(self):
        report, _ = collect_code("int main(void) {\n  int *p = 0;\n  *p = 1;\n}\n")
        frame = {"function": "main", "file": "small.c", "line": 3,
                 "locals": {"p": "0x0 (NULL)"}}
        self.assertEqual(report, {
            "signal": "SIGSEGV",
            "raw_signal": 11,
            "description": "Segmentation fault",
            "debugger": "gdb",
            "crash_frame": frame,
            "frames": [frame],
            "warnings": ["Pointer 'p' is NULL in function 'main'."],
            "source_context": "  1: int main(void) {\n  2:   int *p = 0;\n"
                              "> 3:   *p = 1;\n  4: }",
        })

    def test_source_lines_in_a_long_file(self):
        # The crash is on line 12, so lines 7 to 17 are shown and the numbers line up.
        report, _ = collect_code("\n" * 10 + "int main(void) {\n  *(volatile int *)0 = 1;\n" +
                                 "  // after\n" * 10 + "}\n")
        lines = report["source_context"].split("\n")
        self.assertEqual(len(lines), 11)
        self.assertEqual(lines[0], "   7: ")
        self.assertEqual(lines[5], "> 12:   *(volatile int *)0 = 1;")
        self.assertEqual(lines[10], "  17:   // after")

    def test_source_lines_are_from_the_users_code(self):
        # The crash is inside strlen, but the line that called it is shown.
        report, _ = collect_code("#include <string.h>\nint main(int count, char **words) {\n"
                                 "  return strlen(words[count]);\n}\n")
        self.assertEqual(marked_line(report), "  return strlen(words[count]);")

    def test_strange_source_lines(self):
        # A very long line, and a byte that is not valid UTF-8.
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "small.c"
            source.write_bytes(b"int main(void) { // caf\xe9\n  *(volatile int *)0 = 1; //" +
                               b"x" * 1000 + b"\n}\n")
            build(source, Path(folder) / "small")
            report, _ = collect(Path(folder) / "small", folder)
        self.assertIn("// caf\ufffd\n", report["source_context"])
        self.assertTrue(marked_line(report).endswith("x... (cut)"))
        self.assertLess(len(marked_line(report)), 220)

    def test_source_file_is_shorter_now(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "small.c"
            source.write_text("int main(void) {\n  *(volatile int *)0 = 1;\n}\n")
            build(source, Path(folder) / "small")
            source.write_text("// empty\n")
            report, _ = collect(Path(folder) / "small", folder)
        self.assertEqual(report["crash_frame"]["line"], 2)
        self.assertNotIn("source_context", report)

    def test_call_chain(self):
        report, _ = collect_code("void third(int *p) { *p = 1; }\n"
                                 "void second(void) { third(0); }\n"
                                 "void first(void) { second(); }\n"
                                 "int main(void) { first(); }\n")
        self.assertEqual(places(report), [
            {"function": "third", "file": "small.c", "line": 1},
            {"function": "second", "file": "small.c", "line": 2},
            {"function": "first", "file": "small.c", "line": 3},
            {"function": "main", "file": "small.c", "line": 4},
        ])
        self.assertFalse(is_cut_off(report))

    def test_library_frames_are_left_out(self):
        # qsort is in libc, between two of the user's functions.
        report, _ = collect_code("#include <stdlib.h>\n"
                                 "int compare(const void *a, const void *b) {\n"
                                 "  (void)a; (void)b; abort();\n}\n"
                                 "int main(void) {\n  int n[2] = {2, 1};\n"
                                 "  qsort(n, 2, sizeof(int), compare);\n}\n")
        self.assertEqual(places(report), [
            {"function": "compare", "file": "small.c", "line": 3},
            {"function": "main", "file": "small.c", "line": 7},
        ])

    def test_sigtrap(self):
        report, _ = collect_code("#include <signal.h>\n"
                                 "void check(void) { raise(SIGTRAP); }\n"
                                 "int main(void) {\n  check();\n}\n")
        self.assertEqual((report["signal"], report["raw_signal"]), ("SIGTRAP", 5))
        self.assertEqual(places(report)[0], {"function": "check", "file": "small.c", "line": 2})
        self.assertEqual(functions(report), ["check", "main"])

    def test_endless_recursion_is_cut_off(self):
        report, _ = collect_code("int f(int n) { return n + f(n + 1); }\n"
                                 "int main(void) { return f(0); }\n")
        self.assertEqual(functions(report), ["f"] * 30)
        self.assertEqual(report["crash_frame"], report["frames"][0])
        self.assertEqual(report["warnings"], [
            "Stack trace truncated: only the 30 frames closest to the crash are listed."])

    def test_frame_limit_is_exact(self):
        # f(n) calls itself n times, so there are n + 2 frames with main.
        code = ("int f(int n) { return n == 0 ? *(volatile int *)0 : f(n - 1); }\n"
                "int main(void) { return f(%d); }\n")
        fits, _ = collect_code(code % 28)
        self.assertEqual((len(fits["frames"]), fits["warnings"]), (30, []))
        too_many, _ = collect_code(code % 29)
        self.assertEqual((len(too_many["frames"]), len(too_many["warnings"])), (30, 1))

    def test_function_without_a_name(self):
        # Calling a NULL function pointer crashes at address 0, where there is no function.
        report, _ = collect_code("int main(void) {\n  void (*f)(void) = 0;\n  f();\n}\n")
        self.assertEqual(places(report), [{"function": "main", "file": "small.c", "line": 3}])

    def test_simple_variables(self):
        report, _ = collect_code("void inspect(int count, double temperature) {\n"
                                 "  char letter = 'x';\n  char name[6] = \"Fixit\";\n"
                                 "  int numbers[3] = {1, 2, 3};\n  static int calls = 9;\n"
                                 "  *(volatile int *)0 = count + letter + calls;\n}\n"
                                 "int main(void) {\n  int start = 10;\n"
                                 "  inspect(start, 36.5);\n}\n")
        self.assertEqual(report["crash_frame"]["locals"], {
            "count": "10",
            "temperature": "36.5",
            "letter": "120 'x'",
            "name": '"Fixit"',
            "numbers": "{1, 2, 3}",
            "calls": "9",
        })
        self.assertEqual(report["frames"][1]["locals"], {"start": "10"})

    def test_pointers_and_structs(self):
        report, _ = collect_code("struct node { int value; struct node *next; };\n"
                                 "struct hidden;\n"
                                 "int main(void) {\n  struct node last = {3, 0};\n"
                                 "  struct node *good = &last;\n"
                                 "  struct node *bad = (struct node *)16;\n"
                                 "  const char *text = \"hi\";\n  void *any = &last;\n"
                                 "  struct hidden *unknown = any;\n"
                                 "  int (*function)(void) = main;\n"
                                 "  return bad->value;\n}\n")
        values = report["crash_frame"]["locals"]
        self.assertEqual(values["last"], "{value = 3, next = 0x0}")
        self.assertRegex(values["good"], r"^0x[0-9a-f]+ -> \{value = 3, next = 0x0\}$")
        self.assertEqual(values["bad"], "0x10 (cannot be read)")
        self.assertRegex(values["text"], r'^0x[0-9a-f]+ "hi"$')
        self.assertRegex(values["any"], r"^0x[0-9a-f]+$")
        self.assertRegex(values["unknown"], r"^0x[0-9a-f]+$")
        self.assertRegex(values["function"], r"^0x[0-9a-f]+ <main>$")

    def test_cpp_variables(self):
        report, _ = collect_code("#include <string>\n#include <vector>\n"
                                 "void show(int &number, const std::string &word) {\n"
                                 "  std::vector<int> list = {4, 5};\n"
                                 "  *(volatile int *)0 = number + word.size() + list[0];\n}\n"
                                 "int main() {\n  int n = 7;\n  show(n, \"hello\");\n}\n", ".cpp")
        values = report["crash_frame"]["locals"]
        self.assertEqual((values["number"], values["word"]), ("7", '"hello"'))
        self.assertIn("{4, 5}", values["list"])

    def test_inner_variable_hides_outer_one(self):
        report, _ = collect_code("int main(void) {\n  int x = 1;\n  {\n    int x = 2;\n"
                                 "    *(volatile int *)0 = x;\n  }\n  return x;\n}\n")
        self.assertEqual(report["crash_frame"]["locals"], {"x": "2"})

    def test_variables_that_are_not_set_yet(self):
        report, _ = collect_code("int main(void) {\n  int zero = 0;\n"
                                 "  int now = 10 / zero;\n  int later = 5;\n"
                                 "  return now + later;\n}\n")
        values = report["crash_frame"]["locals"]
        self.assertEqual((values["zero"], values["later"]), ("0", "<not set yet>"))
        self.assertTrue(values["now"].endswith(" (maybe not set yet)"), values["now"])

    def test_one_unreadable_variable(self):
        # The reference points at address 16, but the other variable must still be there.
        report, _ = collect_code("int main() {\n  int ok = 1;\n  int &broken = *(int *)16;\n"
                                 "  return ok + broken;\n}\n", ".cpp")
        self.assertEqual(report["crash_frame"]["locals"], {"ok": "1", "broken": "<unavailable>"})

    def test_optimized_out_variable(self):
        report, _ = collect_code("#include <stdlib.h>\nint main(void) {\n"
                                 "  int gone = rand();\n  srand(1);\n"
                                 "  __builtin_trap();\n  return gone;\n}\n", optimize="-O2")
        self.assertEqual(report["crash_frame"]["locals"]["gone"], "<optimized out>")

    def test_long_values_and_many_variables_are_cut(self):
        many = "".join("  int v%d = %d;\n" % (i, i) for i in range(40))
        report, _ = collect_code("int main(void) {\n  int big[1000];\n"
                                 "  for (int i = 0; i < 1000; i++) big[i] = i;\n" + many +
                                 "  *(volatile int *)0 = big[0];\n}\n")
        values = report["crash_frame"]["locals"]
        self.assertTrue(values["big"].startswith("{0, 1, 2,"))
        self.assertTrue(values["big"].endswith("... (cut)"))
        self.assertLess(len(values["big"]), 220)
        self.assertEqual(len(values), 30)
        self.assertEqual(report["warnings"], ["At most 30 variables are listed for main()."])

    def test_huge_containers_are_fast(self):
        # If GDB reads too much of the cube, this takes over a minute. fixit stops waiting after
        # 10 seconds, and then says "time limit" instead of showing the crash.
        report, output = collect_code("#include <vector>\nusing namespace std;\n"
                                      "int main() {\n"
                                      "  vector<vector<vector<int>>> cube(\n"
                                      "      100, vector<vector<int>>(100, vector<int>(100, 7)));\n"
                                      "  int *p = nullptr;\n"
                                      "  return *p;\n}\n", ".cpp", timeout=20)
        self.assertIsNotNone(report, output)
        text = report["crash_frame"]["locals"]["cube"]
        self.assertIn("{7, 7, 7,", text)
        self.assertTrue(text.endswith("... (cut)"), text)

    def test_null_pointer_warnings(self):
        # The NULL pointers are found by their type, so the zero and the good pointer in each
        # function give no warning. "count" and "text" are typedefs, to hide their types.
        report, _ = collect_code("typedef long count;\ntypedef char *text;\n"
                                 "void process(text buffer, int *good, count zero) {\n"
                                 "  text copy = buffer;\n  buffer[0] = 'x';\n}\n"
                                 "int main(void) {\n  int number = 0;\n"
                                 "  int *fine = &number;\n  void (*callback)(void) = 0;\n"
                                 "  process(0, fine, 0);\n}\n")
        self.assertEqual(report["warnings"], [
            "Argument 'buffer' is NULL in function 'process'.",
            "Pointer 'copy' is NULL in function 'process'.",
            "Pointer 'callback' is NULL in function 'main'.",
        ])

    def test_null_warnings_do_not_blame_the_pointer(self):
        # The crash is a division by zero, so the NULL pointer has nothing to do with it.
        report, _ = collect_code("int main(void) {\n  int *unused = 0;\n  int zero = 0;\n"
                                 "  return 10 / zero;\n}\n")
        self.assertEqual(report["signal"], "SIGFPE")
        self.assertEqual(report["warnings"], ["Pointer 'unused' is NULL in function 'main'."])

    def test_no_warning_without_null_pointers(self):
        report, _ = collect_code("int main(void) {\n  int number = 0;\n"
                                 "  int *good = &number;\n  __builtin_trap();\n"
                                 "  return *good;\n}\n")
        self.assertEqual(report["warnings"], [])

    def test_no_warning_for_pointers_that_may_not_be_set(self):
        # f crashes before "now" gets its value, and "later" is further down.
        report, _ = collect_code("int *f(void) { __builtin_trap(); }\n"
                                 "int main(void) {\n  int *now = f();\n"
                                 "  int *later = 0;\n  return now == later;\n}\n")
        self.assertEqual(functions(report), ["f", "main"])
        self.assertEqual(report["warnings"], [])

    def test_unreadable_pointer_gives_no_warning(self):
        report, _ = collect_code("int main() {\n  int *empty = nullptr;\n"
                                 "  int *&same = empty;\n  int *&broken = *(int **)16;\n"
                                 "  return *broken + *same;\n}\n", ".cpp")
        self.assertEqual(report["crash_frame"]["locals"]["broken"], "<unavailable>")
        self.assertEqual(report["warnings"], ["Pointer 'empty' is NULL in function 'main'.",
                                              "Pointer 'same' is NULL in function 'main'."])

    def test_same_null_warning_is_given_once(self):
        # f is in the call stack 30 times, always with the same NULL argument.
        report, _ = collect_code("int f(int *p, int n) { return n + f(p, n + 1); }\n"
                                 "int main(void) { return f(0, 0); }\n")
        self.assertEqual(len(report["warnings"]), 2)
        self.assertTrue(is_cut_off(report))
        self.assertEqual(report["warnings"][1], "Argument 'p' is NULL in function 'f'.")

    def test_many_null_pointers(self):
        many = "".join("  int *p%d = 0;\n" % i for i in range(20))
        report, _ = collect_code("int main(void) {\n" + many + "  __builtin_trap();\n}\n")
        self.assertEqual(len(report["warnings"]), 11)
        self.assertEqual(report["warnings"][-1],
                         "More pointers are NULL. Only the first 10 are listed.")

    def test_report_is_written_if_null_warnings_fail(self):
        # Runs a copy of the collector in which null_warnings() always fails.
        start = "def null_warnings(null_pointers):\n"
        script = COLLECTOR.read_text(encoding="utf-8")
        self.assertIn(start, script)
        with tempfile.TemporaryDirectory() as folder:
            broken = Path(folder) / "broken.py"
            broken.write_text(script.replace(start, start + "    raise ValueError('test')\n"))
            source = Path(folder) / "small.c"
            source.write_text("int main(void) {\n  int *p = 0;\n  *p = 1;\n}\n")
            build(source, Path(folder) / "small")
            report, output = collect(Path(folder) / "small", folder, collector=broken)
        self.assertIn("could not make the NULL warnings: test", output)
        self.assertEqual(report["crash_frame"]["locals"], {"p": "0x0 (NULL)"})
        self.assertEqual(report["warnings"], [])

    def test_exit_code(self):
        report, _ = collect_code("int main(void) { return 7; }\n")
        self.assertEqual(report, {"signal": None, "exit_code": 7})

    def test_crash_inside_cpp_header(self):
        report, _ = collect_code("#include <vector>\nint main() {\n"
                                 "  std::vector<int> *v = nullptr;\n"
                                 "  return v->size();\n}\n", ".cpp")
        self.assertEqual(places(report), [{"function": "main", "file": "small.cpp", "line": 4}])

    def test_no_debug_info(self):
        report, _ = collect_code("int main(void) { int *p = 0; *p = 1; }\n", debug_info=False)
        self.assertEqual(report["signal"], "SIGSEGV")
        self.assertEqual(report["crash_frame"], {"function": "main", "file": None, "line": None})
        self.assertEqual(report["frames"], [report["crash_frame"]])
        self.assertNotIn("source_context", report)

    def test_no_names_at_all(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "small.c"
            source.write_text("int main(void) { int *p = 0; *p = 1; }\n")
            build(source, Path(folder) / "small")
            subprocess.run(["strip", str(Path(folder) / "small")], check=True)
            report, _ = collect(Path(folder) / "small", folder)
        self.assertEqual(report["signal"], "SIGSEGV")
        self.assertEqual((report["crash_frame"], report["frames"]), (None, []))
        self.assertEqual(report["warnings"], [NO_FRAMES])

    def test_no_user_code_within_the_step_limit(self):
        # Looking stops after MAX_STEPS frames, before it reaches a frame with a name. The
        # report must not say "only the 0 frames closest to the crash".
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "small.c"
            source.write_text("int f(int n) { return n ? f(n - 1) + 1 : *(volatile int *)0; }\n"
                              "int main(void) { return f(200); }\n")
            build(source, Path(folder) / "small")
            subprocess.run(["strip", str(Path(folder) / "small")], check=True)
            report, _ = collect(Path(folder) / "small", folder)
        self.assertEqual(report["signal"], "SIGSEGV")
        self.assertEqual(report["frames"], [])
        self.assertEqual(report["warnings"], [NO_FRAMES])

    def test_source_file_is_gone(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "gone.c"
            source.write_text("int main(void) { int *p = 0; *p = 1; }\n")
            build(source, Path(folder) / "gone")
            source.unlink()
            report, _ = collect(Path(folder) / "gone", folder)
        self.assertEqual(places(report), [{"function": "main", "file": "gone.c", "line": 1}])
        self.assertNotIn("source_context", report)

    def test_handled_signal_is_not_a_crash(self):
        report, _ = collect_code("#include <signal.h>\nvoid h(int s) { (void)s; }\n"
                                 "int main(void) { signal(SIGUSR1, h); raise(SIGUSR1); }\n")
        self.assertEqual(report, {"signal": None, "exit_code": 0})

    def test_ended_by_other_signal(self):
        report, _ = collect_code("#include <signal.h>\nint main(void) { raise(SIGALRM); }\n")
        self.assertEqual((report["signal"], report["raw_signal"]), ("SIGALRM", 14))
        self.assertIsNone(report["crash_frame"])
        self.assertEqual(report["frames"], [])
        self.assertEqual(report["warnings"], [])  # it did not crash, so no frames is normal

    def test_program_does_not_see_report_path(self):
        report, _ = collect_code('#include <stdlib.h>\n'
                                 'int main(void) { return getenv("FIXIT_OUT") != NULL; }\n')
        self.assertEqual(report, {"signal": None, "exit_code": 0})

    def test_not_a_program(self):
        with tempfile.TemporaryDirectory() as folder:
            broken = Path(folder) / "broken"
            broken.write_text("not a program\n")
            old_report = Path(folder) / "report.json"
            old_report.write_text("{}")
            report, output = collect(broken, folder)
        self.assertIsNone(report)  # the old report is gone too
        self.assertIn("not in executable format", output)


if __name__ == "__main__":
    unittest.main()
