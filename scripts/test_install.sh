#!/usr/bin/env bash
#
# test_install.sh - test install.sh, which must be in the same folder as this script.
# It needs no internet, and never installs into your real home folder: every run of
# install.sh gets a fake home folder, inside a temp folder that is removed at the end.
#
# Usage (from any folder):
#   ./scripts/test_install.sh
#   FIXIT_PROGRAM=build/fixit ./scripts/test_install.sh    # also test with the real Fixit
#
# Works on Linux only for now.
#
# Exit code: 0 = all passed, 1 = at least one check failed, 2 = could not start

install_script="$(dirname "$0")/install.sh"
linux_archive="fixit-linux-x86_64.tar.gz"
mac_archive="fixit-macos-arm64.tar.gz"
intel_mac_archive="fixit-macos-x86_64.tar.gz"

# The real programs that install.sh and our fake programs may use.
real_tools=(bash sh env curl tar gzip awk mktemp mkdir rm cp mv chmod sha256sum touch sleep)

# Print an error message and stop. Exit code 2 means "the script could not start".
stop() {
    echo "Error: $1" >&2
    exit 2
}

# ---------- Check that we can start ----------
[ "$(uname -s)" = "Linux" ] || stop "test_install.sh works only on Linux for now"
[ -f "$install_script" ] || stop "file not found: $install_script"
[ -z "${FIXIT_PROGRAM:-}" ] || [ -f "$FIXIT_PROGRAM" ] ||
    stop "FIXIT_PROGRAM is not a file: $FIXIT_PROGRAM"
for tool in "${real_tools[@]}"; do
    command -v "$tool" > /dev/null || stop "$tool is not installed"
done

# Everything we create goes in this temp folder, which is removed at the end.
temp_dir="$(mktemp -d)" || stop "could not make a temp folder"
trap 'rm -rf "$temp_dir"' EXIT
releases="$temp_dir/releases"        # our fake releases, one folder for each
normal_tools="$temp_dir/tools"       # the programs that install.sh can find
install_temp="$temp_dir/install_temp"    # install.sh makes its temp folders in here
output="$temp_dir/output"            # what the last command printed
mkdir "$releases" "$install_temp"
: > "$output"

# ---------- Results ----------
passed=0
failed=0
skipped=0
exit_code=0    # of the last run of install.sh
problems=""    # what went wrong in the current check

# problem <text>: remember that the current check failed, and why.
problem() {
    problems="$problems      problem: $1"$'\n'
}

# report <name>: end the current check. It passed if there was no problem.
report() {
    if [ -z "$problems" ]; then
        passed=$((passed + 1))
        echo "PASS  $1"
    else
        failed=$((failed + 1))
        echo "FAIL  $1"
        printf '%s' "$problems"
        echo "      exit code $exit_code, and this output:"
        sed 's/^/      | /' "$output"
    fi
    problems=""
}

# skip <name> <reason>
skip() {
    skipped=$((skipped + 1))
    echo "SKIP  $1 ($2)"
}

# ---------- Fake programs and fake releases ----------

# write_program <file> <line>...: write a small shell script that can be run.
write_program() {
    local file="$1"
    shift
    printf '%s\n' "#!/bin/sh" "$@" > "$file"
    chmod 755 "$file"
}

# make_tools <folder> [tool to leave out]...: make a folder to use as the PATH.
# It has links to the real programs we need, and fakes for all others. So the result
# does not depend on what is installed on this computer.
make_tools() {
    local folder="$1" tool
    shift
    mkdir "$folder"
    for tool in "${real_tools[@]}"; do
        ln -s "$(command -v "$tool")" "$folder/$tool"
    done
    for tool in gcc g++ gdb apt; do
        write_program "$folder/$tool" "exit 0"
    done
    # run_in_fake_home sets the FAKE_ variables.
    # shellcheck disable=SC2016
    write_program "$folder/uname" 'if [ "$1" = "-s" ]; then echo "$FAKE_SYSTEM"; else echo "$FAKE_PROCESSOR"; fi'
    # shellcheck disable=SC2016
    write_program "$folder/xcode-select" '[ "$FAKE_XCODE" = "yes" ]'
    # On a Mac without Apple's tools, running clang or lldb opens a window.
    # These fakes make a file instead, so we can see if install.sh ran them.
    write_program "$folder/clang" "touch '$temp_dir/placeholder_ran'"
    write_program "$folder/lldb" "touch '$temp_dir/placeholder_ran'"
    # Not every Linux has shasum. Our fake accepts only "shasum -a 256".
    write_program "$folder/shasum" \
        "[ \"\$*\" = '-a 256' ] || exit 1" \
        "exec '$(command -v sha256sum)'"
    for tool in "$@"; do
        rm "$folder/$tool"    # removes only our link or our fake
    done
}

# write_checksums <release> <archive>
write_checksums() {
    (cd "$releases/$1" && sha256sum "$2" > checksums.txt)
}

# pack <release> <archive> <file>...: make the archive and its checksums.txt.
pack() {
    local release="$1" archive="$2"
    shift 2
    tar -czf "$releases/$release/$archive" -C "$releases/$release/files" "$@"
    write_checksums "$release" "$archive"
}

# make_release <release> <version> [archive]: a fake "fixit" that prints its version.
make_release() {
    local files="$releases/$1/files"
    mkdir -p "$files"
    echo "MIT License" > "$files/LICENSE"
    write_program "$files/fixit" "echo 'fixit $2'"
    pack "$1" "${3:-$linux_archive}" LICENSE fixit
}

# ---------- Run install.sh ----------

# new_home <name>: use a new, empty home folder on a normal Linux computer.
new_home() {
    home="$temp_dir/homes/$1"
    mkdir -p "$home"
    path="$normal_tools"
    system="Linux"
    processor="x86_64"
    xcode="yes"
}

# set_fake_home <release>: fill the list $fake_home, which starts a command with only
# these variables. So nothing from the real home folder can be used by mistake.
set_fake_home() {
    fake_home=(env -i HOME="$home" PATH="$path" TMPDIR="$install_temp"
        FAKE_SYSTEM="$system" FAKE_PROCESSOR="$processor" FAKE_XCODE="$xcode"
        FIXIT_DOWNLOAD_URL="file://$releases/$1")
}

# run_in_fake_home <release> <command>...: run it, set $exit_code, fill $output.
run_in_fake_home() {
    set_fake_home "$1"
    shift
    "${fake_home[@]}" "$@" > "$output" 2>&1
    exit_code=$?
}

# install_from <release> [option]...: run install.sh the normal way.
install_from() {
    local release="$1"
    shift
    run_in_fake_home "$release" bash "$install_script" "$@" < /dev/null
}

# ---------- What we expect ----------

expect_exit_code() {
    [ "$exit_code" -eq "$1" ] || problem "the exit code should be $1"
}

expect_output() {
    grep -qF -- "$1" "$output" || problem "the output should contain: $1"
}

expect_not_in_output() {
    ! grep -qF -- "$1" "$output" || problem "the output should not contain: $1"
}

# expect_version <text>: the installed program must print this.
expect_version() {
    local version
    version="$("$home/.local/bin/fixit" --version 2>&1)"
    [ "$version" = "$1" ] || problem "the installed program should print: $1"
}

# expect_only_fixit: the program is the only file in the home folder.
expect_only_fixit() {
    [ "$(find "$home" ! -type d)" = "$home/.local/bin/fixit" ] ||
        problem "the home folder should contain only .local/bin/fixit"
}

expect_no_files() {
    [ -z "$(find "$home" ! -type d)" ] || problem "the home folder should contain no files"
}

# expect_archive_names <release> <names>: the names in the archive, in ABC order.
expect_archive_names() {
    local names
    tar -tzf "$releases/$1/$linux_archive" > "$output"
    names="$(LC_ALL=C sort "$output" | tr '\n' ' ')"
    [ "$names" = "$2 " ] || problem "the archive should contain: $2"
}

# describe_folder <folder>: print the date, number (inode) and checksum of every file.
# If the text is the same before and after, nothing was changed or replaced.
describe_folder() {
    if [ ! -d "$1" ]; then
        echo "there is no folder $1"
        return
    fi
    ls -ldi --full-time "$1"
    ls -lAi --full-time "$1"
    find "$1" -type f -exec sha256sum {} + 2>&1
}

describe_real_home() {
    describe_folder ~/.local/bin
    if [ -e ~/.config/fixit ]; then
        echo "there are Fixit settings"
    fi
}

# ---------- The tests, one function for each group ----------

# Is install.sh a correct Bash script?
test_script_itself() {
    bash -n "$install_script" > "$output" 2>&1
    exit_code=$?
    expect_exit_code 0
    report "bash -n finds no mistakes"

    if command -v shellcheck > /dev/null; then
        shellcheck "$install_script" > "$output" 2>&1
        exit_code=$?
        expect_exit_code 0
        report "shellcheck finds no mistakes"
    else
        skip "shellcheck finds no mistakes" "shellcheck is not installed"
    fi
}

# Install for the first time.
test_first_install() {
    new_home first
    install_from v1
    expect_exit_code 0
    expect_version "fixit 1.0"
    expect_output "Installed fixit 1.0"
    report "first install"

    expect_only_fixit
    report "only fixit was created in the home folder"

    expect_archive_names v1 "LICENSE fixit"
    report "our fake archive contains LICENSE and fixit"

    # Some tar commands write ./ before each name.
    make_release dot_names 1.5
    pack dot_names "$linux_archive" ./fixit ./LICENSE
    expect_archive_names dot_names "./LICENSE ./fixit"
    report "our second archive contains ./LICENSE and ./fixit"

    new_home dot_names
    install_from dot_names
    expect_exit_code 0
    expect_version "fixit 1.5"
    expect_only_fixit
    report "install from an archive with ./ names"
}

# Update an old version, use the real program, and pipe the script into bash.
test_other_installs() {
    new_home update
    install_from v1
    install_from v2
    expect_exit_code 0
    expect_version "fixit 2.0"
    report "a second install updates the program"

    if [ -n "${FIXIT_PROGRAM:-}" ]; then
        test_real_program
    else
        skip "install the real Fixit" "FIXIT_PROGRAM is not set"
    fi

    # "< <(cat ...)" is a pipe, like "curl ... | bash", but it lets us keep $exit_code.
    new_home piped
    run_in_fake_home v1 bash < <(cat "$install_script")
    expect_exit_code 0
    expect_version "fixit 1.0"
    report "install with: curl ... | bash"

    run_in_fake_home v1 bash -s -- --uninstall < <(cat "$install_script")
    expect_exit_code 0
    expect_no_files
    report "uninstall with: curl ... | bash -s -- --uninstall"
}

test_real_program() {
    local real_version
    make_release real 0
    cp "$FIXIT_PROGRAM" "$releases/real/files/fixit"
    pack real "$linux_archive" LICENSE fixit

    new_home real
    run_in_fake_home real "$releases/real/files/fixit" --version
    real_version="$(cat "$output")"

    install_from real
    expect_exit_code 0
    expect_output "Installed $real_version to"
    expect_only_fixit
    cmp -s "$home/.local/bin/fixit" "$FIXIT_PROGRAM" ||
        problem "the installed program should be the same as $FIXIT_PROGRAM"
    report "install the real Fixit"
}

# check_bad_release <name> <release> <expected text>: install version 2.0, then try
# the bad release. That must fail, and must not change version 2.0.
check_bad_release() {
    local before after
    install_from v2
    before="$(describe_folder "$home/.local/bin")"
    install_from "$2"
    after="$(describe_folder "$home/.local/bin")"
    expect_exit_code 1
    expect_output "$3"
    expect_output "Nothing was installed or changed"
    expect_version "fixit 2.0"
    [ "$before" = "$after" ] || problem "the old program should not change"
    report "$1"
}

# Something is wrong with the release.
test_bad_releases() {
    local files
    new_home bad_releases

    make_release wrong_checksum 9
    printf '%064d  %s\n' 0 "$linux_archive" > "$releases/wrong_checksum/checksums.txt"
    check_bad_release "wrong checksum" wrong_checksum "wrong checksum"

    make_release no_checksums 9
    rm "$releases/no_checksums/checksums.txt"
    check_bad_release "checksums.txt is missing" no_checksums "could not download"

    make_release no_archive 9
    rm "$releases/no_archive/$linux_archive"
    check_bad_release "the archive is missing" no_archive "no Fixit release yet"

    make_release no_line 9
    printf '%064d  %s\n' 0 "other.tar.gz" > "$releases/no_line/checksums.txt"
    check_bad_release "checksums.txt has no line for the archive" no_line "has no line for"

    make_release no_program 9
    pack no_program "$linux_archive" LICENSE
    check_bad_release "no fixit in the archive" no_program "there is no fixit program"

    make_release not_tar 9
    echo "junk" > "$releases/not_tar/$linux_archive"
    write_checksums not_tar "$linux_archive"
    check_bad_release "the archive is not a tar file" not_tar "could not unpack"

    make_release too_new 9
    files="$releases/too_new/files"
    write_program "$files/fixit" "echo 'GLIBC_2.43 not found' >&2" "exit 1"
    pack too_new "$linux_archive" LICENSE fixit
    check_bad_release "the new fixit does not start" too_new "GLIBC_2.43 not found"
    expect_output "Ubuntu 24.04 or newer"    # still the output of the run above
    report "  and it says which Ubuntu is needed"

    # The file starts like a Linux program, but the rest is only zeros.
    make_release broken 9
    files="$releases/broken/files"
    printf '\177ELF' > "$files/fixit"
    head -c 200 /dev/zero >> "$files/fixit"
    pack broken "$linux_archive" LICENSE fixit
    check_bad_release "the new fixit is a broken program" broken "does not start"
}

# Something is unusual in the home folder or in checksums.txt.
test_unusual_files() {
    local checksum
    new_home fixit_is_folder
    mkdir -p "$home/.local/bin/fixit"
    install_from v1
    expect_exit_code 1
    expect_output "is a folder"
    expect_no_files
    report "there is a folder called fixit"

    if [ "$(id -u)" -eq 0 ]; then
        skip "the bin folder is read-only" "root can write to every folder"
    else
        new_home read_only
        mkdir -p "$home/.local/bin"
        chmod 555 "$home/.local/bin"
        install_from v1
        chmod 755 "$home/.local/bin"
        expect_exit_code 1
        expect_output "could not write"
        expect_no_files
        report "the bin folder is read-only"
    fi

    make_release star 1.0
    checksum="$(sha256sum < "$releases/star/$linux_archive")"
    checksum="${checksum%% *}"    # keep only the checksum
    {
        echo "00 *$mac_archive"
        echo "$checksum *$linux_archive"
    } > "$releases/star/checksums.txt"
    new_home star
    install_from star
    expect_exit_code 0
    expect_version "fixit 1.0"
    report "checksums.txt has two lines, with * before the names"
}

# check_unsupported <system> <processor> <name in the message>
check_unsupported() {
    new_home "unsupported_$1"
    system="$1"
    processor="$2"
    install_from v1
    expect_exit_code 1
    expect_output "$3 on $2 is not supported yet"
    expect_not_in_output "Darwin"
    expect_no_files
    report "$1 $2 is not supported"
}

# Other computers. Our fake uname says which computer this is.
test_other_computers() {
    make_release mac 1.0 "$mac_archive"
    new_home mac
    system="Darwin"
    processor="arm64"
    install_from mac
    expect_exit_code 0
    expect_version "fixit 1.0"
    expect_output "$mac_archive"
    expect_output ".bash_profile"
    expect_not_in_output "xcode-select"
    report "Mac with Apple's tools"

    xcode="no"
    install_from mac
    expect_exit_code 0
    expect_output "xcode-select --install"
    [ ! -e "$temp_dir/placeholder_ran" ] || problem "clang and lldb should not be run"
    report "Mac without Apple's tools"

    make_release intel_mac 1.0 "$intel_mac_archive"
    new_home intel_mac
    system="Darwin"
    processor="x86_64"
    install_from intel_mac
    expect_exit_code 0
    expect_version "fixit 1.0"
    expect_output "$intel_mac_archive"
    report "Mac with an Intel processor"

    # Here uname says x86_64, but sysctl knows that it is Apple Silicon.
    make_tools "$temp_dir/rosetta"
    write_program "$temp_dir/rosetta/sysctl" '[ "$*" = "-n hw.optional.arm64" ] && echo 1'
    new_home rosetta
    system="Darwin"
    processor="x86_64"
    path="$temp_dir/rosetta"
    install_from mac
    expect_exit_code 0
    expect_output "$mac_archive"
    report "Apple Silicon in an Intel terminal"

    check_unsupported Linux aarch64 Linux
    check_unsupported FreeBSD amd64 FreeBSD
}

# Some programs are not installed.
test_missing_tools() {
    make_tools "$temp_dir/no_gdb" gdb
    new_home no_gdb
    path="$temp_dir/no_gdb"
    install_from v1
    expect_exit_code 0
    expect_output "missing: gdb"
    expect_output "sudo apt install build-essential gdb"
    report "gdb is missing, apt is there"

    make_tools "$temp_dir/no_apt" gdb g++ apt
    new_home no_apt
    path="$temp_dir/no_apt"
    install_from v1
    expect_exit_code 0
    expect_output "missing: g++ gdb"
    expect_not_in_output "sudo apt"
    report "gdb, g++ and apt are missing"

    make_tools "$temp_dir/no_sha256sum" sha256sum
    new_home no_sha256sum
    path="$temp_dir/no_sha256sum"
    install_from v1
    expect_exit_code 0
    expect_version "fixit 1.0"
    report "shasum is used if sha256sum is missing"

    install_from wrong_checksum
    expect_exit_code 1
    expect_output "wrong checksum"
    report "shasum also finds a wrong checksum"

    make_tools "$temp_dir/no_curl" curl
    new_home no_curl
    path="$temp_dir/no_curl"
    install_from v1
    expect_exit_code 1
    expect_output "curl is not installed"
    report "curl is missing"
}

# Does install.sh explain how to add ~/.local/bin to the PATH?
test_path_help() {
    local line
    new_home path_help
    install_from v1
    expect_output "not in your PATH"
    expect_output ".bashrc"
    expect_output ".zshrc"
    # shellcheck disable=SC2016
    expect_output 'export PATH="$HOME/.local/bin:$PATH"'
    report "explains how to change the PATH"

    expect_only_fixit
    report "does not change .bashrc or .zshrc itself"

    # Do what the user would do: run the printed line, then open a new terminal.
    line="$(sed -n 's/^ *bash:  //p' "$output")"
    run_in_fake_home v1 bash -c "$line"
    # shellcheck disable=SC2016
    run_in_fake_home v1 bash -c '. "$HOME/.bashrc"; fixit --version'
    expect_exit_code 0
    [ "$(cat "$output")" = "fixit 1.0" ] || problem "typing fixit should work now"
    report "the printed line for bash works"

    path="$home/.local/bin:$normal_tools"
    install_from v1
    expect_exit_code 0
    expect_not_in_output "not in your PATH"
    report "no explanation if the PATH is already right"
}

# The options, uninstalling, and unusual values of HOME.
test_options() {
    new_home "with space"
    install_from v1
    expect_exit_code 0
    expect_version "fixit 1.0"
    report "install into a home folder with a space"

    install_from v1 --uninstall
    expect_exit_code 0
    expect_no_files
    report "uninstall from a home folder with a space"

    new_home uninstall
    install_from v1
    mkdir -p "$home/.config/fixit"
    touch "$home/.config/fixit/privacy-accepted"
    touch "$home/.local/bin/other"
    install_from v1 --uninstall
    expect_exit_code 0
    expect_output ".config/fixit"
    [ "$(ls -A "$home/.local/bin")" = "other" ] || problem "it should remove only fixit"
    [ -f "$home/.config/fixit/privacy-accepted" ] || problem "it should keep the settings"
    report "--uninstall removes only fixit"

    install_from v1 --uninstall
    expect_exit_code 0
    expect_output "nothing to remove"
    report "--uninstall a second time"

    new_home options
    install_from v1 --help
    expect_exit_code 0
    expect_output "Usage"
    expect_no_files
    report "--help"

    install_from v1 --bad
    expect_exit_code 2
    expect_output "unknown option: --bad"
    expect_no_files
    report "unknown option"

    run_in_fake_home v1 env -u HOME bash "$install_script"
    expect_exit_code 1
    expect_output "HOME is not set"
    report "HOME is not set"
}

# With "curl ... | bash", a lost connection means that bash gets only a part of the
# script. Then nothing at all may happen.
test_half_script() {
    local bytes lines i
    new_home half
    bytes="$(wc -c < "$install_script")"
    run_in_fake_home v1 bash < <(head -c $((bytes / 2)) "$install_script")
    expect_no_files
    report "only half of the script arrives"

    lines="$(wc -l < "$install_script")"
    for ((i = 1; i < lines; i++)); do
        run_in_fake_home v1 bash < <(head -n "$i" "$install_script")
    done
    expect_no_files
    [ ! -e "$home/.local" ] || problem "it should not make the folder .local"
    report "the script stops after any of its first $((lines - 1)) lines"
}

# check_interrupted <signal> <exit code>: stop install.sh during a slow download.
check_interrupted() {
    local pid tries=0
    new_home "interrupted_$1"
    path="$temp_dir/slow_curl:$normal_tools"
    rm -f "$temp_dir/download_started"
    set_fake_home v1

    # With "set -m", install.sh and its curl get their own process group. "kill" with
    # a minus before the number stops the whole group, like Ctrl+C in a terminal.
    set -m
    "${fake_home[@]}" bash "$install_script" > "$output" 2>&1 < /dev/null &
    pid=$!
    set +m
    while [ ! -e "$temp_dir/download_started" ] && [ "$tries" -lt 100 ]; do
        sleep 0.1
        tries=$((tries + 1))
    done
    kill -s "$1" -- "-$pid"
    wait "$pid" 2> /dev/null    # hides bash's own "Terminated" message
    exit_code=$?

    [ -e "$temp_dir/download_started" ] || problem "the download should start"
    expect_exit_code "$2"
    expect_no_files
    [ -z "$(ls -A "$install_temp")" ] || problem "its temp folder should be removed"
    report "stopped by the signal $1"
}

# Fake versions of curl: a slow one, and one that only writes down the address.
test_fake_curl() {
    mkdir "$temp_dir/slow_curl" "$temp_dir/log_curl"
    write_program "$temp_dir/slow_curl/curl" "touch '$temp_dir/download_started'" "sleep 5"
    # A program that is stopped by signal number n gives the exit code 128 + n.
    check_interrupted TERM 143
    check_interrupted INT 130    # Ctrl+C

    write_program "$temp_dir/log_curl/curl" "echo \"\$@\" >> '$temp_dir/addresses'" "exit 22"
    new_home default_address
    path="$temp_dir/log_curl:$normal_tools"
    run_in_fake_home v1 env -u FIXIT_DOWNLOAD_URL bash "$install_script"
    grep -qF "https://github.com/Pratosh2077/fixxit/releases/latest/download/$linux_archive" \
        "$temp_dir/addresses" || problem "it should download from our GitHub releases"
    report "the default download address"
}

# This must be the last group: did all the runs above clean up?
test_nothing_left() {
    ls -A "$install_temp" > "$output"
    [ ! -s "$output" ] || problem "install.sh should remove its temp folders"
    report "no temp folder is left"

    describe_real_home > "$temp_dir/real_home_after"
    diff "$temp_dir/real_home_before" "$temp_dir/real_home_after" > "$output" ||
        problem "the real home folder should not change"
    report "the real ~/.local/bin is unchanged"
}

# ---------- Run the tests ----------
describe_real_home > "$temp_dir/real_home_before"
make_tools "$normal_tools"
make_release v1 1.0
make_release v2 2.0

test_script_itself
test_first_install
test_other_installs
test_bad_releases
test_unusual_files
test_other_computers
test_missing_tools
test_path_help
test_options
test_half_script
test_fake_curl
test_nothing_left

echo
echo "Total: $((passed + failed + skipped))   Passed: $passed   Failed: $failed   Skipped: $skipped"

[ "$failed" -eq 0 ]    # this makes the script exit with 0 or 1
