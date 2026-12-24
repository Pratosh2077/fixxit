#!/usr/bin/env bash
#
# install.sh - download the newest Fixit and install it to ~/.local/bin/fixit.
# It never uses sudo. Run it again to update.
#
# Usage:
#   curl -fsSL <url>/install.sh | bash
#   bash install.sh [--uninstall] [--help]
#
# For testing, FIXIT_DOWNLOAD_URL can replace the address of the release folder,
# for example FIXIT_DOWNLOAD_URL=file:///tmp/my-release
#
# Exit code: 0 = done, 1 = something failed, 2 = wrong option
#
# This also has to work with bash 3.2, the old version that macOS has.
# Everything is in functions, and the last line starts main. So if only half of
# this script is downloaded, nothing happens.

download_url="${FIXIT_DOWNLOAD_URL:-https://github.com/Pratosh2077/fixxit/releases/latest/download}"
temp_dir=""    # everything is downloaded and checked in here
new_file=""    # the new program, just before it replaces the old one

usage() {
    echo "Usage: bash install.sh [--uninstall] [--help]"
    echo "  (no option)   install Fixit to ~/.local/bin/fixit, or update it"
    echo "  --uninstall   remove Fixit"
    echo "  --help        show this help"
}

# Print an error message and stop. We only call this before anything was replaced.
stop() {
    echo "Error: $1" >&2
    echo "Nothing was installed or changed." >&2
    exit 1
}

# Runs when the script ends, also after an error or Ctrl+C.
cleanup() {
    [ -z "$temp_dir" ] || rm -rf "$temp_dir"
    [ -z "$new_file" ] || rm -f "$new_file"
}

# Set $system and $archive, or stop if we have no program for this computer.
find_system() {
    system="$(uname -s)"
    local processor
    processor="$(uname -m)"
    # In a terminal that runs as an Intel program, a Mac with Apple Silicon says x86_64 too.
    if [ "$system" = "Darwin" ] && [ "$(sysctl -n hw.optional.arm64 2> /dev/null)" = "1" ]; then
        processor="arm64"
    fi
    case "$system $processor" in
        "Linux x86_64") archive="fixit-linux-x86_64.tar.gz" ;;    # also WSL2
        "Darwin arm64") archive="fixit-macos-arm64.tar.gz" ;;     # Darwin means macOS
        "Darwin x86_64") archive="fixit-macos-x86_64.tar.gz" ;;   # a Mac with an Intel processor
        *)
            [ "$system" != "Darwin" ] || system="macOS"    # the name people know
            stop "$system on $processor is not supported yet.
Fixit works on Linux (x86_64) and on Macs (arm64 or x86_64)."
            ;;
    esac
}

# download <file name>: save this file of the release in the temp folder.
download() {
    echo "Downloading $1 ..."
    curl -fsSL --connect-timeout 20 "$download_url/$1" -o "$temp_dir/$1" ||
        stop "could not download $download_url/$1
Maybe there is no Fixit release yet, or you have no internet connection."
}

# Stop if the archive is not exactly the file that checksums.txt describes.
check_checksum() {
    local expected actual
    # A line in checksums.txt is "<checksum>  <file name>". Some tools write a * before the name.
    expected="$(awk -v name="$archive" '$2 == name || $2 == "*" name { print $1; exit }' \
        "$temp_dir/checksums.txt")"
    [ -n "$expected" ] || stop "checksums.txt has no line for $archive"

    if command -v sha256sum > /dev/null; then
        actual="$(sha256sum < "$temp_dir/$archive")"
    else
        actual="$(shasum -a 256 < "$temp_dir/$archive")"    # macOS
    fi
    actual="${actual%% *}"    # keep only the checksum
    [ "$actual" = "$expected" ] ||
        stop "$archive has the wrong checksum, so the download is damaged. Please try again."
}

# Unpack the archive and check that the new program starts. Sets $version.
unpack_and_try() {
    local program="$temp_dir/unpacked/fixit"
    mkdir "$temp_dir/unpacked" || stop "could not make a folder in $temp_dir"
    tar -xzf "$temp_dir/$archive" -C "$temp_dir/unpacked" || stop "could not unpack $archive"
    [ -f "$program" ] || stop "there is no fixit program in $archive"
    chmod 755 "$program" || stop "could not make fixit executable"

    if ! version="$("$program" --version 2>&1 < /dev/null)"; then
        echo "$version" >&2
        if [ "$system" = "Linux" ]; then
            stop "the new fixit does not start on this computer (its message is above).
Your system may be too old: Ubuntu 24.04 or newer is needed."
        else
            stop "the new fixit does not start on this computer (its message is above).
Your macOS may be too old."
        fi
    fi
}

# Put the new program in its place. We first copy it next to the old one, because
# mv replaces a file in one step only if both are on the same disk.
replace_program() {
    mkdir -p "$bin_dir" || stop "could not make the folder $bin_dir"
    # mv would put the program inside a folder with this name.
    [ ! -d "$bin_dir/fixit" ] || stop "$bin_dir/fixit is a folder. Please move it away first."
    new_file="$bin_dir/.fixit-new-$$"
    cp "$temp_dir/unpacked/fixit" "$new_file" || stop "could not write to $bin_dir"
    mv -f "$new_file" "$bin_dir/fixit" || stop "could not replace $bin_dir/fixit"
}

# Fixit needs a compiler and a debugger. If one is missing, say how to get it.
check_tools() {
    local tool missing=""
    if [ "$system" = "Darwin" ]; then
        # Without Apple's tools, clang and lldb are placeholders that open a window.
        # So we ask xcode-select, and never run them.
        if ! xcode-select -p > /dev/null 2>&1; then
            echo
            echo "Fixit also needs clang and lldb. Install them with:"
            echo "  xcode-select --install"
        fi
        return
    fi

    for tool in gcc g++ gdb; do
        command -v "$tool" > /dev/null || missing="$missing $tool"
    done
    [ -n "$missing" ] || return
    echo
    echo "Fixit also needs these tools, which are missing:$missing"
    if command -v apt > /dev/null; then
        echo "Install them with:"
        echo "  sudo apt install build-essential gdb"
    else
        echo "Install them with your system's package manager."
    fi
}

# If typing "fixit" does not work yet, explain how to change that.
check_path() {
    local bash_file=".bashrc"
    case ":$PATH:" in
        *":$bin_dir:"* | *":$bin_dir/:"*) return ;;
    esac
    [ "$system" = "Linux" ] || bash_file=".bash_profile"    # the file bash reads on macOS

    # The user must see $HOME and $PATH here, not their values.
    # shellcheck disable=SC2016
    local line='export PATH="$HOME/.local/bin:$PATH"'
    echo
    echo "$bin_dir is not in your PATH, so typing \"fixit\" does not work yet."
    echo "Run the line for your shell, then open a new terminal:"
    echo "  bash:  echo '$line' >> ~/$bash_file"
    echo "  zsh:   echo '$line' >> ~/.zshrc"
}

install_fixit() {
    local tool
    find_system
    for tool in curl tar awk; do
        command -v "$tool" > /dev/null || stop "$tool is not installed, but this script needs it"
    done
    temp_dir="$(mktemp -d)" || stop "could not make a temp folder"

    download "$archive"
    download checksums.txt
    check_checksum
    unpack_and_try
    replace_program

    echo "Installed $version to $bin_dir/fixit"
    check_tools
    check_path
}

uninstall_fixit() {
    # -L also finds a link that points to nothing.
    if [ -e "$bin_dir/fixit" ] || [ -L "$bin_dir/fixit" ]; then
        rm -f "$bin_dir/fixit" || stop "could not remove $bin_dir/fixit"
        echo "Removed $bin_dir/fixit"
    else
        echo "Fixit is not installed in $bin_dir, so there is nothing to remove."
    fi
    echo "Fixit's settings are in ${XDG_CONFIG_HOME:-$HOME/.config}/fixit (if you used it)."
    echo "You can delete that folder yourself."
}

main() {
    local action="install"
    while [ $# -gt 0 ]; do
        case "$1" in
            --uninstall) action="uninstall" ;;
            -h|--help)
                usage
                exit 0
                ;;
            *)
                usage >&2
                echo "Error: unknown option: $1" >&2
                exit 2
                ;;
        esac
        shift
    done

    [ -n "${HOME:-}" ] || stop "HOME is not set, so we do not know where to install"
    bin_dir="$HOME/.local/bin"
    trap cleanup EXIT

    if [ "$action" = "uninstall" ]; then
        uninstall_fixit
    else
        install_fixit
    fi
}

main "$@"
