#include "display.hpp"

#include <iostream>
#include <sstream>

static int failures = 0;

static void check(bool ok, const std::string &name) {
    if (!ok) {
        std::cout << "FAILED: " << name << "\n";
        failures++;
    }
}

// Each of these returns exactly what the display function prints.
static std::string explanation(const std::string &text) {
    std::ostringstream out;
    printExplanation(out, text);
    return out.str();
}

static std::string fix(const std::string &text) {
    std::ostringstream out;
    printFix(out, text);
    return out.str();
}

static std::string code(const std::string &text) {
    std::ostringstream out;
    printCode(out, text);
    return out.str();
}

static std::string hint(const std::string &text) {
    std::ostringstream out;
    printHint(out, text);
    return out.str();
}

static std::string error(const std::string &text) {
    std::ostringstream out;
    printError(out, text);
    return out.str();
}

static std::string verify(VerifyResult result) {
    std::ostringstream out;
    printVerify(out, result);
    return out.str();
}

static std::string diff(const std::string &original, const std::string &corrected) {
    std::ostringstream out;
    printDiff(out, original, corrected);
    return out.str();
}

static std::string crash(const std::string &signal, const std::string &description,
                         const std::string &function, const std::string &file, int line) {
    CrashSummary summary;
    summary.signal = signal;
    summary.description = description;
    summary.function = function;
    summary.file = file;
    summary.line = line;
    std::ostringstream out;
    printCrashSummary(out, summary);
    return out.str();
}

// Must run first, before any test calls setDisplayOptions.
static void testDefaults() {
    check(explanation("p is NULL.") == "What went wrong\n  p is NULL.\n\n",
          "color and emoji are off by default");
    check(fix("Use malloc.") == "How to fix it\n  Use malloc.\n\n",
          "color and emoji are off by default for the fix");
}

static void testPlain() {
    setDisplayOptions(false, false);
    check(explanation("p is NULL.") == "What went wrong\n  p is NULL.\n\n", "plain explanation");
    check(fix("Use malloc.") == "How to fix it\n  Use malloc.\n\n", "plain fix");
    check(code("return 0;") == "Fixed code\n  return 0;\n\n", "plain code");
}

static void testColor() {
    setDisplayOptions(true, false);
    check(explanation("a\nb") == "\033[1mWhat went wrong\033[0m\n  a\n  b\n\n",
          "explanation has a bold heading and normal text");
    check(fix("a\nb") ==
              "\033[1mHow to fix it\033[0m\n  \033[32ma\033[0m\n  \033[32mb\033[0m\n\n",
          "fix has a bold heading and every line is green");
    check(code("a\nb") == "\033[1mFixed code\033[0m\n  \033[32ma\033[0m\n  \033[32mb\033[0m\n\n",
          "code has a bold heading and every line is green");
}

static void testEmoji() {
    setDisplayOptions(false, true);
    check(explanation("a") == "🔍 What went wrong\n  a\n\n", "explanation emoji without color");
    check(fix("a") == "🔧 How to fix it\n  a\n\n", "fix emoji without color");
    check(code("a") == "✅ Fixed code\n  a\n\n", "code emoji without color");

    setDisplayOptions(true, true);
    check(fix("a") == "🔧 \033[1mHow to fix it\033[0m\n  \033[32ma\033[0m\n\n",
          "color and emoji work together");
}

static void testLines() {
    setDisplayOptions(false, false);
    check(explanation("one\ntwo") == "What went wrong\n  one\n  two\n\n",
          "every explanation line is indented");
    check(fix("one\ntwo") == "How to fix it\n  one\n  two\n\n", "every fix line is indented");
    check(code("int main() {\n    return 0;\n}") ==
              "Fixed code\n  int main() {\n      return 0;\n  }\n\n",
          "code keeps its own indentation");
    check(code("a\n\nb") == "Fixed code\n  a\n\n  b\n\n", "an empty line in the middle is kept");

    check(explanation("one\n") == explanation("one"), "explanation ending with a newline");
    check(fix("one\n") == fix("one"), "fix ending with a newline");
    check(code("one\n") == code("one"), "code ending with a newline");
    check(code("one\n\n\n") == code("one"), "code ending with several newlines");
}

static void testBlankLines() {
    setDisplayOptions(false, false);
    check(explanation("a\n\nb") == "What went wrong\n  a\n\n  b\n\n",
          "a blank explanation line has no spaces");
    check(fix("a\n\nb") == "How to fix it\n  a\n\n  b\n\n", "a blank fix line has no spaces");
    check(code("a\n\n\nb") == "Fixed code\n  a\n\n\n  b\n\n", "two blank code lines are both kept");
    check(code("a\n    \nb") == "Fixed code\n  a\n\n  b\n\n",
          "a line with only spaces is printed as a blank line");
    check(code("a\n    \n") == code("a"), "a line with only spaces at the end is dropped");

    setDisplayOptions(true, false);
    check(explanation("a\n\nb") == "\033[1mWhat went wrong\033[0m\n  a\n\n  b\n\n",
          "a blank explanation line has no spaces with color on");
    check(fix("a\n\nb") ==
              "\033[1mHow to fix it\033[0m\n  \033[32ma\033[0m\n\n  \033[32mb\033[0m\n\n",
          "a blank fix line has no color codes");
    check(code("a\n\nb") ==
              "\033[1mFixed code\033[0m\n  \033[32ma\033[0m\n\n  \033[32mb\033[0m\n\n",
          "a blank code line has no color codes");
}

static void testEmptyText() {
    setDisplayOptions(false, false);
    check(explanation("") == "What went wrong\n\n", "empty explanation still has a heading");
    check(fix("") == "How to fix it\n\n", "empty fix still has a heading");
    check(code("") == "Fixed code\n\n", "empty code still has a heading");
    check(code("\n") == "Fixed code\n\n", "only a newline counts as empty");

    setDisplayOptions(true, false);
    check(code("") == "\033[1mFixed code\033[0m\n\n", "empty code has no green codes");
}

static void testHint() {
    setDisplayOptions(false, false);
    check(hint("Check p.") == "Hint\n  Check p.\n\n", "plain hint");
    check(hint("one\n\ntwo\n") == "Hint\n  one\n\n  two\n\n", "hint with several lines");
    check(hint("") == "Hint\n\n", "empty hint still has a heading");

    setDisplayOptions(true, false);
    check(hint("a\n\nb") == "\033[1mHint\033[0m\n  a\n\n  b\n\n",
          "hint has a bold heading and normal text");

    setDisplayOptions(false, true);
    check(hint("a") == "💡 Hint\n  a\n\n", "hint emoji without color");

    setDisplayOptions(true, true);
    check(hint("a") == "💡 \033[1mHint\033[0m\n  a\n\n", "hint with color and emoji");
}

static void testError() {
    setDisplayOptions(false, false);
    check(error("No file.") == "Error: No file.\n", "plain error has no blank line after it");
    check(error("one\ntwo\n\nthree") == "Error: one\n  two\n\n  three\n",
          "error lines after the first are indented");
    check(error("one\n\n") == "Error: one\n", "error ending with newlines");
    check(error("\none") == "Error:\n  one\n",
          "error starting with a newline has no space at the end");
    check(error("") == "Error:\n", "empty error prints just the label");

    setDisplayOptions(true, false);
    check(error("one\n\ntwo") == "\033[1m\033[31mError:\033[0m one\n\n  two\n",
          "only the error label is bold red");
    check(error("") == "\033[1m\033[31mError:\033[0m\n", "empty error with color");

    setDisplayOptions(false, true);
    check(error("a") == "❌ Error: a\n", "error emoji without color");
    check(error("") == "❌ Error:\n", "empty error with emoji");

    setDisplayOptions(true, true);
    check(error("a") == "❌ \033[1m\033[31mError:\033[0m a\n", "error with color and emoji");
}

static void testVerify() {
    setDisplayOptions(false, false);
    check(verify(VerifyResult::Fixed) ==
              "Result\n"
              "  The fixed program ran without crashing.\n"
              "  Check the changes above: not crashing does not always mean correct.\n\n",
          "fixed plain");
    check(verify(VerifyResult::StillCrashes) ==
              "Result\n"
              "  The fixed program still crashes.\n\n",
          "still crashes plain");
    check(verify(VerifyResult::DoesNotCompile) ==
              "Result\n"
              "  The fixed program does not compile.\n\n",
          "does not compile plain");
    check(verify(VerifyResult::TimedOut) ==
              "Result\n"
              "  The fixed program did not finish in time.\n\n",
          "timed out plain");

    setDisplayOptions(true, false);
    check(verify(VerifyResult::Fixed) ==
              "\033[1mResult\033[0m\n"
              "  \033[32mThe fixed program ran without crashing.\033[0m\n"
              "  Check the changes above: not crashing does not always mean correct.\n\n",
          "fixed with color");
    check(verify(VerifyResult::StillCrashes) ==
              "\033[1mResult\033[0m\n"
              "  \033[31mThe fixed program still crashes.\033[0m\n\n",
          "still crashes with color");
    check(verify(VerifyResult::DoesNotCompile) ==
              "\033[1mResult\033[0m\n"
              "  \033[31mThe fixed program does not compile.\033[0m\n\n",
          "does not compile with color");
    check(verify(VerifyResult::TimedOut) ==
              "\033[1mResult\033[0m\n"
              "  \033[31mThe fixed program did not finish in time.\033[0m\n\n",
          "timed out with color");

    setDisplayOptions(false, true);
    check(verify(VerifyResult::Fixed) ==
              "✅ Result\n"
              "  The fixed program ran without crashing.\n"
              "  Check the changes above: not crashing does not always mean correct.\n\n",
          "fixed with emoji");
    check(verify(VerifyResult::StillCrashes) ==
              "❌ Result\n"
              "  The fixed program still crashes.\n\n",
          "still crashes with emoji");
    check(verify(VerifyResult::DoesNotCompile) ==
              "❌ Result\n"
              "  The fixed program does not compile.\n\n",
          "does not compile with emoji");
    check(verify(VerifyResult::TimedOut) ==
              "❌ Result\n"
              "  The fixed program did not finish in time.\n\n",
          "timed out with emoji");

    setDisplayOptions(true, true);
    check(verify(VerifyResult::Fixed) ==
              "✅ \033[1mResult\033[0m\n"
              "  \033[32mThe fixed program ran without crashing.\033[0m\n"
              "  Check the changes above: not crashing does not always mean correct.\n\n",
          "fixed with color and emoji");
    check(verify(VerifyResult::StillCrashes) ==
              "❌ \033[1mResult\033[0m\n"
              "  \033[31mThe fixed program still crashes.\033[0m\n\n",
          "still crashes with color and emoji");
    check(verify(VerifyResult::DoesNotCompile) ==
              "❌ \033[1mResult\033[0m\n"
              "  \033[31mThe fixed program does not compile.\033[0m\n\n",
          "does not compile with color and emoji");
    check(verify(VerifyResult::TimedOut) ==
              "❌ \033[1mResult\033[0m\n"
              "  \033[31mThe fixed program did not finish in time.\033[0m\n\n",
          "timed out with color and emoji");
}

// Only a program that ran without crashing gets the note.
static void testVerifyNote() {
    const std::string note = "not crashing does not always mean correct";
    setDisplayOptions(false, false);
    check(verify(VerifyResult::Fixed).find(note) != std::string::npos, "fixed has the note");
    check(verify(VerifyResult::StillCrashes).find(note) == std::string::npos,
          "still crashes does not have the note");
    check(verify(VerifyResult::DoesNotCompile).find(note) == std::string::npos,
          "does not compile does not have the note");
    check(verify(VerifyResult::TimedOut).find(note) == std::string::npos,
          "timed out does not have the note");
}

static void testDiffChanges() {
    setDisplayOptions(false, false);
    check(diff("a\nb\nc\nd\ne\nf\n", "a\nb\nc\nnew\nd\ne\nf\n") ==
              "Changes\n    b\n    c\n  + new\n    d\n    e\n\n",
          "an added line does not make the lines after it look changed");
    check(diff("a\nb\nc\nold\nd\ne\nf\n", "a\nb\nc\nd\ne\nf\n") ==
              "Changes\n    b\n    c\n  - old\n    d\n    e\n\n",
          "a removed line");
    check(diff("a\nb\nc\nold\nd\ne\nf\n", "a\nb\nc\nnew\nd\ne\nf\n") ==
              "Changes\n    b\n    c\n  - old\n  + new\n    d\n    e\n\n",
          "a changed line");
    check(diff("a\nold1\nold2\nb\n", "a\nnew1\nnew2\nb\n") ==
              "Changes\n    a\n  - old1\n  - old2\n  + new1\n  + new2\n    b\n\n",
          "all removed lines come before the added lines");
    check(diff("old\na\nb\nc\n", "new\na\nb\nc\n") ==
              "Changes\n  - old\n  + new\n    a\n    b\n\n",
          "a change on the first line");
    check(diff("a\nb\nc\nold\n", "a\nb\nc\nnew\n") ==
              "Changes\n    b\n    c\n  - old\n  + new\n\n",
          "a change on the last line");
    check(diff("    int x;\n", "    int x = 0;\n") ==
              "Changes\n  -     int x;\n  +     int x = 0;\n\n",
          "code keeps its own indentation in the diff");
}

static void testDiffContext() {
    setDisplayOptions(false, false);
    check(diff("old1\n1\n2\n3\n4\n5\n6\n7\n8\nold2\n", "new1\n1\n2\n3\n4\n5\n6\n7\n8\nnew2\n") ==
              "Changes\n  - old1\n  + new1\n    1\n    2\n  ...\n    7\n    8\n"
              "  - old2\n  + new2\n\n",
          "two changes far apart");
    check(diff("old1\n1\n2\n3\n4\nold2\n", "new1\n1\n2\n3\n4\nnew2\n") ==
              "Changes\n  - old1\n  + new1\n    1\n    2\n    3\n    4\n"
              "  - old2\n  + new2\n\n",
          "exactly 4 unchanged lines between two changes are all shown");
    check(diff("old1\n1\n2\n3\n4\n5\nold2\n", "new1\n1\n2\n3\n4\n5\nnew2\n") ==
              "Changes\n  - old1\n  + new1\n    1\n    2\n  ...\n    4\n    5\n"
              "  - old2\n  + new2\n\n",
          "exactly 5 unchanged lines between two changes");
    check(diff("a\nold1\nb\nold2\nc\n", "a\nnew1\nb\nnew2\nc\n") ==
              "Changes\n    a\n  - old1\n  + new1\n    b\n  - old2\n  + new2\n    c\n\n",
          "two changes close together");
}

static void testDiffSameOrEmpty() {
    setDisplayOptions(false, false);
    check(diff("a\nb\n", "a\nb\n") == "Changes\n  No changes.\n\n", "same text");
    check(diff("", "") == "Changes\n  No changes.\n\n", "both texts empty");
    check(diff("", "a\nb\n") == "Changes\n  + a\n  + b\n\n", "original empty");
    check(diff("a\nb\n", "") == "Changes\n  - a\n  - b\n\n", "corrected empty");
    check(diff("a\nb", "a\nb\n") == "Changes\n  No changes.\n\n",
          "a missing newline at the end is not a change");
}

static void testDiffLineEndings() {
    setDisplayOptions(false, false);
    check(diff("a\r\nb\r\n", "a\nb\n") == "Changes\n  No changes.\n\n",
          "\\r\\n and \\n are the same");
    check(diff("a\r\nold\r\nb\r\n", "a\nnew\nb\n") ==
              "Changes\n    a\n  - old\n  + new\n    b\n\n",
          "\\r is not printed when the original has it");
    check(diff("a\nold\n", "a\r\nnew\r\n") == "Changes\n    a\n  - old\n  + new\n\n",
          "\\r is not printed when the corrected text has it");
}

static void testDiffBlankLines() {
    setDisplayOptions(false, false);
    check(diff("a\n\nold\n", "a\n\nnew\n") == "Changes\n    a\n\n  - old\n  + new\n\n",
          "an unchanged blank line has no spaces");
    check(diff("a\n\nb\n", "a\nb\n") == "Changes\n    a\n  -\n    b\n\n",
          "a removed blank line has no space after the minus");
    check(diff("a\nb\n", "a\n\nb\n") == "Changes\n    a\n  +\n    b\n\n",
          "an added blank line has no space after the plus");
    check(diff("a\n", "a\n\n\n") == "Changes\n  No changes.\n\n",
          "blank lines at the end are not a change");
}

static void testDiffColorAndEmoji() {
    setDisplayOptions(true, false);
    check(diff("a\nold\n", "a\nnew\n") ==
              "\033[1mChanges\033[0m\n    a\n  \033[31m- old\033[0m\n  \033[32m+ new\033[0m\n\n",
          "removed is red, added is green, unchanged has no color");
    check(diff("a\n\nb\n", "a\nb\n") ==
              "\033[1mChanges\033[0m\n    a\n  \033[31m-\033[0m\n    b\n\n",
          "a removed blank line with color");
    check(diff("old1\n1\n2\n3\n4\n5\nold2\n", "1\n2\n3\n4\n5\n") ==
              "\033[1mChanges\033[0m\n  \033[31m- old1\033[0m\n    1\n    2\n  ...\n    4\n    5\n"
              "  \033[31m- old2\033[0m\n\n",
          "the dots have no color");
    check(diff("a\n", "a\n") == "\033[1mChanges\033[0m\n  No changes.\n\n",
          "no changes with color");

    setDisplayOptions(false, true);
    check(diff("old\n", "new\n") == "📝 Changes\n  - old\n  + new\n\n", "diff emoji without color");
    check(diff("a\n", "a\n") == "📝 Changes\n  No changes.\n\n", "no changes with emoji");

    setDisplayOptions(true, true);
    check(diff("old\n", "new\n") ==
              "📝 \033[1mChanges\033[0m\n  \033[31m- old\033[0m\n  \033[32m+ new\033[0m\n\n",
          "diff with color and emoji");
}

static void testCrashReason() {
    setDisplayOptions(false, false);
    check(crash("SIGSEGV", "Segmentation fault", "main", "null_deref_buggy.c", 7) ==
              "Crash\n  Segmentation fault (SIGSEGV)\n  at null_deref_buggy.c:7 in main()\n\n",
          "crash with all parts known");
    check(crash("", "Segmentation fault", "main", "a.c", 7) ==
              "Crash\n  Segmentation fault\n  at a.c:7 in main()\n\n",
          "crash without a signal has no brackets");
    check(crash("SIGSEGV", "", "main", "a.c", 7) ==
              "Crash\n  SIGSEGV\n  at a.c:7 in main()\n\n",
          "crash without a description has no brackets");
    check(crash("", "", "main", "a.c", 7) == "Crash\n  at a.c:7 in main()\n\n",
          "crash without a signal and description");
    check(crash("SIGALRM", "Stopped by SIGALRM", "main", "a.c", 7) ==
              "Crash\n  Stopped by SIGALRM\n  at a.c:7 in main()\n\n",
          "a signal name already in the description is not repeated");
    check(crash("SIGTERM", "Stopped by SIGTERM", "main", "a.c", 7) ==
              "Crash\n  Stopped by SIGTERM\n  at a.c:7 in main()\n\n",
          "another signal name already in the description is not repeated");
}

static void testCrashPlace() {
    setDisplayOptions(false, false);
    check(crash("SIGSEGV", "Segmentation fault", "main", "a.c", 0) ==
              "Crash\n  Segmentation fault (SIGSEGV)\n  at a.c in main()\n\n",
          "crash without a line");
    check(crash("SIGSEGV", "Segmentation fault", "main", "a.c", -1) ==
              "Crash\n  Segmentation fault (SIGSEGV)\n  at a.c in main()\n\n",
          "a negative crash line counts as unknown");
    check(crash("SIGSEGV", "Segmentation fault", "", "a.c", 7) ==
              "Crash\n  Segmentation fault (SIGSEGV)\n  at a.c:7\n\n",
          "crash without a function");
    check(crash("SIGSEGV", "Segmentation fault", "", "a.c", 0) ==
              "Crash\n  Segmentation fault (SIGSEGV)\n  at a.c\n\n",
          "crash with only a file");
    check(crash("SIGSEGV", "Segmentation fault", "main", "", 7) ==
              "Crash\n  Segmentation fault (SIGSEGV)\n  in main()\n\n",
          "crash without a file leaves the line number out too");
    check(crash("SIGSEGV", "Segmentation fault", "", "", 7) ==
              "Crash\n  Segmentation fault (SIGSEGV)\n\n",
          "crash without a file and function");

    CrashSummary with_null;
    with_null.function = "main";
    with_null.null_pointers = {"Pointer 'p' is NULL in function 'main'.", "Argument 'q' is NULL."};
    std::ostringstream null_out;
    printCrashSummary(null_out, with_null);
    check(null_out.str() == "Crash\n  in main()\n  Pointer 'p' is NULL in function 'main'.\n"
                            "  Argument 'q' is NULL.\n\n",
          "NULL pointers are listed below the place");

    std::ostringstream out;
    printCrashSummary(out, CrashSummary());
    check(out.str() == "Crash\n\n", "crash with everything missing still has a heading");
}

static void testCrashFunctionNames() {
    setDisplayOptions(false, false);
    check(crash("", "", "Shape::report", "", 0) == "Crash\n  in Shape::report()\n\n",
          "a class name is kept");
    check(crash("", "", "Fun::operator()", "", 0) == "Crash\n  in Fun::operator()\n\n",
          "operator() gets no second brackets");
    check(crash("", "", "boom(int*)", "", 0) == "Crash\n  in boom(int*)\n\n",
          "a name with parameters gets no second brackets");
    check(crash("", "", "Shape::area() const", "", 0) == "Crash\n  in Shape::area() const\n\n",
          "a const function gets no second brackets");
    check(crash("", "", "(anonymous namespace)::hidden", "", 0) ==
              "Crash\n  in (anonymous namespace)::hidden()\n\n",
          "brackets at the start of a name do not count");
}

static void testCrashColorAndEmoji() {
    setDisplayOptions(true, false);
    check(crash("SIGSEGV", "Segmentation fault", "main", "a.c", 7) ==
              "\033[1mCrash\033[0m\n  \033[31mSegmentation fault (SIGSEGV)\033[0m\n"
              "  at a.c:7 in main()\n\n",
          "crash reason is red and the place has no color");
    check(crash("", "", "", "", 0) == "\033[1mCrash\033[0m\n\n",
          "crash with everything missing has no red codes");
    check(crash("SIGALRM", "Stopped by SIGALRM", "main", "a.c", 7) ==
              "\033[1mCrash\033[0m\n  \033[31mStopped by SIGALRM\033[0m\n"
              "  at a.c:7 in main()\n\n",
          "a signal name already in the description is not repeated with color");

    setDisplayOptions(false, true);
    check(crash("SIGSEGV", "Segmentation fault", "main", "a.c", 7) ==
              "💥 Crash\n  Segmentation fault (SIGSEGV)\n  at a.c:7 in main()\n\n",
          "crash emoji without color");

    setDisplayOptions(true, true);
    check(crash("SIGSEGV", "Segmentation fault", "main", "a.c", 7) ==
              "💥 \033[1mCrash\033[0m\n  \033[31mSegmentation fault (SIGSEGV)\033[0m\n"
              "  at a.c:7 in main()\n\n",
          "crash with color and emoji");
}

int main() {
    testDefaults();
    testPlain();
    testColor();
    testEmoji();
    testLines();
    testBlankLines();
    testEmptyText();
    testHint();
    testError();
    testVerify();
    testVerifyNote();
    testDiffChanges();
    testDiffContext();
    testDiffSameOrEmpty();
    testDiffLineEndings();
    testDiffBlankLines();
    testDiffColorAndEmoji();
    testCrashReason();
    testCrashPlace();
    testCrashFunctionNames();
    testCrashColorAndEmoji();
    if (failures == 0) {
        std::cout << "All display tests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
