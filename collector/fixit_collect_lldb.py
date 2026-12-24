# Fixit crash collector for macOS, where GDB does not work. LLDB loads this file, it is not run
# with python3 directly:
#
#   FIXIT_OUT=/tmp/report.json lldb --batch --no-lldbinit --source-quietly \
#       -o "command script import collector/fixit_collect_lldb.py" ./buggy
#
# It writes the same report as fixit_collect_gdb.py. The report format is described in
# docs/API.md. The client carries each collector as one single file, so the few parts that do
# not depend on the debugger are in both files. Change them together.
import json
import os
import re
import signal
import sys

import lldb  # only exists inside LLDB

# The signals that mean "the program crashed".
CRASH_SIGNALS = {
    "SIGSEGV": "Segmentation fault",
    "SIGABRT": "Aborted",
    "SIGFPE": "Arithmetic error, such as dividing by zero",
    "SIGBUS": "Bus error",
    "SIGILL": "Illegal instruction",
    "SIGSYS": "Bad system call",
    "SIGTRAP": "Trace or breakpoint trap",
}

# macOS reports most crashes as an "exception" first. These are the signals they turn into.
MAC_EXCEPTIONS = {
    "EXC_BAD_ACCESS": "SIGBUS",  # or SIGSEGV, see exception_to_signal()
    "EXC_ARITHMETIC": "SIGFPE",
    "EXC_BAD_INSTRUCTION": "SIGILL",
    "EXC_BREAKPOINT": "SIGTRAP",
}

# The biggest stack that macOS gives the main thread.
MAC_STACK_SIZE = 64 * 1024 * 1024

# Files in these places belong to the compiler or the system, not to the user.
SYSTEM_FOLDERS = ("/usr/include/", "/usr/lib/", "/include/c++/")

MAX_FRAMES = 30        # frames in the report
MAX_STEPS = 100        # frames to look at, counting the library frames we skip
LINES_AROUND = 5       # source lines shown before the crash line, and after it
MAX_LINE_LENGTH = 200  # characters of one source line

MAX_LOCALS = 30         # variables in one frame
MAX_ELEMENTS = 100      # array elements to read from one value
MAX_DEPTH = 3           # structs inside structs
MAX_VALUE_LENGTH = 200  # characters of text for one value
MAX_NULL_WARNINGS = 10  # NULL pointers to warn about

# Written instead of a value.
UNAVAILABLE = "<unavailable>"  # LLDB could not read it
NOT_SET = "<not set yet>"      # the program had not reached its declaration


def exception_to_signal(description, stack_top):
    """Turns text such as "EXC_BAD_ACCESS (code=1, address=0x0)" into a signal name, or None.

    It must give the signal that the program gets without a debugger, so it follows
    bsd/uxkern/ux_exception.c and bsd/dev/i386/unix_signal.c in Apple's xnu source code.
    """
    name = description.split(" ")[0]
    details = re.search(r"code=(\d+), address=0x([0-9a-f]+)", description)
    if name == "EXC_BAD_ACCESS" and "EXC_I386_GPFLT" in description:
        return "SIGSEGV"  # only on Intel: the address is garbage that can never be valid
    if name == "EXC_BAD_ACCESS" and details:
        code = int(details.group(1))
        address = int(details.group(2), 16)
        if code == 1:
            return "SIGSEGV"  # there is no memory at that address
        if code == 2 and stack_top - MAC_STACK_SIZE <= address < stack_top:
            return "SIGSEGV"  # the main thread's stack is full
    return MAC_EXCEPTIONS.get(name)


def stop_signal(process, stack_top):
    """Returns the name of the signal that stopped the program, or None."""
    for thread in process:
        reason = thread.GetStopReason()
        if reason == lldb.eStopReasonSignal:
            return process.GetUnixSignals().GetSignalAsCString(thread.GetStopReasonDataAtIndex(0))
        if reason == lldb.eStopReasonException:
            return exception_to_signal(thread.GetStopDescription(200), stack_top)
    return None


def save_input(path):
    """Copies LLDB's own input to a file, because LLDB does not pass it to the program."""
    with open(0, "rb", closefd=False) as source, open(path, "wb") as copy:
        copy.write(source.read())


def start_program(target, input_path):
    """Starts the program and stops it before its first line.

    Returns (process, stack_top). stack_top is the address where the main thread's stack
    starts. The stack grows down from there.
    """
    info = target.GetLaunchInfo()
    info.AddOpenFileAction(0, input_path, True, False)  # 0 is stdin: read yes, write no
    info.SetLaunchFlags(info.GetLaunchFlags() | lldb.eLaunchFlagStopAtEntry)
    error = lldb.SBError()
    process = target.Launch(info, error)
    if error.Fail():
        raise RuntimeError("could not start the program: %s" % error)

    # Stop for every signal, but still pass it on, because the program may handle it itself.
    signals = process.GetUnixSignals()
    for index in range(signals.GetNumSignals()):
        number = signals.GetSignalAtIndex(index)
        signals.SetShouldStop(number, True)
        signals.SetShouldSuppress(number, False)
    # Nothing has run yet, so the stack is still almost empty.
    stack_top = process.GetThreadAtIndex(0).GetFrameAtIndex(0).GetSP()
    return process, stack_top


def run_program(process, stack_top):
    """Runs the program until it crashes or ends. Returns (signal name, exit code).

    One of the two is always None.
    """
    last_signal = None
    process.Continue()  # returns when the program stops or ends
    while process.GetState() == lldb.eStateStopped:
        last_signal = stop_signal(process, stack_top)
        if last_signal in CRASH_SIGNALS:
            return last_signal, None
        process.Continue()

    if process.GetState() != lldb.eStateExited:
        raise RuntimeError("could not tell how the program ended")
    status = process.GetExitStatus()
    # If a signal such as SIGALRM ended the program, LLDB gives its number as the exit status.
    # We cannot tell that from a program that handles SIGALRM and then returns the same number.
    # LLDB never stops for SIGKILL, so that is reported as exit code 9.
    if last_signal and status == process.GetUnixSignals().GetSignalNumberFromName(last_signal):
        return last_signal, None
    return None, status


def is_in_program(frame):
    """True if this frame is in the user's program, and not in a shared library."""
    program = frame.GetThread().GetProcess().GetTarget().GetExecutable()
    return frame.GetModule().GetFileSpec() == program


def is_user_frame(frame):
    """True if this frame is running code from the user's own source file."""
    line = frame.GetLineEntry()
    if not is_in_program(frame) or not line.IsValid():
        return False
    # C++ headers such as <vector> are compiled into the user's program.
    return not any(folder in line.GetFileSpec().fullpath for folder in SYSTEM_FOLDERS)


def start_of_last_part(text, stop):
    """Goes back from the end of the text to the character "stop", and returns its position.

    Skips everything inside brackets. Returns -1 if it is not there.
    """
    depth = 0
    for position in range(len(text) - 1, -1, -1):
        if text[position] in ")>":
            depth += 1
        elif text[position] in "(<":
            depth -= 1
        if depth == 0 and text[position] == stop:
            return position
    return -1


def short_name(name):
    """Shortens a C++ name to how GDB writes it: "int twice<int>(int)" becomes "twice<int>"."""
    if ")" in name:
        # Drop what comes after the parameters, such as " const", and then the parameters.
        name = name[:name.rindex(")") + 1]
        without = name[:start_of_last_part(name, "(")]
        # g++ calls a lambda just "operator()", where the "()" belongs to the name.
        name = name if re.search(r"\boperator$", without) else without
    if name.endswith(">"):
        name = name[start_of_last_part(name, " ") + 1:]  # only templates show a return type
    return name[2:] if name.startswith("::") else name


def function_name(frame):
    """Returns the function's name, or None if it is not known."""
    name = frame.GetFunctionName()
    if name is None or name.startswith("___lldb_unnamed_symbol"):
        return None
    return short_name(name)


def line_number(frame):
    """Returns the line that the frame is on.

    clang gives line 0 to code that it added by itself, such as the check for a destroyed
    call stack. Then this is the last real line before that code. Lines from another file do
    not count: C++ headers can be compiled into the middle of the user's function.
    """
    line = frame.GetLineEntry().GetLine()
    if line != 0:
        return line
    file = frame.GetLineEntry().GetFileSpec()
    here = frame.GetPCAddress().GetFileAddress()
    nearest = frame.GetFunction().GetStartAddress().GetFileAddress()
    for entry in frame.GetCompileUnit():
        address = entry.GetStartAddress().GetFileAddress()
        if (entry.GetLine() != 0 and entry.GetFileSpec() == file
                and nearest <= address <= here):
            nearest = address
            line = entry.GetLine()
    return line


def can_read(value, address):
    """True if the program has memory at this address."""
    error = lldb.SBError()
    value.GetProcess().ReadMemory(address, 1, error)
    return error.Success()


def is_text_type(kind):
    """True for char, and also for signed char and unsigned char."""
    return kind.GetCanonicalType().GetBasicType() in (
        lldb.eBasicTypeChar, lldb.eBasicTypeSignedChar, lldb.eBasicTypeUnsignedChar)


def pointer_to_text(value, follow):
    """Returns the address, and also what the pointer points to when that is useful.

    follow is False for a pointer inside a struct or an array. Only its address is shown.
    """
    address = value.GetValueAsUnsigned()
    if address == 0:
        return "0x0 (NULL)" if follow else "0x0"
    text = "0x%x" % address
    target = value.GetType().GetCanonicalType().GetPointeeType()
    if target.IsFunctionType():
        name = value.GetTarget().ResolveLoadAddress(address).GetSymbol().GetName()
        return "%s <%s>" % (text, name) if name else text
    if is_text_type(target):
        if not can_read(value, address):
            return text + " (cannot be read)"
        return "%s %s" % (text, value.GetSummary() or "")
    if not follow or target.GetByteSize() == 0:
        return text  # void *, or a struct whose contents are not known here
    if not can_read(value, address):
        return text + " (cannot be read)"
    return text + " -> " + value_to_text(value.Dereference(), follow=False)


def children_to_text(value, depth):
    """Returns the parts of a struct, an array or a C++ container, such as {x = 1, y = 2}."""
    if depth == MAX_DEPTH:
        return "{...}"
    parts = []
    length = 0
    for index in range(value.GetNumChildren(MAX_ELEMENTS + 1)):
        if index == MAX_ELEMENTS or length > MAX_VALUE_LENGTH:
            parts.append("...")  # the text is long enough
            break
        child = value.GetChildAtIndex(index)
        text = value_to_text(child, follow=False, depth=depth + 1)
        name = child.GetName() or ""
        if name and not name.startswith("["):  # array elements are called [0], [1], ...
            text = "%s = %s" % (name, text)
        parts.append(text)
        length += len(text)
    if parts and all(part == UNAVAILABLE for part in parts):
        return UNAVAILABLE
    return "{" + ", ".join(parts) + "}"


def value_to_text(value, follow=True, depth=0):
    """Turns any C or C++ value into text, in the same way as the GDB collector."""
    kind = value.GetType().GetCanonicalType()  # looks behind a typedef
    address = value.GetLoadAddress()
    if address != lldb.LLDB_INVALID_ADDRESS and not can_read(value, address):
        return UNAVAILABLE
    if value.GetError().Fail():
        # LLDB has no better sign that the compiler removed a variable.
        removed = "not available" in str(value.GetError())
        return "<optimized out>" if removed else UNAVAILABLE
    if kind.IsPointerType():
        return pointer_to_text(value, follow)
    if is_text_type(kind):
        return "%d %s" % (value.GetValueAsSigned(), value.GetValue())  # such as 120 'x'

    summary = value.GetSummary() or ""
    if summary.startswith("error: "):
        summary = ""  # LLDB does not know this version of the C++ library
    if summary.startswith('"'):
        return summary  # a char array or a std::string
    if value.GetValue() is not None:
        return value.GetValue()  # a number, a bool or an enum
    text = children_to_text(value, depth)
    return "%s %s" % (summary, text) if summary else text  # such as size=2 {4, 5}


def describe_variable(value, line, function, null_pointers):
    """Returns the text for one variable of a frame. line is where the frame is now.

    If it is a NULL pointer, it is also added to the null_pointers list.
    """
    # A local variable holds garbage until the program reaches its declaration. Arguments
    # always have a value, and so do static variables, which are stored in the program itself.
    is_argument = value.GetValueType() == lldb.eValueTypeVariableArgument
    place = value.GetTarget().ResolveLoadAddress(value.GetLoadAddress())
    can_be_unset = not is_argument and not place.GetSection().IsValid()
    declared = value.GetDeclaration().GetLine()
    name = value.GetName()
    if can_be_unset and declared > line:
        return NOT_SET

    if value.GetType().GetCanonicalType().IsReferenceType():
        if not can_read(value, value.GetValueAsUnsigned()):
            return UNAVAILABLE
        value = value.Dereference()  # int &x: show the int itself
    text = value_to_text(value)
    if len(text) > MAX_VALUE_LENGTH:
        text = text[:MAX_VALUE_LENGTH] + "... (cut)"
    text = text.encode("utf-8", "replace").decode("utf-8")  # the report must be valid UTF-8
    if can_be_unset and declared == line and text != UNAVAILABLE:
        # In "int x = f();" x has no value while f runs, but we cannot see that for sure.
        return text + " (maybe not set yet)"  # so we cannot be sure that it is NULL either
    if text == "0x0 (NULL)":  # only pointer_to_text() writes this
        kind = "Argument" if is_argument else "Pointer"
        null_pointers.append((kind, name, function))
    return text


def read_locals(frame, null_pointers):
    """Returns the frame's variables and arguments as {name: text}, or None if unknown."""
    if not frame.GetLineEntry().IsValid():
        return None  # no debug info
    line = line_number(frame)
    function = function_name(frame) or "unknown"
    result = {}
    block = frame.GetBlock()  # the innermost { } around the current line
    while block.IsValid():
        # The three True are: arguments, local variables and static variables.
        for value in block.GetVariables(frame, True, True, True, lldb.eNoDynamicValues):
            name = value.GetName()
            # Names with __ are made by the compiler. If two variables have the same name, the
            # inner one was found first, and it is the one the code uses.
            if name is None or name.startswith("__") or name in result:
                continue
            if len(result) == MAX_LOCALS:
                return result
            try:
                result[name] = describe_variable(value, line, function, null_pointers)
            except Exception:  # one strange variable must never stop the report
                result[name] = UNAVAILABLE
        block = block.GetParent()
    return result


def describe_frame(frame, null_pointers):
    """Returns the frame as it appears in the report. Adds its NULL pointers to the list."""
    position = frame.GetLineEntry()
    known = position.IsValid()  # False without debug info
    description = {
        "function": function_name(frame),
        "file": position.GetFileSpec().basename if known else None,
        "line": line_number(frame) if known else None,
    }
    variables = read_locals(frame, null_pointers)
    if variables is not None:
        description["locals"] = variables
    return description


def read_source_lines(path, crash_line):
    """Returns the source lines around the crash, with ">" on the crash line.

    Returns None if the source file cannot be read, for example because it was deleted.
    """
    shown = []
    found = False
    try:
        with open(path, encoding="utf-8", errors="replace") as file:
            for number, line in enumerate(file, start=1):
                if number > crash_line + LINES_AROUND:
                    break
                if number < crash_line - LINES_AROUND:
                    continue
                line = line.rstrip()
                if len(line) > MAX_LINE_LENGTH:
                    line = line[:MAX_LINE_LENGTH] + "... (cut)"
                found = found or number == crash_line
                shown.append((number, line))
    except OSError:
        return None
    if not found:
        return None  # the file is shorter now than when the program was built

    width = len(str(shown[-1][0]))  # so that 9 and 10 line up
    return "\n".join("%s %*d: %s" % (">" if number == crash_line else " ", width, number, line)
                     for number, line in shown)


def collect_frames(thread):
    """Walks up the call stack and keeps the user's own frames, closest to the crash first.

    Returns (frames, truncated, source_lines, null_pointers).
    - truncated is True if some frames were left out.
    - source_lines belongs to the first frame, and is None if it could not be read.
    - null_pointers has a (kind, variable, function) for each NULL pointer in the frames.
    """
    frames = []
    source_lines = None
    null_pointers = []
    without_lines = []  # used only if no frame has a line number
    truncated = True  # until we reach main or the end of the stack
    unfinished = False  # about the frame before this one
    # Do not ask for the number of frames: that is slow after endless recursion.
    for index in range(MAX_STEPS):
        frame = thread.GetFrameAtIndex(index)
        if not frame.IsValid():
            # A stack never really ends in the user's code, or outside every known file. Then
            # LLDB could not read the rest, for example because the program wrote over it.
            truncated = unfinished
            break
        unfinished = is_user_frame(frame) or not frame.GetModule().IsValid()
        if is_user_frame(frame):
            if len(frames) == MAX_FRAMES:
                break  # the list is full, and now we know that there are more
            if not frames:
                path = frame.GetLineEntry().GetFileSpec().fullpath
                source_lines = read_source_lines(path, line_number(frame))
            frames.append(describe_frame(frame, null_pointers))
        elif is_in_program(frame) and not frame.GetLineEntry().IsValid() and function_name(frame):
            # Without debug info we may still know the name of the user's function.
            without_lines.append(describe_frame(frame, null_pointers))
        if is_in_program(frame) and function_name(frame) == "main":
            truncated = False  # what called main is not the user's code
            break

    frames = frames or without_lines
    truncated = truncated or len(frames) > MAX_FRAMES
    return frames[:MAX_FRAMES], truncated, source_lines, null_pointers


def null_warnings(null_pointers):
    """Turns the NULL pointers that were found into warnings, closest to the crash first.

    They only say what is true. A NULL pointer is often fine, so they never say that it
    caused the crash.
    """
    warnings = []
    for kind, variable, function in null_pointers:
        text = "%s '%s' is NULL in function '%s'." % (kind, variable, function)
        if text in warnings:
            continue  # a function that calls itself is in the call stack many times
        if len(warnings) == MAX_NULL_WARNINGS:
            warnings.append("More pointers are NULL. Only the first %d are listed."
                            % MAX_NULL_WARNINGS)
            break
        warnings.append(text)
    return warnings


def crashed_thread(process):
    """Returns the thread that crashed."""
    for thread in process:
        if thread.GetStopReason() in (lldb.eStopReasonSignal, lldb.eStopReasonException):
            return thread
    return process.GetSelectedThread()


def build_report(process, signal_name, exit_code):
    """Returns the report as a dictionary."""
    if signal_name is None:
        return {"signal": None, "exit_code": exit_code}

    frames = []
    warnings = []
    source_lines = None
    if signal_name in CRASH_SIGNALS:
        frames, truncated, source_lines, null_pointers = collect_frames(crashed_thread(process))
        if not frames:
            warnings.append("No frames are listed: the call stack could not be read, or it has "
                            "none of the user's code.")
        elif truncated:
            warnings.append("Stack trace truncated: only the %d frames closest to the crash "
                            "are listed." % len(frames))
        for frame in frames:
            text = "At most %d variables are listed for %s()." % (MAX_LOCALS, frame["function"])
            if len(frame.get("locals", {})) == MAX_LOCALS and text not in warnings:
                warnings.append(text)
        try:
            warnings += null_warnings(null_pointers)
        except Exception as error:  # a report without these warnings is better than no report
            print("fixit: could not make the NULL warnings: %s" % error, file=sys.stderr)

    number = getattr(signal, signal_name, None)
    report = {
        "signal": signal_name,
        "raw_signal": None if number is None else int(number),
        "description": CRASH_SIGNALS.get(signal_name, "Stopped by " + signal_name),
        "debugger": "lldb",
        "crash_frame": frames[0] if frames else None,
        "frames": frames,
        "warnings": warnings,
    }
    if source_lines is not None:
        report["source_context"] = source_lines
    return report


def write_report(report, path):
    """Writes the whole report to a temporary file, then renames it.

    If LLDB is stopped halfway, the client never finds a half-written report.
    """
    temporary = path + ".tmp"
    with open(temporary, "w", encoding="utf-8") as file:
        json.dump(report, file, indent=2)
        file.write("\n")
    os.replace(temporary, path)


def collect(debugger):
    path = os.environ.get("FIXIT_OUT")
    if not path:
        raise RuntimeError("FIXIT_OUT must hold the path of the report")
    if os.path.exists(path):
        os.remove(path)  # so an old report is never mistaken for a new one

    debugger.SetAsync(False)  # makes Launch() and Continue() wait until the program stops
    debugger.HandleCommand("settings set target.unset-env-vars FIXIT_OUT")
    input_path = path + ".input"
    save_input(input_path)
    try:
        process, stack_top = start_program(debugger.GetSelectedTarget(), input_path)
        signal_name, exit_code = run_program(process, stack_top)
        write_report(build_report(process, signal_name, exit_code), path)
    finally:
        os.remove(input_path)


# LLDB calls this when it loads the file.
def __lldb_init_module(debugger, _names):
    try:
        collect(debugger)
    except Exception as error:  # without this, LLDB prints a long list of its own lines
        print("fixit: %s" % error, file=sys.stderr)
