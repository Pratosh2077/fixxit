# Fixit contracts

The crash report format below is approved by the team. The server section (`GET /health`,
`POST /v1/fix`) is approved too.

## Crash report

Written by `collector/fixit_collect_gdb.py`, or `fixit_collect_lldb.py` on macOS, read by the client, and sent to the
server as `crash_report`.

### How it is made

GDB loads the collector, and the collector runs the program:

```bash
FIXIT_OUT=/tmp/report.json gdb -batch -nx -x collector/fixit_collect_gdb.py --args ./buggy
```

- `FIXIT_OUT` is the path of the report. The collector removes an old report at that path first.
- The program's keyboard input is GDB's own input.
- The report is written to `<FIXIT_OUT>.tmp` and then renamed, so it is always complete.
- The collector does not limit the time. The client stops GDB when time runs out.

GDB does not work on macOS, so there LLDB does the same:

```bash
FIXIT_OUT=/tmp/report.json lldb --batch --no-lldbinit --source-quietly \
    -o "command script import collector/fixit_collect_lldb.py" ./buggy
```

- The report has the same format, with `"debugger": "lldb"`. A few values look different, see "Variables".
- The program's keyboard input is LLDB's own input. LLDB reads all of it before the program starts.
- LLDB prints its own messages in between what the program prints.
- A program that is ended by SIGKILL is reported as exit code 9.

### The program crashed

This is the report for a crash inside `strcpy`:

```json
{
  "signal": "SIGSEGV",
  "raw_signal": 11,
  "description": "Segmentation fault",
  "debugger": "gdb",
  "crash_frame": {
    "function": "save_name",
    "file": "library_crash_buggy.c",
    "line": 16,
    "locals": { "id": "3", "name": "0x555555556029 \"Meera\"" }
  },
  "frames": [
    {
      "function": "save_name",
      "file": "library_crash_buggy.c",
      "line": 16,
      "locals": { "id": "3", "name": "0x555555556029 \"Meera\"" }
    },
    { "function": "main", "file": "library_crash_buggy.c", "line": 27, "locals": {} }
  ],
  "warnings": [],
  "source_context": "  15: {\n> 16:     strcpy(find_slot(id), name);\n  17:     printf(...);"
}
```

(`source_context` is shortened here. The real one has up to 11 lines.)

| Field | Type | Can be null? | Meaning |
|---|---|---|---|
| `signal` | string | only when there was no crash | Signal name |
| `raw_signal` | number | yes | Signal number on this computer, null if unknown |
| `description` | string | no | The signal in plain words |
| `debugger` | string | no | `"gdb"`, or `"lldb"` on macOS |
| `crash_frame` | object | yes | Where the user's code was when it crashed |
| `crash_frame.function` | string | yes | Function name. C++ names include the class, e.g. `Shape::report` |
| `crash_frame.file` | string | yes | File name without its folder |
| `crash_frame.line` | number | yes | Line number, starting at 1 |
| `crash_frame.locals` | object | no, but can be missing | The function's variables and arguments, see below |
| `frames` | list | no, but can be empty | The call stack. Each item has the same fields as `crash_frame` |
| `warnings` | list of strings | no, but can be empty | Things the reader should know about this report |
| `source_context` | string | no, but can be missing | The source lines around the crash, see below |

Rules for checking a crash report:

- Every field in the table is always written after a crash, except `locals` and
  `source_context`. "Can be null" means the field is there with the value `null`, not that it
  is missing.
- `signal`, `description`, `debugger`, `frames` and `warnings` always have a real value.
- Compare `signal` (`"SIGSEGV"`), not `raw_signal`. The numbers differ between Linux and macOS.
- Ignore fields you do not know, because later versions add more.

`crash_frame` is the frame closest to the crash that belongs to the **user's own code**. If the
program crashes inside `strcpy`, it is the line that called `strcpy`.

### The call stack

- `frames` starts at the crash and goes towards `main`. The first item is always `crash_frame`.
- Only the user's own code is listed. Frames in libraries and C++ system headers are left out, so
  two neighbours in the list did not always call each other directly.
- A function that calls itself is listed once per call. These are not duplicates.
- At most 30 frames are listed (`MAX_FRAMES` in the collector). Endless recursion can give over
  260,000 frames. They repeat, so the ones closest to the crash are kept, and `main` may be missing.
- The collector looks at no more than 100 frames in total, counting library frames (`MAX_STEPS`).
- If frames were left out because of a limit, or the stack could not be read to the end,
  `warnings` contains:

```json
["Stack trace truncated: only the 30 frames closest to the crash are listed."]
```

The number is how many frames are in the list. Show this text to people, but do not search it for
exact words, because it may change.

### Variables

`locals` maps each variable name to its value: `{ "count": "10", "p": "0x0 (NULL)" }`.

- **Function arguments are in `locals` too.** There is no separate field for them.
- **Values are always strings**, as the debugger shows them. They are for people and the AI to read, so do
  not turn them back into numbers.
- `locals` is missing if the program was built without `-g`. It is `{}` if the function has no
  variables.
- Global variables are not included. If two variables have the same name, only the inner one is.

| Kind of value | Example |
|---|---|
| Number, character | `10`, `36.5`, `120 'x'` |
| Text | `"Fixit"`, or `0x555555556029 "Meera"` for a `char *` |
| NULL pointer | `0x0 (NULL)` |
| Other pointer | `0x7fffffff8030 -> {value = 3, next = 0x0}`: the address and what is there |
| Pointer to memory that does not belong to the program | `0xe0000000dd (cannot be read)` |
| Array, struct | `{1, 2, 3}`, `{value = 3, next = 0x0}` |
| The debugger could not read it | `<unavailable>` |
| Removed by the compiler (`-O2`) | `<optimized out>` |
| Declared below the current line, so it has no value yet | `<not set yet>` |
| Declared on the current line, e.g. `int x = f();` | `32767 (maybe not set yet)` |

Limits: one value is cut after about 200 characters and ends in `... (cut)`. One frame has at most 30
variables, and then `warnings` says `At most 30 variables are listed for main().`

A variable that was declared without a value (`int count;`) shows whatever was in memory. The
collector cannot tell that this is garbage.

Some values look a little different on macOS, where LLDB reads them:

| | GDB | LLDB |
|---|---|---|
| C++ container | `std::vector of length 2, capacity 2 = {4, 5}` | `size=2 {4, 5}` |
| Unreadable `char *` | `0x10 <error: Cannot access memory at address 0x10>` | `0x10 (cannot be read)` |
| Many equal elements | `{0 <repeats 500 times>}` | `{0, 0, 0, 0, ... (cut)` |

### Source lines

`source_context` is one string with the lines around the crash in `crash_frame`, up to 5 before and
5 after. Each line has its number, and `>` marks the crash line:

```
   9:     int *p = NULL;
> 10:     *p = 42;
  11:     return 0;
```

- The lines come from the file on disk, so they are only right if it was not changed after compiling.
- A line longer than 200 characters is cut and ends in `... (cut)`.
- `source_context` is missing if `crash_frame` is null, there is no line number, or the file could
  not be read.

### Warnings

`warnings` is a list of sentences for people and the AI to read. Do not search them for exact
words, because the text may change. The list is `[]` if there is nothing to say.

| Warning | When |
|---|---|
| `Pointer 'p' is NULL in function 'main'.` | A variable in `frames` is a NULL pointer |
| `Argument 'buffer' is NULL in function 'process'.` | The same, for a function argument |
| `More pointers are NULL. Only the first 10 are listed.` | There were more than 10 |
| `Stack trace truncated: ...` | Some frames were left out, see "The call stack" |
| `At most 30 variables are listed for main().` | Some variables were left out |
| `No frames are listed: ...` | `frames` is empty after a crash: the call stack could not be read, or it has none of the user's code |

**Warnings are facts, not a diagnosis.** A NULL pointer is often fine, for example at the end of a
linked list. The warning does not say that the pointer caused the crash.

- NULL warnings start with the function closest to the crash. The same sentence is never repeated,
  so a function that calls itself gives one warning per variable, not one per call.
- There is no NULL warning if the value is `<unavailable>`, `<optimized out>` or may not be set yet,
  or if the pointer is inside a struct or an array.
- Missing information gets no warning, because the report already shows it: `<unavailable>`, a null
  `file` or a null `line`.

### The program ended by itself

Only these two fields are written. `exit_code` can be any exit code, not only 0.

```json
{ "signal": null, "exit_code": 0 }
```

### When something is missing

| Situation | Result |
|---|---|
| Built without `-g` | `file` and `line` are null, `locals` and `source_context` are missing, `function` is set if GDB knows it |
| Source file was moved or deleted | Normal report without `source_context`. The file name and line are stored in the program |
| No user code found on the call stack | `crash_frame` is null, `frames` is empty |
| A signal such as SIGALRM ended the program | `signal` is set, `crash_frame` is null, `frames` is empty |
| The program handles a crash signal itself, e.g. SIGTRAP | Still reported as a crash |
| Time ran out, or GDB could not start the program | **No report file.** The client must check that it exists |

There is no `mode` field. Fix or hint is chosen by `mode` in the `POST /v1/fix` request.

`server/src/types.ts` is being updated to match this format separately.

## Server

`server/src/` has the routes, checks and limits. The AI answer comes from `server/src/ai/`.
The client sends and receives JSON (`Content-Type: application/json`).

### `GET /health`

Shows that the server is running. Always returns 200:

```json
{ "status": "ok" }
```

### `POST /v1/fix`

#### Request

```json
{
  "language": "c",
  "source": "#include <stdio.h>\nint main(void) {\n    int *p = NULL;\n    *p = 42;\n    return 0;\n}\n",
  "crash_report": { "signal": "SIGSEGV", "...": "see Crash report" },
  "compiler_output": "",
  "mode": "fix",
  "platform": "linux",
  "client_version": "0.1.0"
}
```

| Field | Type | Allowed values | Meaning |
|---|---|---|---|
| `language` | string | `"c"` or `"cpp"` | Language of `source` |
| `source` | string | at most 50 KB | The user's whole source file |
| `crash_report` | object | a crash report whose `signal` is **not null** | The collector's report, exactly as described in [Crash report](#crash-report) |
| `compiler_output` | string | any text | What the compiler printed, as plain text. `""` if it printed nothing. The client may shorten very long output |
| `mode` | string | `"fix"`, `"hint"` or `"retry"` | Ask for a full fix, only a hint, or a new fix because the last one failed (see [Retry mode](#retry-mode)) |
| `platform` | string | `"linux"` or `"macos"` | The user's operating system |
| `client_version` | string | any text, e.g. `"0.1.0"` | The client's version |

- All fields in this table are required in every mode. None can be null.
- 50 KB means 51,200 bytes of `source` in UTF-8.
- Unknown fields are ignored, so a newer client can send extra fields to an older server. The same
  applies to unknown fields inside `crash_report`.
- A report from a program that ended by itself (`{"signal": null, ...}`) is rejected with 400.
  There is nothing to fix.

#### Retry mode

The client sends `"mode": "retry"` when the corrected code from the last answer did not work. It
sends at most two retries for one program.

```json
{
  "language": "c",
  "source": "...the user's original code...",
  "crash_report": { "signal": "SIGSEGV", "...": "see Crash report" },
  "compiler_output": "fixed.c:5:5: error: expected ';' before 'return'",
  "mode": "retry",
  "platform": "linux",
  "client_version": "0.1.0",
  "previous_code": "...the corrected code that failed...",
  "problem": "compile",
  "attempt": 1
}
```

When `mode` is `"retry"`, these three fields are also required:

| Field | Type | Allowed values | Meaning |
|---|---|---|---|
| `previous_code` | string | at most 50 KB (51,200 bytes in UTF-8) | The corrected code that failed |
| `problem` | string | `"crash"`, `"compile"` or `"timeout"` | What went wrong with `previous_code`: it still crashed, it did not compile, or it ran out of time |
| `attempt` | number | `1` or `2` | Which retry this is |

In retry mode, the other fields mean:

- `source` is still the user's **original** code, not `previous_code`.
- `crash_report` is still required, and it must be a crash (`signal` is not null):
  - for `"crash"`, it is the **new** crash, from running `previous_code`;
  - for `"compile"` and `"timeout"`, it is the **original** crash. Its line numbers refer to
    `source`, not `previous_code`.
- `compiler_output` is what the compiler printed for `previous_code`. For `"compile"`, these are
  the errors.

When `mode` is not `"retry"`, `previous_code`, `problem` and `attempt` are ignored, like any
unknown field.

#### Response (200)

```json
{
  "explanation": "Line 4 writes to address 0 because p is NULL.",
  "fix": "Point p at a real int before writing to it.",
  "corrected_code": "#include <stdio.h>\nint main(void) {\n    int x = 0;\n    int *p = &x;\n    *p = 42;\n    return 0;\n}\n",
  "provider": "gemini"
}
```

| Field | Type | Meaning |
|---|---|---|
| `explanation` | string | What went wrong, in plain words |
| `fix` | string | What to change |
| `corrected_code` | string | The whole corrected program, as plain code with no Markdown fences (no ` ``` `) |
| `provider` | string | Which AI answered: `"gemini"` or `"groq"` (and `"mock"` in local tests with `ALLOW_MOCK=true` and no AI keys) |

In hint mode, `fix` holds the hint and `corrected_code` is `""`.

#### Errors

Every error has the same shape:

```json
{ "error": "source is larger than 50 KB" }
```

The text is for people. Show it, but do not search it for exact words, because it may change. Use
the status code to decide what to do.

| Status | When |
|---|---|
| 400 | The body is not valid JSON, a field is missing or has the wrong type or value, or `crash_report.signal` is null |
| 413 | `source` or `previous_code` is over 50 KB, or the whole request is over 512 KB (524,288 bytes) |
| 429 | Too many requests: more than 10 a minute or 100 a day from one IP address, or more than 45 Groq answers a day from one IP address when the server has no Gemini key (with a Gemini key, Gemma answers instead). These numbers are settings and can change. The `Retry-After` header says how many seconds to wait |
| 503 | The AI is unavailable (every provider failed). Try again later |
| 500 | Unexpected server error. The message never contains details |
