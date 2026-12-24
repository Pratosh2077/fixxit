# Fixit crash collector. GDB loads this file, it is not run with python3 directly:
#
#   FIXIT_OUT=/tmp/report.json gdb -batch -nx -x collector/fixit_collect_gdb.py --args ./buggy
#
# It runs the program, waits until it crashes or ends, and writes a JSON report to the
# path in FIXIT_OUT. The report format is described in docs/API.md.
import json
import os
import signal

import gdb  # only exists inside GDB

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

# Files in these places belong to the compiler or the system, not to the user.
SYSTEM_FOLDERS = ("/usr/include/", "/usr/lib/", "/include/c++/")

# The most frames to put in the report. Endless recursion can give over 260,000 frames, but
# they repeat, so the ones closest to the crash are enough. 30 frames are about 3 KB of JSON.
MAX_FRAMES = 30

# The most frames to look at, counting the library frames we skip. This keeps us fast even
# if the user's code is never found.
MAX_STEPS = 100

# Limits for variables, so that a huge array or function cannot give a huge report.
MAX_LOCALS = 30         # variables in one frame
MAX_ELEMENTS = 100      # array elements or characters that GDB reads from one value
FEW_ELEMENTS = 10       # the same, for the first try. See value_to_text()
MAX_VALUE_LENGTH = 200  # characters of text for one value

# The most NULL pointers to warn about, so that the warnings stay easy to read.
MAX_NULL_WARNINGS = 10

# Limits for the source lines in the report.
LINES_AROUND = 5       # lines shown before the crash line, and after it
MAX_LINE_LENGTH = 200  # characters of one source line

# Written instead of a value.
UNAVAILABLE = "<unavailable>"  # GDB could not read it
NOT_SET = "<not set yet>"      # the program had not reached its declaration


def stopped_by_sigtrap():
    """True if the program really received SIGTRAP.

    Debuggers use SIGTRAP for their own breakpoints, so GDB does not send a SignalEvent for
    it. We ask for the details of the last signal instead.
    """
    try:
        return int(gdb.parse_and_eval("$_siginfo.si_signo")) == signal.SIGTRAP
    except (gdb.error, AttributeError):
        return False  # this system does not have these details, or has no SIGTRAP


def run_program():
    """Runs the program until it crashes or ends. Returns (signal name, exit code).

    One of the two is always None.
    """
    result = {"signal": None, "exit_code": None}

    # GDB calls these two functions when something happens to the program.
    def on_stop(event):
        if isinstance(event, gdb.SignalEvent):
            result["signal"] = event.stop_signal
        elif not isinstance(event, gdb.BreakpointEvent) and stopped_by_sigtrap():
            result["signal"] = "SIGTRAP"

    def on_exit(event):
        # There is no exit code if a signal ended the program.
        result["exit_code"] = getattr(event, "exit_code", None)

    gdb.events.stop.connect(on_stop)
    gdb.events.exited.connect(on_exit)

    # Only stop for crashes. Other signals go straight to the program, as they would
    # without GDB, because it may handle them itself.
    gdb.execute("handle all nostop noprint pass", to_string=True)
    gdb.execute("handle " + " ".join(CRASH_SIGNALS) + " stop print", to_string=True)

    # The user's program must not see the report path.
    gdb.execute("unset environment FIXIT_OUT")
    # Showing a variable must never run the user's code.
    gdb.execute("set may-call-functions off")
    try:
        # Show long strings in full, also when we ask for only a few elements.
        gdb.execute("set print characters %d" % MAX_ELEMENTS)
    except gdb.error:
        pass  # GDB 13 and older do not have this setting
    gdb.execute("run")

    if result["signal"] is None and result["exit_code"] is None:
        # A signal such as SIGALRM ended the program without GDB stopping first.
        number = gdb.convenience_variable("_exitsignal")
        if number is None:
            raise gdb.GdbError("fixit: could not tell how the program ended")
        result["signal"] = signal.Signals(int(number)).name
    return result["signal"], result["exit_code"]


def is_user_frame(frame):
    """True if this frame is running code from the user's own source file."""
    if gdb.solib_name(frame.pc()) is not None:
        return False  # inside a shared library such as libc
    symtab = frame.find_sal().symtab
    if symtab is None:
        return False  # no debug info, so we do not know the source file
    path = symtab.fullname().replace("\\", "/")
    # C++ headers such as <vector> are compiled into the user's program.
    return not any(folder in path for folder in SYSTEM_FOLDERS)


def value_to_text(value):
    """Asks GDB for the text of a value, and cuts it if it is long.

    The limit for elements counts for every level. For a vector of vectors, GDB would read
    100 * 100 elements, which takes over a second, and we would then cut off nearly all of them.
    So we first ask for a few elements, and only ask for more if that text is short.
    """
    text = value.format_string(max_elements=FEW_ELEMENTS, max_depth=3)
    if len(text) <= MAX_VALUE_LENGTH:
        text = value.format_string(max_elements=MAX_ELEMENTS, max_depth=3)
    if len(text) > MAX_VALUE_LENGTH:
        text = text[:MAX_VALUE_LENGTH] + "... (cut)"
    return text


def is_null_pointer(value):
    """True if the value is a pointer (or a C++ reference to one) that holds address 0."""
    kind = value.type.strip_typedefs()  # a typedef can hide that a type is a pointer
    if kind.code in (gdb.TYPE_CODE_REF, gdb.TYPE_CODE_RVALUE_REF):
        return is_null_pointer(value.referenced_value())
    return kind.code == gdb.TYPE_CODE_PTR and not value.is_optimized_out and int(value) == 0


def pointer_to_text(pointer):
    """Returns the address, and also what the pointer points to when that is useful."""
    if is_null_pointer(pointer):
        return "0x0 (NULL)"
    text = value_to_text(pointer)
    target = pointer.type.strip_typedefs().target().strip_typedefs()
    if target.code in (gdb.TYPE_CODE_VOID, gdb.TYPE_CODE_FUNC) or target.sizeof <= 1:
        # Nothing to show: void *, a function, or a struct whose contents are not known here.
        # For a char * GDB already shows the string.
        return text
    try:
        return text + " -> " + value_to_text(pointer.dereference())
    except gdb.MemoryError:
        return text + " (cannot be read)"


def format_value(value):
    """Turns any C or C++ value into text."""
    code = value.type.strip_typedefs().code
    if code in (gdb.TYPE_CODE_REF, gdb.TYPE_CODE_RVALUE_REF):
        return format_value(value.referenced_value())  # int &x: show the int itself
    if code == gdb.TYPE_CODE_PTR and not value.is_optimized_out:
        return pointer_to_text(value)
    return value_to_text(value)


def describe_variable(frame, block, symbol, null_pointers):
    """Returns the text for one variable of a frame.

    If it is a NULL pointer, it is also added to the null_pointers list.
    """
    # A local variable holds garbage until the program reaches its declaration. Arguments
    # and static variables always have a value.
    can_be_unset = symbol.needs_frame and not symbol.is_argument
    current_line = frame.find_sal().line
    if can_be_unset and symbol.line > current_line:
        return NOT_SET
    try:
        value = frame.read_var(symbol, block)
        text = format_value(value)
        is_null = is_null_pointer(value)
    except Exception:  # GDB uses Python code from the C++ library here, which can fail in any way
        return UNAVAILABLE
    if can_be_unset and symbol.line == current_line:
        # In "int x = f();" x has no value while f runs, but we cannot see that for sure.
        return text + " (maybe not set yet)"  # so we cannot be sure that it is NULL either
    if is_null:
        kind = "Argument" if symbol.is_argument else "Pointer"
        null_pointers.append((kind, symbol.name, frame.name() or "unknown"))
    return text


def read_locals(frame, null_pointers):
    """Returns the frame's variables and arguments as {name: text}, or None if unknown."""
    try:
        block = frame.block()  # the innermost { } around the current line
    except RuntimeError:
        return None  # no debug info
    result = {}
    while block is not None:
        for symbol in block:
            wanted = symbol.is_variable or symbol.is_argument
            # Names with __ are made by the compiler. If two variables have the same name, the
            # inner one was found first, and it is the one the code uses.
            if not wanted or symbol.name.startswith("__") or symbol.name in result:
                continue
            if len(result) == MAX_LOCALS:
                return result
            result[symbol.name] = describe_variable(frame, block, symbol, null_pointers)
        if block.function is not None:
            break  # the next block outside is the whole file
        block = block.superblock
    return result


def describe_frame(frame, null_pointers):
    """Returns the frame as it appears in the report. Adds its NULL pointers to the list."""
    position = frame.find_sal()
    known = position.symtab is not None  # False without debug info
    description = {
        "function": frame.name(),
        "file": os.path.basename(position.symtab.filename) if known else None,
        "line": position.line if known else None,
    }
    variables = read_locals(frame, null_pointers)
    if variables is not None:
        description["locals"] = variables
    return description


def read_source_lines(position):
    """Returns the source lines around a position, with ">" on the line itself.

    Returns None if the source file cannot be read, for example because it was deleted.
    """
    shown = []
    found = False
    try:
        with open(position.symtab.fullname(), encoding="utf-8", errors="replace") as file:
            for number, line in enumerate(file, start=1):
                if number > position.line + LINES_AROUND:
                    break
                if number < position.line - LINES_AROUND:
                    continue
                line = line.rstrip()
                if len(line) > MAX_LINE_LENGTH:
                    line = line[:MAX_LINE_LENGTH] + "... (cut)"
                found = found or number == position.line
                shown.append((number, line))
    except OSError:
        return None
    if not found:
        return None  # the file is shorter now than when the program was built

    width = len(str(shown[-1][0]))  # so that 9 and 10 line up
    return "\n".join("%s %*d: %s" % (">" if number == position.line else " ", width, number, line)
                     for number, line in shown)


def collect_frames():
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
    frame = None
    try:
        frame = gdb.newest_frame()
        steps = 0
        while frame is not None and steps < MAX_STEPS:
            if is_user_frame(frame):
                if len(frames) == MAX_FRAMES:
                    break  # the list is full, and now we know that there are more
                if not frames:
                    source_lines = read_source_lines(frame.find_sal())
                frames.append(describe_frame(frame, null_pointers))
            elif (frame.name() is not None and frame.find_sal().symtab is None
                    and gdb.solib_name(frame.pc()) is None):
                # Without debug info we may still know the name of the user's function.
                without_lines.append(describe_frame(frame, null_pointers))
            frame = frame.older()  # the function that called this one
            steps += 1
    except (gdb.error, RuntimeError) as error:
        # Keep the frames we already have. Some are better than none.
        gdb.write("fixit: could not read the whole call stack: %s\n" % error, gdb.STDERR)

    frames = frames or without_lines
    truncated = frame is not None or len(frames) > MAX_FRAMES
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


def build_report(signal_name, exit_code):
    """Returns the report as a dictionary."""
    if signal_name is None:
        return {"signal": None, "exit_code": exit_code}

    frames = []
    warnings = []
    source_lines = None
    if signal_name in CRASH_SIGNALS:
        frames, truncated, source_lines, null_pointers = collect_frames()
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
            gdb.write("fixit: could not make the NULL warnings: %s\n" % error, gdb.STDERR)

    number = getattr(signal, signal_name, None)
    report = {
        "signal": signal_name,
        "raw_signal": None if number is None else int(number),
        "description": CRASH_SIGNALS.get(signal_name, "Stopped by " + signal_name),
        "debugger": "gdb",
        "crash_frame": frames[0] if frames else None,
        "frames": frames,
        "warnings": warnings,
    }
    if source_lines is not None:
        report["source_context"] = source_lines
    return report


def write_report(report, path):
    """Writes the whole report to a temporary file, then renames it.

    If GDB is stopped halfway, the client never finds a half-written report.
    """
    temporary = path + ".tmp"
    with open(temporary, "w", encoding="utf-8") as file:
        json.dump(report, file, indent=2)
        file.write("\n")
    os.replace(temporary, path)


def main():
    path = os.environ.get("FIXIT_OUT")
    if not path:
        raise gdb.GdbError("fixit: FIXIT_OUT must hold the path of the report")
    if os.path.exists(path):
        os.remove(path)  # so an old report is never mistaken for a new one

    signal_name, exit_code = run_program()
    write_report(build_report(signal_name, exit_code), path)


main()
