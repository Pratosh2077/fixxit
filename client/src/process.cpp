#include "process.hpp"

#include <reproc++/reproc.hpp>

#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>

// Keep at most 1 MB of output, so a program that prints forever cannot fill the memory.
static const size_t MAX_OUTPUT_BYTES = 1024 * 1024;

static const std::chrono::seconds MAX_START_TIME(60);
static const std::chrono::milliseconds CHECK_EVERY(100);

// Knows when the time is up. The time only begins when has_started() returns true.
class TimeLimit {
public:
    TimeLimit(int seconds, const std::function<bool()> &has_started)
        : limit(seconds), has_started(has_started), started(!has_started),
          begin(Clock::now()), next_check(begin) {}

    std::chrono::milliseconds timeLeft() {
        auto now = Clock::now();
        if (!started && now >= next_check) {
            started = has_started() || now - begin >= MAX_START_TIME;
            now = Clock::now();
            begin = started ? now : begin;
            next_check = now + CHECK_EVERY;
        }
        auto left = started ? begin + limit - now : Clock::duration(limit);
        return std::max(std::chrono::duration_cast<std::chrono::milliseconds>(left),
                        std::chrono::milliseconds(0));
    }

    bool isOver() { return timeLeft().count() == 0; }

private:
    using Clock = std::chrono::steady_clock;
    std::chrono::seconds limit;
    std::function<bool()> has_started;
    bool started;
    Clock::time_point begin;
    Clock::time_point next_check;
};

// A pretend terminal has two ends: the program prints to one, and we read from the other.
struct Terminal {
    int ours = -1;
    int programs = -1;

    ~Terminal() {
        closeProgramsEnd();
        if (ours != -1) {
            close(ours);
        }
    }

    bool open() {
        ours = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
        if (ours == -1 || grantpt(ours) != 0 || unlockpt(ours) != 0) {
            return false;
        }
        programs = ::open(ptsname(ours), O_RDWR | O_NOCTTY | O_CLOEXEC);
        termios settings;
        if (programs == -1 || tcgetattr(programs, &settings) != 0) {
            return false;
        }
        settings.c_oflag &= ~OPOST; // do not turn "\n" into "\r\n"
        return tcsetattr(programs, TCSANOW, &settings) == 0;
    }

    void closeProgramsEnd() {
        if (programs != -1) {
            close(programs);
            programs = -1;
        }
    }

    // Reads until every program has closed its end, or until the time is up.
    template <typename Save>
    std::error_code readAll(TimeLimit &time_limit, Save save) {
        uint8_t bytes[4096];
        while (!time_limit.isOver()) {
            pollfd waiting = {ours, POLLIN, 0};
            if (poll(&waiting, 1, 100) <= 0) {
                continue; // nothing new in the last 100 ms
            }
            ssize_t size = read(ours, bytes, sizeof(bytes));
            if (size > 0) {
                save(bytes, static_cast<size_t>(size));
            } else if (size == 0 || errno != EINTR) {
                return {}; // the other end is closed
            }
        }
        return std::make_error_code(std::errc::timed_out);
    }
};

// The same, for a program that does not print to our pretend terminal.
template <typename Save>
static std::error_code readAll(reproc::process &process, TimeLimit &time_limit, Save save) {
    uint8_t bytes[4096];
    while (!time_limit.isOver()) {
        auto [events, poll_error] = process.poll(reproc::event::out, CHECK_EVERY);
        if (poll_error == std::errc::broken_pipe) {
            return {}; // the other end is closed
        }
        if (poll_error && poll_error != std::errc::timed_out) {
            return poll_error;
        }
        if (events == 0) {
            continue; // nothing new in the last 100 ms
        }
        auto [size, read_error] = process.read(reproc::stream::out, bytes, sizeof(bytes));
        if (read_error) {
            return read_error == std::errc::broken_pipe ? std::error_code() : read_error;
        }
        save(bytes, size);
    }
    return std::make_error_code(std::errc::timed_out);
}

ProcessResult runProcess(const std::vector<std::string> &command, const std::string &input_file,
                         int timeout_seconds,
                         const std::map<std::string, std::string> &extra_env, bool in_terminal,
                         const std::function<bool()> &has_started) {
    ProcessResult result;

    reproc::options options;
    if (input_file.empty()) {
        options.redirect.in.type = reproc::redirect::discard;
    } else {
        options.redirect.in.type = reproc::redirect::path_;
        options.redirect.in.path = input_file.c_str();
    }
    Terminal terminal;
    if (in_terminal) {
        if (!terminal.open()) {
            result.error = "could not open a pretend terminal";
            return result;
        }
        options.redirect.out.type = reproc::redirect::handle_;
        options.redirect.out.handle = terminal.programs;
    }
    options.redirect.err.type = reproc::redirect::stdout_; // errors and output in one text
    options.env.extra = extra_env;
    // Used when we leave this function while something is still running, for example a second
    // process that the user's program started. Without this, reproc waits for it forever.
    options.stop = {{reproc::stop::kill, reproc::milliseconds(0)}, {}, {}};

    TimeLimit time_limit(timeout_seconds, has_started);
    reproc::process process;
    std::error_code error = process.start(command, options);
    terminal.closeProgramsEnd(); // now only the program has it
    if (error) {
        if (error == std::errc::no_such_file_or_directory) {
            result.status = ProcessStatus::NotFound;
        }
        result.error = error.message();
        return result;
    }

    // Called with each piece of output. Extra output is read but thrown away.
    auto save_output = [&result](const uint8_t *bytes, size_t size) {
        size_t space_left = MAX_OUTPUT_BYTES - result.output.size();
        result.output.append(reinterpret_cast<const char *>(bytes), std::min(size, space_left));
    };

    // Read everything it prints until it ends or runs out of time.
    error = in_terminal ? terminal.readAll(time_limit, save_output)
                        : readAll(process, time_limit, save_output);
    if (!error) {
        auto [exit_code, wait_error] = process.wait(time_limit.timeLeft());
        error = wait_error;
        if (!error) {
            result.status = ProcessStatus::Finished;
            result.exit_code = exit_code;
            return result;
        }
    }

    // Ask it to stop, then force it if it does not listen.
    process.stop({{reproc::stop::terminate, reproc::milliseconds(2000)},
                  {reproc::stop::kill, reproc::milliseconds(2000)},
                  {}});
    if (error == std::errc::timed_out) {
        result.status = ProcessStatus::TimedOut;
    } else {
        result.error = error.message();
    }
    return result;
}
