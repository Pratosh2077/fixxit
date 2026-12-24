# Fixit

Fixit helps you when your C or C++ program crashes. It compiles your program, runs it in a
debugger and finds the line where it crashed. Then an AI explains the crash and suggests a fix.

Fixit works on Linux, macOS and Windows (with WSL2). It is for people aged 18 or older.

Here Fixit finds and fixes a crash in a linked list:

![Fixit in a terminal: it shows the crash in list.c, explains it, changes one line, and the fixed program runs](docs/fixit_demo.png)

Here is another small program with a bug, `null_deref_buggy.c`:

```c
#include <stdio.h>

int main(void) {
    int *p = NULL;
    printf("Setting value...\n");
    fflush(stdout);
    *p = 42;
    return 0;
}
```

This is what Fixit prints:

```text
$ fixit null_deref_buggy.c
Compiled null_deref_buggy.c with gcc
Your program printed:
Setting value...

Crash
  Segmentation fault (SIGSEGV)
  at null_deref_buggy.c:7 in main()
  Pointer 'p' is NULL in function 'main'.

Asking the AI. This can take a minute...

What went wrong
  The program tries to write to *p while p is NULL, causing a segmentation fault.

How to fix it
  Allocate memory for p before dereferencing it and check the allocation succeeded.

Changes
    #include <stdio.h>
  + #include <stdlib.h>

    int main(void) {
  ...
        printf("Setting value...\n");
        fflush(stdout);
  +     p = malloc(sizeof *p);
  +     if (p == NULL) {
  +         fprintf(stderr, "Memory allocation failed\n");
  +         return 1;
  +     }
        *p = 42;
  +     free(p);
        return 0;
    }

Saved as null_deref_buggy_fixed.c
Checking the fixed program...
The fixed program printed:
Setting value...

Result
  The fixed program ran without crashing.
  Check the changes above: not crashing does not always mean correct.

```

Under "Changes", `+` marks a line that was added and `-` a line that was removed. At the end, Fixit
runs the fixed program to check whether it still crashes. The AI's words and fixes can be different
each time.

The first time, Fixit also shows a privacy notice and asks before it sends anything. In a normal
terminal you also see colors and emoji.

Fixit never changes your file. It saves the fixed code in a new file, for example
`null_deref_buggy_fixed.c`.

## What you need

You need one of these:

- **Ubuntu 24.04 or newer** on a 64-bit Intel or AMD computer (x86_64), with gcc, g++ and gdb:

  ```bash
  sudo apt install build-essential gdb
  ```

- **A Mac** with Apple Silicon (M1 or newer) or an Intel processor, with Apple's command line tools:

  ```bash
  xcode-select --install
  ```

  Support for Intel processors is new. If something does not work there, please
  [tell us](https://github.com/Pratosh2077/fixxit/issues).

- **Windows with WSL2.** WSL2 runs Ubuntu inside Windows. Open PowerShell as administrator, run
  this command, and restart your computer if it asks you to:

  ```powershell
  wsl --install -d Ubuntu-24.04
  ```

  Then open Ubuntu from the Start menu, and do everything else there, exactly as on Ubuntu. Keep your
  programs in your Ubuntu home folder and not in `/mnt/c`, because that is much slower.

Fixit does not work on Windows without WSL2.

You also need an internet connection, because the AI does not run on your computer.

## Install, update and uninstall

First install the tools from [What you need](#what-you-need). Then install Fixit, or update it to the
newest version. You do not need `sudo`:

```bash
curl -fsSL https://raw.githubusercontent.com/Pratosh2077/fixxit/main/scripts/install.sh | bash
```

Fixit is installed to `~/.local/bin/fixit`. If your terminal cannot find `fixit` yet, the script
tells you what to do.

Uninstall Fixit:

```bash
curl -fsSL https://raw.githubusercontent.com/Pratosh2077/fixxit/main/scripts/install.sh | bash -s -- --uninstall
```

This does not delete Fixit's settings. They are in `~/.config/fixit`, and you can delete that
folder yourself.

## Options

```text
Usage: fixit [options] <file.c | file.cpp>

Options:
  --input FILE       Give FILE to your program as keyboard input
  --hint             Show a hint instead of the full fix
  --timeout SECONDS  Stop your program after this long (default 10)
  --server URL       Use a different Fixit server
  --no-color         Print without colors
  --yes              Send without asking first
  --version          Show the Fixit version
  --help             Show this help
```

### If your program reads input

You cannot type input while Fixit runs your program. Put the input in a file and use `--input`.
Without it, your program gets no input at all, so it may behave differently.

For example, if you normally type `4`:

```bash
echo 4 > input.txt
fixit --input input.txt buggy.c
```

## Limits

Fixit's server is free and shared, so it has limits:

- One network can send 10 requests a minute and 100 a day, and get at most 45 AI answers a day. One
  run of Fixit can use up to 3, because it asks again when a fix does not work.
- Everyone on the same Wi-Fi, for example in a hostel, can count as one network.
- If you reach a limit, Fixit says `too many requests` and when to try again.
- All users share one free AI plan. If it is used up, Fixit says that the AI is busy. Then try again
  later, or the next day.
- The daily limits reset at 00:00 UTC (5:30 AM in India).

## Privacy

- When your program crashes, Fixit sends your code, the values of your variables, the compiler's
  warnings, and details about the crash and your system to our server. Our server sends them to an
  AI (Groq).
- Fixit's server does not store your code. Groq has its own rules:
  [Your data at Groq](https://console.groq.com/docs/your-data).
- Fixit asks you before it sends anything. After you say yes once, it does not ask again, unless the
  privacy notice changes. To be asked again, delete the folder `~/.config/fixit`. With `--yes` it
  does not ask at all.
- Fixit runs the AI's fixed program on your computer to check it. If it does not work,
  Fixit sends it to the AI again with the new problem, at most 2 times.
- Do not use Fixit with passwords or secret code.
- Fixit is for people aged 18 or older.

## What Fixit can't do

- **It only helps with crashes.** If your program does not compile, you see the compiler's errors,
  but the AI does not explain them.
- **It does not find wrong answers.** If your program prints 5 instead of 6 but does not crash,
  Fixit cannot help.
- **"Ran without crashing" does not mean correct.** The AI can make mistakes. Read the changes and
  test the fixed program yourself.

## Build from source and run the tests

First install the tools. On Ubuntu:

```bash
sudo apt install build-essential gdb cmake git libssl-dev python3
```

On a Mac, you need Apple's command line tools and CMake, for example from [Homebrew](https://brew.sh):

```bash
xcode-select --install
brew install cmake
```

Download the code and build Fixit. The first build also downloads some libraries, so it needs
internet and takes a few minutes.

```bash
git clone https://github.com/Pratosh2077/fixxit.git
cd fixxit
cmake -S client -B build
cmake --build build --parallel 2
```

Try it on a copy of an example program. Fixit saves the fixed code next to the program, so use a
folder outside the project:

```bash
mkdir -p ~/fixit-test
cp tests/programs/null_deref_buggy.c ~/fixit-test
./build/fixit ~/fixit-test/null_deref_buggy.c
```

Run the tests of the client from the same folder:

```bash
ctest --test-dir build --output-on-failure --parallel 2
```

The other tests are for Ubuntu:

```bash
# The buggy example programs: does each one fail the way we expect?
./scripts/run_tests.sh

# The install script (it does not change your real home folder)
./scripts/test_install.sh

# The crash collector for GDB
python3 collector/tests/test_collect_gdb.py
```

The crash collector for Macs uses LLDB. You can test it on a Mac, and also on Ubuntu after
`sudo apt install lldb`:

```bash
python3 collector/tests/test_collect_lldb.py
```

## Team

- [Pratosh Kumar Veer](https://github.com/Pratosh2077): team lead, the C++ client, Mac support and releases
- [Bhavik Ranwa](https://github.com/bhavik-ranwa): test programs, display code, install script
- [Sai Jaideep Sure](https://github.com/Jaideep-Sure): the AI layer: prompts, hints and retries, the Groq and
  Gemma connections, and testing the fixes on the real AI
- [A. Hemal Reddy](https://github.com/HemalReddy): built the crash collector for GDB (Linux) and LLDB (macOS)
- [Harvansh Upadhyay](https://github.com/Harvansh10): server (request checks, rate limiting, deployment)

## License

Fixit uses the MIT license. See [LICENSE](LICENSE).

Fixit is built with [cpr](https://github.com/libcpr/cpr), [curl](https://curl.se),
[nlohmann/json](https://github.com/nlohmann/json) and
[reproc](https://github.com/DaanDeMeyer/reproc). Their licenses are in the release downloads.
