"""Tests the LLDB collector. It works on Linux too, so most of it can be tested without a Mac.

Run from the repo root (needs lldb, and gcc and g++, or clang on a Mac):
    python3 collector/tests/test_collect_lldb.py

If GDB is installed, the reports of the two collectors are also compared.
"""
import json
import os
import platform
import shutil
import subprocess
import sys
import tempfile
import unittest
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import test_collect_gdb as gdb_tests
from test_collect_gdb import (PROGRAMS, build, functions, is_cut_off, marked_line, read_info,
                              source_line)

# These write over their own call stack. GDB still finds main in it, but LLDB does not.
BROKEN_STACK = ("stdin_crash_cpp", "stdin_crash_cpp_std")

# Memory bugs do not always crash, and not always with the same signal. These programs behave
# differently on a Mac with Apple Silicon. That is not a mistake of the collector.
ON_MAC = sys.platform == "darwin"
MAC_MAY_NOT_CRASH = ("div_zero", "heap_overflow", "stdin_crash", "uninit_crash",
                     "uninit_crash_cpp", "uninit_crash_cpp_std")
MAC_SIGNALS = {
    "string_literal": ["SIGBUS"],
    "dangling_pointer": ["SIGBUS", "SIGSEGV"],
    "stdin_scan": ["SIGBUS", "SIGSEGV"],
    "double_free": ["SIGABRT", "SIGTRAP"],  # SIGTRAP on newer versions of macOS
}
# On a Mac with an Intel processor, these can also crash on another line: the line that calls the
# function when the stack is full, and the line that prints the name when old memory is used.
INTEL_MAC_LINES = {"big_local_array": 20, "big_local_array_cpp": 21,
                   "big_local_array_cpp_std": 19, "dangling_pointer": 48}
ON_INTEL_MAC = ON_MAC and platform.machine() == "x86_64"
# These read a word that is too long. That is noticed at the end of the function (SIGABRT, and
# clang says that it is one line earlier than gcc does), or only when main ends (SIGBUS).
LONG_WORD = ("stdin_crash",) + BROKEN_STACK

NO_CRASH = {"signal": None, "exit_code": 0}
NO_FRAMES = ("No frames are listed: the call stack could not be read, or it has none of the "
             "user's code.")

COLLECTOR = Path(__file__).resolve().parents[1] / "fixit_collect_lldb.py"


def collect(program, folder, text="", timeout=60, collector=COLLECTOR):
    """Runs the collector. Returns (report or None, what was printed)."""
    report = Path(folder) / "report.json"
    command = ["lldb", "--batch", "--no-lldbinit", "--source-quietly",
               "-o", 'command script import "%s"' % collector, str(program)]
    try:
        done = subprocess.run(command, input=text.encode(), stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, timeout=timeout,
                              env={**os.environ, "FIXIT_OUT": str(report)})
        output = done.stdout.decode(errors="replace")
    except subprocess.TimeoutExpired:
        output = "timeout"
    return (json.loads(report.read_text()) if report.exists() else None), output


def collect_code(code, suffix=".c", debug_info=True, text=""):
    """Builds a small program from text and runs the collector on it."""
    with tempfile.TemporaryDirectory() as folder:
        source = Path(folder) / ("small" + suffix)
        source.write_text(code)
        build(source, Path(folder) / "small", debug_info)
        return collect(Path(folder) / "small", folder, text)


def without_values(report):
    """Returns the report with only the names of the variables, to compare it with GDB's.

    The values can differ: addresses and garbage are different in every run, and the two
    debuggers do not write C++ containers in the same way.
    """
    frames = [{**frame, "locals": sorted(frame["locals"])} for frame in report["frames"]]
    return {**report, "debugger": "", "frames": frames, "crash_frame": frames[0]}


def is_right(report, info, source, on_mac):
    """True if the report has what the program's _info.txt file says."""
    name = info["name"]
    if info["category"] == "no_crash" or (on_mac and name in MAC_MAY_NOT_CRASH
                                          and report == NO_CRASH):
        return report == NO_CRASH
    if report is None:
        return False
    long_word_on_mac = on_mac and name in LONG_WORD
    if long_word_on_mac and report["signal"] == "SIGBUS":
        return report["frames"] == [] and report["warnings"] == [NO_FRAMES]

    signals = info["expected_signal"].split(" or ")
    lines = [int(line) for line in info["crash_line"].split(" or ")]
    if on_mac:
        signals = MAC_SIGNALS.get(name, signals)
    if ON_INTEL_MAC and name in INTEL_MAC_LINES:
        lines.append(INTEL_MAC_LINES[name])
    if long_word_on_mac:
        lines += [line - 1 for line in lines]
    frame = report.get("crash_frame") or {}
    if (report["signal"] not in signals or frame.get("file") != source.name
            or frame["line"] not in lines
            or marked_line(report) != source_line(source, frame["line"])):
        return False
    if long_word_on_mac:
        return True  # the word was written over the call stack, so main may be missing
    # Every call stack ends in main, unless it was cut off.
    return (functions(report)[-1] == "main") != is_cut_off(report)


def check_program(info):
    """Runs one program from tests/programs. Returns "" if the report is right."""
    source = PROGRAMS / (info["name"] + "_buggy." + info["language"])
    text = "" if info["input"] == "none" else info["input"] + "\n"
    with tempfile.TemporaryDirectory() as folder:
        program = Path(folder) / "program"
        build(source, program)
        report, output = collect(program, folder, text)
        expected = None
        if shutil.which("gdb") and info["name"] not in BROKEN_STACK:
            expected, _ = gdb_tests.collect(program, folder, text)

    right = is_right(report, info, source, ON_MAC)
    if expected is not None and info["category"] == "crash":
        right = right and without_values(report) == without_values(expected)
    return "" if right else "%s: %s\nGDB: %s\n%s" % (info["name"], report, expected, output)


class LldbCollectorTest(unittest.TestCase):
    def test_rules_for_a_mac(self):
        # The rules in is_right() that only a Mac uses, tested everywhere with made-up reports.
        def right(name, signal, line, on_mac=True):
            info = read_info(PROGRAMS / (name + "_info.txt"))
            source = PROGRAMS / (name + "_buggy." + info["language"])
            frame = {"function": "main", "file": source.name, "line": line}
            return is_right({"signal": signal, "crash_frame": frame, "frames": [frame],
                             "warnings": [],
                             "source_context": "> 1: " + source_line(source, line)},
                            info, source, on_mac)

        self.assertTrue(right("double_free", "SIGTRAP", 20))
        self.assertFalse(right("double_free", "SIGTRAP", 19))
        self.assertFalse(right("double_free", "SIGTRAP", 20, on_mac=False))
        self.assertTrue(right("dangling_pointer", "SIGSEGV", 45))
        self.assertTrue(right("dangling_pointer", "SIGBUS", 45))
        self.assertTrue(right("stdin_crash", "SIGABRT", 6))
        self.assertTrue(right("stdin_crash_cpp", "SIGABRT", 8))
        self.assertFalse(right("stdin_crash_cpp", "SIGABRT", 7))
        self.assertFalse(right("stdin_crash", "SIGABRT", 6, on_mac=False))

    def test_all_programs(self):
        infos = [read_info(path) for path in sorted(PROGRAMS.glob("*_info.txt"))]
        infos = [info for info in infos if info["category"] in ("crash", "no_crash")]
        self.assertTrue(infos, "the test programs are found")
        with ThreadPoolExecutor(os.cpu_count()) as pool:
            problems = [problem for problem in pool.map(check_program, infos) if problem]
        self.assertFalse(problems, "\n" + "\n".join(problems))
        print("Checked %d programs" % len(infos))

    def test_full_report(self):
        report, _ = collect_code("int main(void) {\n  int *p = 0;\n  *p = 1;\n}\n")
        frame = {"function": "main", "file": "small.c", "line": 3,
                 "locals": {"p": "0x0 (NULL)"}}
        self.assertEqual(report, {
            "signal": "SIGSEGV",
            "raw_signal": 11,
            "description": "Segmentation fault",
            "debugger": "lldb",
            "crash_frame": frame,
            "frames": [frame],
            "warnings": ["Pointer 'p' is NULL in function 'main'."],
            "source_context": "  1: int main(void) {\n  2:   int *p = 0;\n"
                              "> 3:   *p = 1;\n  4: }",
        })

    def test_simple_variables(self):
        report, _ = collect_code("enum color { RED, GREEN };\n"
                                 "void inspect(int count, double temperature) {\n"
                                 "  char letter = 'x';\n  char name[6] = \"Fixit\";\n"
                                 "  int numbers[3] = {1, 2, 3};\n  static int calls = 9;\n"
                                 "  enum color c = GREEN;\n  int grid[2][2] = {{1, 2}, {3, 4}};\n"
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
            "c": "GREEN",
            "grid": "{{1, 2}, {3, 4}}",
        })
        self.assertEqual(report["frames"][1]["locals"], {"start": "10"})
        self.assertEqual(report["warnings"], [])

    def test_pointers_and_structs(self):
        report, _ = collect_code("struct node { int value; struct node *next; };\n"
                                 "struct hidden;\n"
                                 "int main(void) {\n  struct node last = {3, 0};\n"
                                 "  struct node *good = &last;\n"
                                 "  struct node *bad = (struct node *)16;\n"
                                 "  const char *text = \"hi\";\n  char *bad_text = (char *)16;\n"
                                 "  void *any = &last;\n  struct hidden *unknown = any;\n"
                                 "  int (*function)(void) = main;\n"
                                 "  return bad->value;\n}\n")
        values = report["crash_frame"]["locals"]
        self.assertEqual(values["last"], "{value = 3, next = 0x0}")
        self.assertRegex(values["good"], r"^0x[0-9a-f]+ -> \{value = 3, next = 0x0\}$")
        self.assertEqual(values["bad"], "0x10 (cannot be read)")
        self.assertRegex(values["text"], r'^0x[0-9a-f]+ "hi"$')
        self.assertEqual(values["bad_text"], "0x10 (cannot be read)")
        self.assertRegex(values["any"], r"^0x[0-9a-f]+$")
        self.assertRegex(values["unknown"], r"^0x[0-9a-f]+$")
        self.assertRegex(values["function"], r"^0x[0-9a-f]+ <main>$")

    def test_cpp_variables(self):
        report, _ = collect_code("#include <string>\n#include <vector>\n"
                                 "void show(int &number, const std::string &word, int *&nothing) {\n"
                                 "  std::vector<int> list = {4, 5};\n"
                                 "  *(volatile int *)0 = number + word.size() + list[0];\n}\n"
                                 "int main() {\n  int n = 7;\n  int *p = nullptr;\n"
                                 "  show(n, \"hello\", p);\n}\n", ".cpp")
        values = report["crash_frame"]["locals"]
        self.assertEqual((values["number"], values["nothing"]), ("7", "0x0 (NULL)"))
        self.assertIn("{4, 5}", values["list"])
        self.assertEqual(values["word"], '"hello"')
        self.assertEqual(report["warnings"], ["Argument 'nothing' is NULL in function 'show'.",
                                              "Pointer 'p' is NULL in function 'main'."])

    def test_inner_variable_hides_outer_one(self):
        report, _ = collect_code("int main(void) {\n  int x = 1;\n  {\n    int x = 2;\n"
                                 "    *(volatile int *)0 = x;\n  }\n  return x;\n}\n")
        self.assertEqual(report["crash_frame"]["locals"], {"x": "2"})

    def test_variables_that_are_not_set_yet(self):
        # f crashes before "now" gets its value, and "later" is further down.
        report, _ = collect_code("int *f(void) { __builtin_trap(); }\n"
                                 "int main(void) {\n  int ready = 1;\n  int *now = f();\n"
                                 "  int *later = 0;\n  return ready + (now == later);\n}\n")
        values = report["frames"][1]["locals"]
        self.assertEqual((values["ready"], values["later"]), ("1", "<not set yet>"))
        self.assertTrue(values["now"].endswith(" (maybe not set yet)"), values["now"])
        self.assertEqual(report["warnings"], [])

    def test_unreadable_variable(self):
        report, _ = collect_code("int main() {\n  int ok = 1;\n  int &broken = *(int *)16;\n"
                                 "  return ok + broken;\n}\n", ".cpp")
        self.assertEqual(report["crash_frame"]["locals"], {"ok": "1", "broken": "<unavailable>"})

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

    def test_null_warnings(self):
        # The zero and the good pointer give no warning. The typedefs hide the types.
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

    def test_many_null_pointers(self):
        many = "".join("  int *p%d = 0;\n" % i for i in range(20))
        report, _ = collect_code("int main(void) {\n" + many + "  __builtin_trap();\n}\n")
        self.assertEqual(len(report["warnings"]), 11)
        self.assertEqual(report["warnings"][-1],
                         "More pointers are NULL. Only the first 10 are listed.")

    def test_report_is_written_if_variables_fail(self):
        # Runs a copy of the collector in which reading a value or making a warning fails.
        script = COLLECTOR.read_text(encoding="utf-8")
        for start in ("def value_to_text(value, follow=True, depth=0):\n",
                      "def null_warnings(null_pointers):\n"):
            self.assertIn(start, script)
            with tempfile.TemporaryDirectory() as folder:
                broken = Path(folder) / "broken.py"
                broken.write_text(script.replace(start, start + "    raise ValueError('test')\n"))
                source = Path(folder) / "small.c"
                source.write_text("int main(void) {\n  int *p = 0;\n  *p = 1;\n}\n")
                build(source, Path(folder) / "small")
                report, _ = collect(Path(folder) / "small", folder, collector=broken)
            self.assertEqual((report["signal"], list(report["crash_frame"]["locals"])),
                             ("SIGSEGV", ["p"]))
            self.assertEqual(report["warnings"], [])

    def test_frame_limit_is_exact(self):
        # f(n) calls itself n times, so there are n + 2 frames with main.
        code = ("int f(int n) { return n == 0 ? *(volatile int *)0 : f(n - 1); }\n"
                "int main(void) { return f(%d); }\n")
        fits, _ = collect_code(code % 28)
        self.assertEqual((len(fits["frames"]), fits["warnings"]), (30, []))
        too_many, _ = collect_code(code % 29)
        self.assertEqual((len(too_many["frames"]), len(too_many["warnings"])), (30, 1))

    def test_crash_in_a_thread(self):
        report, _ = collect_code("#include <pthread.h>\n"
                                 "void *work(void *p) { *(int *)p = 1; return p; }\n"
                                 "int main(void) {\n  pthread_t t;\n"
                                 "  pthread_create(&t, 0, work, 0);\n"
                                 "  pthread_join(t, 0);\n}\n")
        self.assertEqual((functions(report), is_cut_off(report)), (["work"], False))

    def test_function_names_are_like_in_gdb(self):
        report, _ = collect_code(
            "struct Shape {\n"
            "  int operator()(int n) const { return *(volatile int *)0 + n; }\n"
            "  int area(int n) const { return (*this)(n); }\n};\n"
            "namespace {\nint hidden(int (*)(int), Shape s) { return s.area(1); }\n}\n"
            "template <typename T> T twice(T n) { return n + hidden(nullptr, Shape()); }\n"
            "int main() { return twice<int>(2); }\n", ".cpp")
        self.assertEqual(functions(report), [
            "Shape::operator()", "Shape::area", "(anonymous namespace)::hidden",
            "twice<int>", "main"])

    def test_no_files_are_left_behind(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "small.c"
            source.write_text("int main(void) { return 0; }\n")
            build(source, Path(folder) / "small")
            before = {path.name for path in Path(folder).iterdir()}
            collect(Path(folder) / "small", folder)
            after = {path.name for path in Path(folder).iterdir()}
        self.assertEqual(after - before, {"report.json"})

    def test_function_name_of_a_lambda(self):
        report, _ = collect_code("int main() {\n"
                                 "  auto crash = [](int n) { return *(volatile int *)0 + n; };\n"
                                 "  return crash(1);\n}\n", ".cpp")
        # g++ writes "operator()", and clang writes something like "main::$_0::operator()".
        self.assertRegex(functions(report)[0], r"^(main::.*::)?operator\(\)$")

    def test_input_and_exit_code(self):
        report, output = collect_code('#include <stdio.h>\nint main(void) {\n  int n = 0;\n'
                                      '  scanf("%d", &n);\n  printf("read %d\\n", n);\n'
                                      '  return n;\n}\n', text="7\n")
        self.assertEqual(report, {"signal": None, "exit_code": 7})
        self.assertIn("read 7", output)

    def test_exit_code_that_looks_like_a_signal(self):
        report, _ = collect_code("int main(void) { return 14; }\n")  # 14 is also SIGALRM
        self.assertEqual(report, {"signal": None, "exit_code": 14})

    def test_ended_by_other_signal(self):
        report, _ = collect_code("#include <signal.h>\nint main(void) { raise(SIGALRM); }\n")
        self.assertEqual((report["signal"], report["raw_signal"]), ("SIGALRM", 14))
        self.assertEqual((report["crash_frame"], report["frames"]), (None, []))

    def test_handled_signal_is_not_a_crash(self):
        report, _ = collect_code("#include <signal.h>\nvolatile int count;\n"
                                 "void h(int s) { (void)s; count++; }\n"
                                 "int main(void) {\n  signal(SIGUSR1, h);\n  signal(SIGINT, h);\n"
                                 "  raise(SIGUSR1);\n  raise(SIGINT);\n  return 40 + count;\n}\n")
        self.assertEqual(report, {"signal": None, "exit_code": 42})

    def test_sigtrap(self):
        report, _ = collect_code("#include <signal.h>\nint main(void) { raise(SIGTRAP); }\n")
        self.assertEqual((report["signal"], functions(report)), ("SIGTRAP", ["main"]))

    def test_no_debug_info(self):
        report, _ = collect_code("int main(void) { int *p = 0; *p = 1; }\n", debug_info=False)
        self.assertEqual(report["crash_frame"], {"function": "main", "file": None, "line": None})
        self.assertEqual(report["frames"], [report["crash_frame"]])
        self.assertNotIn("source_context", report)

    def test_no_names_at_all(self):
        with tempfile.TemporaryDirectory() as folder:
            source = Path(folder) / "small.c"
            source.write_text("int main(void) { int *p = 0; *p = 1; }\n")
            build(source, Path(folder) / "small", debug_info=False)
            subprocess.run(["strip", str(Path(folder) / "small")], check=True)
            report, _ = collect(Path(folder) / "small", folder)
        self.assertEqual(report["signal"], "SIGSEGV")
        self.assertEqual((report["crash_frame"], report["frames"]), (None, []))
        self.assertEqual(report["warnings"], [NO_FRAMES])

    def test_program_does_not_see_report_path(self):
        report, _ = collect_code('#include <stdlib.h>\n'
                                 'int main(void) { return getenv("FIXIT_OUT") != NULL; }\n')
        self.assertEqual(report, {"signal": None, "exit_code": 0})

    def test_not_a_program(self):
        with tempfile.TemporaryDirectory() as folder:
            broken = Path(folder) / "broken"
            broken.write_text("not a program\n")
            report, output = collect(broken, folder)
        self.assertIsNone(report)
        self.assertIn("broken", output)  # LLDB says why

    def test_mac_exceptions(self):
        # Linux has no such exceptions, so this only tests how their text is read. The stack
        # starts at 0x16fe00000 here, and can be 64 MB (0x4000000) big.
        script = ("import sys, types\n"
                  "sys.modules['lldb'] = types.ModuleType('lldb')\n"
                  "from fixit_collect_lldb import exception_to_signal\n"
                  "f = lambda text: exception_to_signal(text, 0x16fe00000)\n"
                  "print(f('EXC_BAD_ACCESS (code=1, address=0x0)'),\n"
                  "      f('EXC_BAD_ACCESS (code=2, address=0x100003f9c)'),\n"
                  "      f('EXC_BAD_ACCESS (code=2, address=0x16f5ffff8)'),\n"
                  "      f('EXC_BAD_ACCESS (code=2, address=0x16be00000)'),\n"
                  "      f('EXC_BAD_ACCESS (code=2, address=0x16bdfffff)'),\n"
                  "      f('EXC_BAD_ACCESS (code=2, address=0x16fe00000)'),\n"
                  "      f('EXC_BAD_ACCESS (code=EXC_I386_GPFLT)'),\n"
                  "      f('EXC_ARITHMETIC (code=EXC_I386_DIV, subcode=0x0)'),\n"
                  "      f('EXC_BREAKPOINT (code=1, subcode=0x100003f9c)'), f('EXC_GUARD'))\n")
        done = subprocess.run([sys.executable, "-B", "-c", script], cwd=COLLECTOR.parent,
                              stdout=subprocess.PIPE, check=True)
        self.assertEqual(done.stdout.decode().split(),
                         ["SIGSEGV", "SIGBUS", "SIGSEGV", "SIGSEGV", "SIGBUS", "SIGBUS",
                          "SIGSEGV", "SIGFPE", "SIGTRAP", "None"])


if __name__ == "__main__":
    unittest.main()
