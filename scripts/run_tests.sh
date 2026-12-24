#!/usr/bin/env bash
#
# run_tests.sh - compile and run every buggy test program, and check that it
# fails the way its _info.txt file says it should.
# With --fixit it tests Fixit instead: can Fixit repair the programs that crash?
#
# Usage (from the repo root):
#   ./scripts/run_tests.sh [--dir <programs folder>] [--timeout <seconds>] [--csv <file>] [test name]
#
#   ./scripts/run_tests.sh --fixit <program> [--server <address>] [--pause <seconds>]
#                          [--keep <folder>] [--dir <programs folder>] [--csv <file>] [test name]
#
# --csv also saves the results in a CSV file, one row per test.
# --fixit runs this fixit on every program with the category "crash".
# --server is the server that fixit asks. Without it, fixit uses its normal server.
# --pause is the wait between two programs (default 7), because the server has a rate limit.
# --keep saves what fixit printed and the fixed files in this folder, so we can read them.
#
# Exit code: 0 = all passed, 1 = at least one test failed, 2 = could not start
# With --fixit: 0 = fixit always did its job, even if the AI fixed nothing,
#               1 = at least one "no answer", "crash missed" or "fixit error", 2 = could not start

programs_dir="tests/programs"
time_limit=5
timeout_given=no
only_test=""
csv_file=""
fixit=""
server=""
pause=""
keep_dir=""
fixit_limit=300    # stop fixit after 5 minutes

usage() {
    echo "Usage: $0 [--dir <programs folder>] [--timeout <seconds>] [--csv <file>] [test name]"
    echo "       $0 --fixit <program> [--server <address>] [--pause <seconds>] [--keep <folder>]"
    echo "           [--dir <programs folder>] [--csv <file>] [test name]"
}

# Print an error message and stop. Exit code 2 means "the script could not start".
stop() {
    echo "Error: $1" >&2
    exit 2
}

# ---------- Read the options ----------
while [ $# -gt 0 ]; do
    case "$1" in
        --dir)
            [ $# -ge 2 ] || stop "--dir needs a folder"
            programs_dir="$2"
            shift 2
            ;;
        --timeout)
            [ $# -ge 2 ] || stop "--timeout needs a number of seconds"
            time_limit="$2"
            timeout_given=yes
            shift 2
            ;;
        --csv)
            # A value that starts with "-" is the next option, not a file name.
            [[ $# -ge 2 && -n "$2" && "$2" != -* ]] || stop "--csv needs a file name"
            csv_file="$2"
            shift 2
            ;;
        --fixit)
            [[ $# -ge 2 && -n "$2" && "$2" != -* ]] || stop "--fixit needs the fixit program"
            fixit="$2"
            shift 2
            ;;
        --server)
            [[ $# -ge 2 && "$2" =~ ^https?://. ]] ||
                stop "--server needs an address that starts with http:// or https://"
            server="$2"
            shift 2
            ;;
        --pause)
            [[ $# -ge 2 && "$2" =~ ^[0-9]+$ ]] || stop "--pause needs a whole number of seconds"
            pause="$2"
            shift 2
            ;;
        --keep)
            [[ $# -ge 2 && -n "$2" && "$2" != -* ]] || stop "--keep needs a folder"
            keep_dir="$2"
            shift 2
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        -*)
            usage >&2
            stop "unknown option: $1"
            ;;
        *)
            [ -z "$only_test" ] || stop "give only one test name"
            only_test="$1"
            shift
            ;;
    esac
done

# ---------- Check that we can start ----------
if [ -z "$fixit" ]; then
    [ -z "$server$pause$keep_dir" ] || stop "--server, --pause and --keep only work with --fixit"
else
    [ "$timeout_given" = "no" ] || stop "--timeout does not work with --fixit"
    # We start fixit from another folder, so we need its full path.
    fixit_path="$(command -v -- "$fixit")"
    [[ -f "$fixit_path" && -x "$fixit_path" ]] || stop "not a program we can run: $fixit"
    fixit="$(cd "$(dirname "$fixit_path")" && pwd)/$(basename "$fixit_path")"
    # Old files in this folder could be mistaken for new results.
    if [ -e "$keep_dir" ]; then
        [ -d "$keep_dir" ] || stop "not a folder: $keep_dir"
        [ -z "$(ls -A "$keep_dir")" ] || stop "the --keep folder is not empty: $keep_dir"
    fi
fi
pause="${pause:-7}"
[ -d "$programs_dir" ] || stop "folder not found: $programs_dir"
# 0 is refused because "timeout 0" means "no time limit".
[[ "$time_limit" =~ ^[1-9][0-9]*$ ]] || stop "--timeout must be a whole number above 0"
for tool in gcc g++ timeout; do
    command -v "$tool" > /dev/null || stop "$tool is not installed"
done

# Everything we create goes in this temp folder, which is removed at the end.
temp_dir="$(mktemp -d)" || stop "could not make a temp folder"
trap 'rm -rf "$temp_dir"' EXIT
mkdir "$temp_dir/run"

# Turn address randomization off, so programs that read leftover memory
# (uninit_crash) behave the same way every time.
no_random=(setarch "$(uname -m)" -R)
if [ -z "$fixit" ] && ! "${no_random[@]}" true 2> /dev/null; then
    echo "Warning: setarch does not work here, so uninit_crash results may change between runs"
    no_random=()
fi

ulimit -c 0    # the crashes are expected, so do not save core dump files

# ---------- Helper functions ----------

# get_value <info file> <key>: print the text after "key:", without outer spaces.
get_value() {
    grep -m 1 "^$2:" "$1" | cut -d ':' -f 2- | tr -d '\r' | sed 's/^ *//; s/ *$//'
}

# describe_exit <exit code>: turn an exit code into a signal name.
# A program killed by signal number n gives the exit code 128 + n.
describe_exit() {
    local signal_name
    if [ "$1" -eq 124 ]; then
        echo "timeout"
    elif [ "$1" -gt 128 ] && signal_name="$(kill -l $(($1 - 128)) 2> /dev/null)"; then
        echo "SIG$signal_name"
    else
        echo "exit code $1"
    fi
}

# signal_matches <actual> <expected>: expected can be "X" or "X or Y".
signal_matches() {
    local rest="$2 or "
    while [ -n "$rest" ]; do
        [ "$1" = "${rest%% or *}" ] && return 0    # compare with the first choice
        rest="${rest#* or }"                       # then remove it from the list
    done
    return 1
}

# run_program <program>: run it with the time limit. Its input is $temp_dir/input.
# It runs inside the temp folder so it can never create files in the repo.
# 2> /dev/null also hides bash's own "Segmentation fault" messages.
run_program() {
    {
        (cd "$temp_dir/run" &&
            timeout -k 2 "$time_limit" "${no_random[@]}" "$1" < "$temp_dir/input" > /dev/null)
    } 2> /dev/null
}

# format_seconds <hundredths of a second>: print 1234 as 12.34. We only use whole numbers
# here, because with decimals some languages would print a comma instead of a dot.
format_seconds() {
    printf '%d.%02d' $(($1 / 100)) $(($1 % 100))
}

# csv_field <text>: print the text the way a CSV file needs it. Text with a comma
# or a double quote goes inside double quotes, and each quote in it is doubled.
csv_field() {
    local text="$1" quote='"'
    if [[ "$text" == *,* || "$text" == *"$quote"* ]]; then
        text="$quote${text//$quote/$quote$quote}$quote"
    fi
    printf '%s' "$text"
}

passed=0
failed=0
categories=()               # the categories we have seen, in order
declare -A category_passed  # category -> number of tests that passed
declare -A category_total   # category -> number of tests

# report <PASS or FAIL> <name> <language> <category> <expected> <actual> [seconds]
# Leave out the seconds if the program was not run.
report() {
    local result="$1" name="$2" language="$3" category="$4"
    local expected="$5" actual="$6" seconds="${7:-}"
    local row="${category:-(none)}"    # the table needs a name for every row

    printf '%-4s  %-26s expected: %-20s actual: %s\n' "$result" "$name" "$expected" "$actual"

    if [ -z "${category_total[$row]:-}" ]; then
        categories+=("$row")
        category_total[$row]=0
        category_passed[$row]=0
    fi
    category_total[$row]=$((${category_total[$row]} + 1))
    if [ "$result" = "PASS" ]; then
        passed=$((passed + 1))
        category_passed[$row]=$((${category_passed[$row]} + 1))
    else
        failed=$((failed + 1))
    fi

    if [ -n "$csv_file" ]; then
        printf '%s,%s,%s,%s,%s,%s,%s\n' "$(csv_field "$name")" "$(csv_field "$language")" \
            "$(csv_field "$category")" "$(csv_field "$expected")" "$(csv_field "$actual")" \
            "$result" "$seconds" >> "$csv_file" || stop "cannot write to $csv_file"
    fi
}

# print_scoreboard: print a table with one row per category.
print_scoreboard() {
    local category width=14
    for category in "${categories[@]}"; do    # make room for the longest name
        [ "${#category}" -le "$width" ] || width=${#category}
    done
    printf '%-*s  %6s  %5s\n' "$width" "Category" "Passed" "Total"
    for category in "${categories[@]}"; do
        printf '%-*s  %6d  %5d\n' "$width" "$category" \
            "${category_passed[$category]}" "${category_total[$category]}"
    done
}

# run_test <info file>: do one complete test and report the result.
run_test() {
    local info="$1" name language category expected_signal input
    local source expected actual compiled result=FAIL
    local program="$temp_dir/program"
    local compiler exit_code start end hundredths seconds

    name="$(get_value "$info" name)"
    language="$(get_value "$info" language)"
    category="$(get_value "$info" category)"
    expected_signal="$(get_value "$info" expected_signal)"
    input="$(get_value "$info" input)"

    # What should happen?
    case "$category" in
        crash)         expected="$expected_signal" ;;
        hang)          expected="timeout" ;;
        no_crash)      expected="exit code 0" ;;
        compile_error) expected="compile error" ;;
        *)
            report FAIL "$name" "$language" "$category" "?" "unknown category '$category' in $info"
            return
            ;;
    esac

    # Which file, and which compiler?
    case "$language" in
        c)   source="$programs_dir/${name}_buggy.c";   compiler=(gcc) ;;
        cpp) source="$programs_dir/${name}_buggy.cpp"; compiler=(g++ -std=c++17) ;;
        *)
            report FAIL "$name" "$language" "$category" "$expected" "unknown language '$language' in $info"
            return
            ;;
    esac
    # Without this check, a missing file would look like a real compile error.
    if [ ! -f "$source" ]; then
        report FAIL "$name" "$language" "$category" "$expected" "source file not found: $source"
        return
    fi

    # Compile. The compiler's messages are saved, and shown only if we need them.
    rm -f "$program"
    if "${compiler[@]}" -g -O0 -fno-omit-frame-pointer "$source" -o "$program" \
        2> "$temp_dir/compiler_messages"; then
        compiled=yes
    else
        compiled=no
    fi

    if [ "$category" = "compile_error" ]; then
        if [ "$compiled" = "no" ]; then
            report PASS "$name" "$language" "$category" "$expected" "compile error"
        else
            report FAIL "$name" "$language" "$category" "$expected" "it compiled"
        fi
        return
    fi
    if [ "$compiled" = "no" ]; then
        report FAIL "$name" "$language" "$category" "$expected" "compile error"
        sed 's/^/      /' "$temp_dir/compiler_messages"
        return
    fi

    # Prepare the input. An empty file works the same as /dev/null.
    if [ "$input" = "none" ]; then
        : > "$temp_dir/input"
    else
        printf '%s\n' "$input" > "$temp_dir/input"
    fi

    # Run it and measure the time.
    start="$(date +%s%N)"    # nanoseconds
    run_program "$program"
    exit_code=$?
    end="$(date +%s%N)"
    hundredths=$(((end - start + 5000000) / 10000000))    # + half of one, to round
    seconds="$(format_seconds "$hundredths")"

    # Compare.
    actual="$(describe_exit "$exit_code")"
    if signal_matches "$actual" "$expected"; then
        result=PASS
    fi
    report "$result" "$name" "$language" "$category" "$expected" "$actual" "$seconds"
}

# ---------- Helper functions for --fixit ----------

fixit_results=("no crash" "still crashes" "does not compile" "too slow"
    "crash missed" "no answer" "fixit error")
declare -A result_count    # result -> number of programs
declare -A result_time     # result -> their total time, in hundredths of a second

# find_crash_tests: keep only the crash tests in info_files. Everything is checked
# before the first run, so a mistake in the last test does not waste the others.
find_crash_tests() {
    local info name language crash_files=()
    for info in "${info_files[@]}"; do
        [ "$(get_value "$info" category)" = "crash" ] || continue
        name="$(get_value "$info" name)"
        language="$(get_value "$info" language)"
        [[ "$language" = "c" || "$language" = "cpp" ]] ||
            stop "unknown language '$language' in $info"
        [ -f "$programs_dir/${name}_buggy.$language" ] ||
            stop "source file not found: $programs_dir/${name}_buggy.$language"
        crash_files+=("$info")
    done
    if [ "${#crash_files[@]}" -eq 0 ]; then
        [ -z "$only_test" ] || stop "'$only_test' is not a crash test, and --fixit only uses those"
        stop "no crash tests in $programs_dir"
    fi
    info_files=("${crash_files[@]}")
}

# end_leftovers: when fixit is stopped, the debugger and the buggy program can stay
# behind. Their command contains the name of our temp folder, so we can find them.
end_leftovers() {
    pkill -KILL -f "$temp_dir/"
}

# run_fixit <folder> <fixit options>: run fixit in this folder, with the time limit.
# TMPDIR puts fixit's own temp files in our temp folder, so they are always removed.
# --foreground lets Ctrl+C reach fixit.
run_fixit() {
    local folder="$1"
    shift
    {
        (cd "$folder" && TMPDIR="$temp_dir/run" timeout --foreground -k 10 "$fixit_limit" \
            "$fixit" "$@" < /dev/null > "$temp_dir/fixit_output" 2>&1)
    } 2> /dev/null
}

# test_fixit <info file>: run fixit on one program and report the result.
test_fixit() {
    local info="$1" name language input folder source fixed result
    local options=(--yes --no-color) exit_code start end hundredths seconds

    name="$(get_value "$info" name)"
    language="$(get_value "$info" language)"
    input="$(get_value "$info" input)"

    # Fixit sends the file name to the AI, and our names give the bug away
    # (null_deref_buggy.c). So fixit only gets to see a copy called program.c.
    folder="$(mktemp -d "$temp_dir/XXXXXX")" || stop "could not make a temp folder"
    source="program.$language"
    fixed="$folder/program_fixed.$language"
    cp "$programs_dir/${name}_buggy.$language" "$folder/$source" || stop "could not copy $name"

    if [ "$input" != "none" ]; then
        printf '%s\n' "$input" > "$temp_dir/input"
        options+=(--input "$temp_dir/input")
    fi
    [ -z "$server" ] || options+=(--server "$server")

    start="$(date +%s%N)"    # nanoseconds
    run_fixit "$folder" "${options[@]}" "$source"
    exit_code=$?
    end="$(date +%s%N)"
    hundredths=$(((end - start + 5000000) / 10000000))    # + half of one, to round
    seconds="$(format_seconds "$hundredths")"
    end_leftovers

    case "$exit_code" in
        0)   if [ -f "$fixed" ]; then result="no crash"; else result="crash missed"; fi ;;
        1)   result="no answer" ;;
        3)   result="still crashes" ;;
        4)   result="does not compile" ;;
        5)   result="too slow" ;;
        124) result="no answer" ;;    # stopped at the time limit
        *)   result="fixit error" ;;
    esac
    # 137 = killed. After the time limit, that was timeout, because fixit did not listen.
    if [[ "$exit_code" -eq 137 && "$hundredths" -ge $((fixit_limit * 100)) ]]; then
        result="no answer"
    fi

    printf '%-16s  %-26s %7s s\n' "$result" "$name" "$seconds"
    result_count[$result]=$((${result_count[$result]:-0} + 1))
    result_time[$result]=$((${result_time[$result]:-0} + hundredths))

    if [ -n "$csv_file" ]; then
        printf '%s,%s,%s,%s\n' "$(csv_field "$name")" "$language" "$result" "$seconds" \
            >> "$csv_file" || stop "cannot write to $csv_file"
    fi
    if [ -n "$keep_dir" ]; then
        cp "$temp_dir/fixit_output" "$keep_dir/${name}_output.txt" || stop "cannot write to $keep_dir"
        if [ -f "$fixed" ]; then
            cp "$fixed" "$keep_dir/${name}_fixed.$language" || stop "cannot write to $keep_dir"
        fi
    fi
    rm -rf "$folder"
}

# print_fixit_table: print how often we got each result, and the average time.
print_fixit_table() {
    local result count average
    printf '%-16s  %5s  %15s\n' "Result" "Count" "Average seconds"
    for result in "${fixit_results[@]}"; do
        count="${result_count[$result]:-0}"
        average="-"
        if [ "$count" -gt 0 ]; then
            average="$(format_seconds $(((${result_time[$result]} + count / 2) / count)))"
        fi
        printf '%-16s  %5d  %15s\n' "$result" "$count" "$average"
    done
}

# ---------- Find the tests ----------
if [ -n "$only_test" ]; then
    info_files=("$programs_dir/${only_test}_info.txt")
    [ -f "${info_files[0]}" ] || stop "no test called '$only_test' (${info_files[0]} not found)"
else
    info_files=("$programs_dir"/*_info.txt)
    [ -f "${info_files[0]}" ] || stop "no _info.txt files in $programs_dir"
fi

csv_header="name,language,category,expected,actual,result,seconds"
if [ -n "$fixit" ]; then
    csv_header="name,language,result,seconds"
    find_crash_tests
    [ -z "$keep_dir" ] || mkdir -p "$keep_dir" || stop "could not make the folder $keep_dir"
fi

# Start the CSV file only now, so a mistake above never empties an old one.
if [ -n "$csv_file" ]; then
    echo "$csv_header" 2> /dev/null > "$csv_file" || stop "cannot write to $csv_file"
fi

# ---------- Test fixit ----------
if [ -n "$fixit" ]; then
    trap 'exit 130' INT    # Ctrl+C stops everything, not only this fixit
    trap 'end_leftovers; rm -rf "$temp_dir"' EXIT

    echo "Fixit: $fixit"
    echo "Server: ${server:-the normal server of fixit (no --server given)}"
    echo
    first=yes
    for info_file in "${info_files[@]}"; do
        [ "$first" = "yes" ] || sleep "$pause"
        first=no
        test_fixit "$info_file"
    done

    echo
    print_fixit_table
    echo
    echo "Total: ${#info_files[@]}"
    echo "\"no crash\" does not mean that the fix is correct. It only means that the fixed"
    echo "program ran without crashing. Use --keep to save the fixes and read them."

    # Results where the AI had its chance are fine. The others are problems.
    [ -z "${result_count[crash missed]:-}${result_count[no answer]:-}${result_count[fixit error]:-}" ]
    exit
fi

# ---------- Run the tests ----------
for info_file in "${info_files[@]}"; do
    run_test "$info_file"
done

if [ -z "$only_test" ]; then
    echo
    print_scoreboard
fi
echo
echo "Total: $((passed + failed))   Passed: $passed   Failed: $failed"

[ "$failed" -eq 0 ]    # this makes the script exit with 0 or 1
