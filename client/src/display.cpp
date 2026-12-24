#include "display.hpp"

#include <algorithm>
#include <sstream>
#include <vector>

// ANSI codes: the terminal changes style when it sees these.
static const std::string BOLD = "\033[1m";
static const std::string RED = "\033[31m";
static const std::string GREEN = "\033[32m";
static const std::string RESET = "\033[0m";

static bool use_color = false;
static bool use_emoji = false;

void setDisplayOptions(bool color, bool emoji) {
    use_color = color;
    use_emoji = emoji;
}

// Puts a style around text, or returns it unchanged when there is no style or color is off.
static std::string styled(const std::string &text, const std::string &style) {
    if (!use_color || style.empty()) {
        return text;
    }
    return style + text + RESET;
}

// Splits text into lines. A line with only spaces becomes empty, and empty lines at the end are
// dropped.
static std::vector<std::string> splitLines(const std::string &text) {
    std::vector<std::string> result;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (line.find_first_not_of(" \t\r") == std::string::npos) {
            line = "";
        }
        result.push_back(line);
    }
    while (!result.empty() && result.back().empty()) {
        result.pop_back();
    }
    return result;
}

// Prints one line indented by two spaces. An empty line gets no spaces and no color codes.
static void printIndented(std::ostream &out, const std::string &line, const std::string &style) {
    if (!line.empty()) {
        out << "  " << styled(line, style);
    }
    out << "\n";
}

static void printHeading(std::ostream &out, const std::string &emoji, const std::string &heading) {
    if (use_emoji) {
        out << emoji << " ";
    }
    out << styled(heading, BOLD) << "\n";
}

static void printSection(std::ostream &out, const std::string &emoji, const std::string &heading,
                         const std::string &text, const std::string &text_style) {
    printHeading(out, emoji, heading);
    for (const std::string &line : splitLines(text)) {
        printIndented(out, line, text_style);
    }
    out << "\n";
}

// "description (signal)", or just the one that is known. Empty if both are missing. A description
// that already contains the signal name, such as "Stopped by SIGALRM", is returned as it is.
static std::string crashReason(const CrashSummary &crash) {
    if (crash.description.empty()) {
        return crash.signal;
    }
    if (crash.signal.empty()) {
        return crash.description;
    }
    if (crash.description.find(crash.signal) != std::string::npos) {
        return crash.description;
    }
    return crash.description + " (" + crash.signal + ")";
}

static bool endsWith(const std::string &text, const std::string &ending) {
    return text.size() >= ending.size() &&
           text.compare(text.size() - ending.size(), ending.size(), ending) == 0;
}

// Adds "()" to a function name. Some C++ names already end with brackets, such as "operator()",
// "boom(int*)" or "Shape::area() const", and stay as they are.
static std::string withBrackets(const std::string &function) {
    if (endsWith(function, ")") || endsWith(function, ") const")) {
        return function;
    }
    return function + "()";
}

// "at file:line in function()", without the parts that are missing. Empty if there is no file and
// no function.
static std::string crashPlace(const CrashSummary &crash) {
    std::string place;
    if (!crash.file.empty()) {
        place = "at " + crash.file;
        if (crash.line > 0) {
            place += ":" + std::to_string(crash.line);
        }
    }
    if (!crash.function.empty()) {
        if (!place.empty()) {
            place += " ";
        }
        place += "in " + withBrackets(crash.function);
    }
    return place;
}

void printCrashSummary(std::ostream &out, const CrashSummary &crash) {
    printHeading(out, "💥", "Crash");
    std::string reason = crashReason(crash);
    if (!reason.empty()) {
        printIndented(out, reason, RED);
    }
    std::string place = crashPlace(crash);
    if (!place.empty()) {
        printIndented(out, place, "");
    }
    for (const std::string &pointer : crash.null_pointers) {
        printIndented(out, pointer, "");
    }
    out << "\n";
}

void printExplanation(std::ostream &out, const std::string &explanation) {
    printSection(out, "🔍", "What went wrong", explanation, "");
}

void printFix(std::ostream &out, const std::string &fix) {
    printSection(out, "🔧", "How to fix it", fix, GREEN);
}

void printCode(std::ostream &out, const std::string &code) {
    printSection(out, "✅", "Fixed code", code, GREEN);
}

void printHint(std::ostream &out, const std::string &hint) {
    printSection(out, "💡", "Hint", hint, "");
}

void printError(std::ostream &out, const std::string &message) {
    if (use_emoji) {
        out << "❌ ";
    }
    out << styled("Error:", BOLD + RED);

    // The first line goes right after "Error:", the others go below it.
    std::vector<std::string> lines = splitLines(message);
    if (!lines.empty() && !lines[0].empty()) {
        out << " " << lines[0];
    }
    out << "\n";
    for (std::size_t i = 1; i < lines.size(); i++) {
        printIndented(out, lines[i], "");
    }
}

void printVerify(std::ostream &out, VerifyResult result) {
    // No default case, so the compiler warns when a new VerifyResult is missing here.
    switch (result) {
    case VerifyResult::Fixed:
        // Not printSection, because the two lines have different styles.
        printHeading(out, "✅", "Result");
        printIndented(out, "The fixed program ran without crashing.", GREEN);
        printIndented(out, "Check the changes above: not crashing does not always mean correct.",
                      "");
        out << "\n";
        break;
    case VerifyResult::StillCrashes:
        printSection(out, "❌", "Result", "The fixed program still crashes.", RED);
        break;
    case VerifyResult::DoesNotCompile:
        printSection(out, "❌", "Result", "The fixed program does not compile.", RED);
        break;
    case VerifyResult::TimedOut:
        printSection(out, "❌", "Result", "The fixed program did not finish in time.", RED);
        break;
    }
}

// One line of the diff. The mark is '-' for removed, '+' for added and ' ' for unchanged.
struct DiffLine {
    char mark;
    std::string text;
};

// Like splitLines, but also drops the '\r' that Windows puts at the end of every line.
static std::vector<std::string> splitDiffLines(const std::string &text) {
    std::vector<std::string> lines = splitLines(text);
    for (std::string &line : lines) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
    }
    return lines;
}

// Compares two lists of lines and marks every line as removed, added or unchanged.
static std::vector<DiffLine> findDiff(const std::vector<std::string> &before,
                                      const std::vector<std::string> &after) {
    // Skip the equal lines at the start and at the end, so the table below stays small.
    std::size_t start = 0;
    while (start < before.size() && start < after.size() && before[start] == after[start]) {
        start++;
    }
    std::size_t before_end = before.size();
    std::size_t after_end = after.size();
    while (before_end > start && after_end > start &&
           before[before_end - 1] == after[after_end - 1]) {
        before_end--;
        after_end--;
    }

    // Longest common subsequence (LCS): the most lines we can keep, in order, from both texts.
    // table[i][j] is that number for before[i] to the end and after[j] to the end of the middle
    // part. It is filled from the bottom up, because each cell needs the cells below and right:
    //   same line:      keep it, so 1 + table[i + 1][j + 1]
    //   different line: skip one line in one text, whichever keeps more
    // The extra last row and column stay 0: no lines are left there. Rows and columns are counted
    // from "start".
    std::size_t rows = before_end - start;
    std::size_t columns = after_end - start;
    std::vector<std::vector<int>> table(rows + 1, std::vector<int>(columns + 1, 0));
    for (std::size_t i = rows; i-- > 0;) {
        for (std::size_t j = columns; j-- > 0;) {
            if (before[start + i] == after[start + j]) {
                table[i][j] = 1 + table[i + 1][j + 1];
            } else {
                table[i][j] = std::max(table[i + 1][j], table[i][j + 1]);
            }
        }
    }

    std::vector<DiffLine> result;
    for (std::size_t i = 0; i < start; i++) {
        result.push_back({' ', before[i]});
    }
    // Walk through the table from the top left, always going where more lines are kept. On a tie
    // we remove first, so inside one change the removed lines come before the added lines.
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < rows || j < columns) {
        if (i < rows && j < columns && before[start + i] == after[start + j]) {
            result.push_back({' ', before[start + i]});
            i++;
            j++;
        } else if (j == columns || (i < rows && table[i + 1][j] >= table[i][j + 1])) {
            result.push_back({'-', before[start + i]});
            i++;
        } else {
            result.push_back({'+', after[start + j]});
            j++;
        }
    }
    for (std::size_t k = before_end; k < before.size(); k++) {
        result.push_back({' ', before[k]});
    }
    return result;
}

static void printDiffLine(std::ostream &out, const DiffLine &line) {
    if (line.mark == ' ') {
        printIndented(out, line.text.empty() ? "" : "  " + line.text, "");
        return;
    }
    std::string text(1, line.mark);
    if (!line.text.empty()) {
        text += " " + line.text;
    }
    printIndented(out, text, line.mark == '-' ? RED : GREEN);
}

void printDiff(std::ostream &out, const std::string &original, const std::string &corrected) {
    const std::size_t CONTEXT = 2; // unchanged lines shown before and after each change
    std::vector<DiffLine> lines = findDiff(splitDiffLines(original), splitDiffLines(corrected));

    // Show every changed line and the lines close to it.
    std::vector<bool> show(lines.size(), false);
    bool changed = false;
    for (std::size_t i = 0; i < lines.size(); i++) {
        if (lines[i].mark != ' ') {
            changed = true;
            std::size_t first = i < CONTEXT ? 0 : i - CONTEXT;
            for (std::size_t k = first; k <= i + CONTEXT && k < lines.size(); k++) {
                show[k] = true;
            }
        }
    }
    if (!changed) {
        printSection(out, "📝", "Changes", "No changes.", "");
        return;
    }

    printHeading(out, "📝", "Changes");
    bool printed_any = false;
    for (std::size_t i = 0; i < lines.size(); i++) {
        if (!show[i]) {
            continue;
        }
        // Lines were left out just before this one, and this is not the first printed line.
        if (printed_any && !show[i - 1]) {
            printIndented(out, "...", "");
        }
        printDiffLine(out, lines[i]);
        printed_any = true;
    }
    out << "\n";
}
