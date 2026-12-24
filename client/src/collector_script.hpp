#pragma once

// The text of the collectors, collector/fixit_collect_gdb.py and fixit_collect_lldb.py.
// CMake copies them into the program when building, so users never have to install or find them.
extern const char *const GDB_COLLECTOR;
extern const char *const LLDB_COLLECTOR;
