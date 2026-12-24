#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

enum class ProcessStatus {
    Finished, // it ran and ended by itself
    NotFound, // the program is not installed
    TimedOut, // it took too long, so we stopped it
    Failed,   // it could not be run for another reason (see error)
};

struct ProcessResult {
    ProcessStatus status = ProcessStatus::Failed;
    int exit_code = -1; // only set when status is Finished
    std::string output; // what it printed (normal output and errors together)
    std::string error;  // only set when status is NotFound or Failed
};

// Runs command[0] with the rest as its arguments and waits for it to end.
// input_file is given to it as keyboard input. Empty means no input.
// extra_env holds environment variables to add to the ones Fixit already has.
// With in_terminal, it prints to a pretend terminal. Programs then print each line immediately,
// instead of keeping their text in memory, where a crash would lose it.
// has_started is for a debugger, which can need a long time before it starts the user's program.
// The time limit then only begins when has_started() returns true, or after 60 seconds.
ProcessResult runProcess(const std::vector<std::string> &command, const std::string &input_file,
                         int timeout_seconds,
                         const std::map<std::string, std::string> &extra_env = {},
                         bool in_terminal = false,
                         const std::function<bool()> &has_started = nullptr);
