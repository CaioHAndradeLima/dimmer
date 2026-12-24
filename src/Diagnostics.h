#pragma once

/* everything that helps find out why dimmer stopped, written to
%APPDATA%\dimmer\dimmer.log (and crash-*.dmp files next to it):

- crashes: what failed, a stack trace (with function names when dimmer.pdb is
  next to dimmer.exe) and a crash dump
- hangs: when the program stops responding for 30 seconds
- a run that ended without a crash report (killed, or a crash windows does not
  let a program report): noticed at the next start, together with what the
  windows event log says about it
- memory, GDI/USER objects and handles every 10 minutes, to spot leaks */

#include <exception>
#include <string>
#include <vector>
#include <Windows.h>

namespace dimmer {
    void installCrashHandlers();

    /* call once at start, after closing other copies (their process ids) */
    void beginRun(const std::vector<DWORD>& closedCopies);
    /* call from the main loop's timer: proves the program is alive */
    void heartbeat();
    /* a normal end: exit from the menu, windows shutting down */
    void endRun(const std::wstring& reason);

    /* "memory 12 MB (peak 80 MB), GDI objects 25, ..." */
    std::wstring resourceSummary();

    void logException(const wchar_t* where, const char* what);

    /* runs f; a C++ exception is written to the log instead of ending the program */
    template <typename F> void guarded(const wchar_t* where, F&& f) {
        try {
            f();
        }
        catch (const std::exception& e) {
            logException(where, e.what());
        }
        catch (...) {
            logException(where, "unknown exception");
        }
    }
}
