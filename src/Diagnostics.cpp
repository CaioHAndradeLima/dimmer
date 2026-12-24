#include "Diagnostics.h"
#include "TrayMenu.h"
#include "Util.h"

#include <DbgHelp.h>
#include <Psapi.h>
#include <winevt.h>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <algorithm>

#ifdef _MSC_VER
#pragma comment(lib, "Dbghelp.lib")
#pragma comment(lib, "Psapi.lib")
#pragma comment(lib, "Wevtapi.lib")
#endif

#ifndef UOI_TIMERPROC_EXCEPTION_SUPPRESSION
#define UOI_TIMERPROC_EXCEPTION_SUPPRESSION 7
#endif

using namespace dimmer;

static HANDLE mainThread = nullptr;
static volatile LONG crashing = 0;
static volatile LONG64 lastAlive = 0; /* in 100 ns units, sleep time not counted */
static int beats = 0;

static ULONGLONG awakeTime() {
    ULONGLONG t = 0;
    QueryUnbiasedInterruptTime(&t);
    return t;
}

static std::wstring nowText() {
    SYSTEMTIME t = {};
    GetLocalTime(&t);
    wchar_t buffer[64] = {};
    swprintf(buffer, 64, L"%04d-%02d-%02d %02d:%02d:%02d",
        t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    return buffer;
}

static std::wstring hex(unsigned long long value) {
    wchar_t buffer[32] = {};
    swprintf(buffer, 32, L"0x%llX", value);
    return buffer;
}

static std::wstring runFile() {
    return getDataDirectory() + L"\\running.txt";
}

std::wstring dimmer::resourceSummary() {
    PROCESS_MEMORY_COUNTERS_EX pmc = {};
    pmc.cb = sizeof(pmc);
    GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*) &pmc, sizeof(pmc));
    DWORD handles = 0;
    GetProcessHandleCount(GetCurrentProcess(), &handles);
    wchar_t buffer[256] = {};
    swprintf(buffer, 256, L"memory %.1f MB (peak %.1f MB), GDI objects %lu, USER objects %lu, handles %lu",
        pmc.PrivateUsage / 1048576.0, pmc.PeakPagefileUsage / 1048576.0,
        GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS),
        GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS),
        handles);
    return buffer;
}

void dimmer::logException(const wchar_t* where, const char* what) {
    writeLog(std::wstring(L"ERROR in ") + where + L": " + u8to16(what ? what : "") +
        L" (dimmer kept running; " + resourceSummary() + L")");
}

/* ---- stack traces and dumps ---- */

static void initSymbols() {
    static bool done = false;
    if (done) return;
    done = true;
    wchar_t path[MAX_PATH * 2] = {};
    GetModuleFileName(nullptr, path, MAX_PATH * 2);
    std::wstring folder = path;
    folder = folder.substr(0, folder.find_last_of(L"\\/"));
    SymSetOptions(SymGetOptions() | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES | SYMOPT_FAIL_CRITICAL_ERRORS);
    SymInitializeW(GetCurrentProcess(), folder.c_str(), TRUE);
}

static std::wstring describeAddress(DWORD64 address) {
    HANDLE process = GetCurrentProcess();
    std::wstring text = hex(address);

    HMODULE module = nullptr;
    if (GetModuleHandleEx(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            (LPCWSTR) (ULONG_PTR) address, &module)) {
        wchar_t name[MAX_PATH] = {};
        GetModuleFileName(module, name, MAX_PATH);
        std::wstring file = name;
        file = file.substr(file.find_last_of(L"\\/") + 1);
        text = file + L"+" + hex(address - (DWORD64) (ULONG_PTR) module);
    }

    alignas(SYMBOL_INFOW) char buffer[sizeof(SYMBOL_INFOW) + 256 * sizeof(wchar_t)] = {};
    SYMBOL_INFOW* symbol = (SYMBOL_INFOW*) buffer;
    symbol->SizeOfStruct = sizeof(SYMBOL_INFOW);
    symbol->MaxNameLen = 255;
    DWORD64 displacement = 0;
    if (SymFromAddrW(process, address, &displacement, symbol)) {
        text += L"  " + std::wstring(symbol->Name);
        IMAGEHLP_LINEW64 line = {};
        line.SizeOfStruct = sizeof(line);
        DWORD lineDisplacement = 0;
        if (SymGetLineFromAddrW64(process, address, &lineDisplacement, &line)) {
            std::wstring file = line.FileName;
            file = file.substr(file.find_last_of(L"\\/") + 1);
            text += L"  (" + file + L":" + std::to_wstring(line.LineNumber) + L")";
        }
    }
    return text;
}

static void logStack(HANDLE thread, const CONTEXT* context) {
    initSymbols();
    CONTEXT c = *context;
    STACKFRAME64 frame = {};
    DWORD machine;
#if defined(_M_X64) || defined(__x86_64__)
    machine = IMAGE_FILE_MACHINE_AMD64;
    frame.AddrPC.Offset = c.Rip;
    frame.AddrFrame.Offset = c.Rbp;
    frame.AddrStack.Offset = c.Rsp;
#elif defined(_M_IX86) || defined(__i386__)
    machine = IMAGE_FILE_MACHINE_I386;
    frame.AddrPC.Offset = c.Eip;
    frame.AddrFrame.Offset = c.Ebp;
    frame.AddrStack.Offset = c.Esp;
#else
    writeLog(L"  (no stack trace on this cpu)");
    return;
#endif
    frame.AddrPC.Mode = frame.AddrFrame.Mode = frame.AddrStack.Mode = AddrModeFlat;

    std::wstring text = L"stack:";
    for (int i = 0; i < 40; i++) {
        if (!StackWalk64(machine, GetCurrentProcess(), thread, &frame, &c, nullptr,
                SymFunctionTableAccess64, SymGetModuleBase64, nullptr) || frame.AddrPC.Offset == 0) {
            break;
        }
        text += L"\r\n      #" + std::to_wstring(i) + L"  " + describeAddress(frame.AddrPC.Offset);
    }
    writeLog(text);
}

static void writeDump(EXCEPTION_POINTERS* info, const std::wstring& kind) {
    /* keep the 3 newest */
    std::vector<std::wstring> old;
    WIN32_FIND_DATA fd = {};
    HANDLE find = FindFirstFile((getDataDirectory() + L"\\*.dmp").c_str(), &fd);
    if (find != INVALID_HANDLE_VALUE) {
        do { old.push_back(fd.cFileName); } while (FindNextFile(find, &fd));
        FindClose(find);
    }
    std::sort(old.begin(), old.end());
    for (size_t i = 0; i + 2 < old.size(); i++) {
        DeleteFile((getDataDirectory() + L"\\" + old[i]).c_str());
    }

    std::wstring stamp = nowText();
    std::replace(stamp.begin(), stamp.end(), L':', L'-');
    std::replace(stamp.begin(), stamp.end(), L' ', L'_');
    std::wstring filename = getDataDirectory() + L"\\" + kind + L"-" + stamp + L".dmp";
    HANDLE file = CreateFile(filename.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    MINIDUMP_EXCEPTION_INFORMATION mei = {};
    mei.ThreadId = GetCurrentThreadId();
    mei.ExceptionPointers = info;
    mei.ClientPointers = FALSE;
    BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file,
        (MINIDUMP_TYPE) (MiniDumpWithThreadInfo | MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithUnloadedModules),
        info ? &mei : nullptr, nullptr, nullptr);
    CloseHandle(file);
    writeLog(ok ? L"crash dump saved: " + filename : L"could not save a crash dump");
}

static void reportCrash(const std::wstring& what, EXCEPTION_POINTERS* info) {
    if (InterlockedExchange(&crashing, 1)) {
        return; /* a crash while reporting a crash */
    }
    writeLog(L"CRASH: " + what);
    CONTEXT context = {};
    EXCEPTION_RECORD record = {};
    EXCEPTION_POINTERS pointers = { &record, &context };
    if (!info) {
        RtlCaptureContext(&context);
        record.ExceptionCode = 0xE0000001;
        info = &pointers;
    }
    logStack(GetCurrentThread(), info->ContextRecord);
    writeLog(resourceSummary());
    writeDump(info, L"crash");
    /* the next start will see running.txt and say the run ended; mark why */
    FILE* f = _wfopen(runFile().c_str(), L"ab");
    if (f) {
        fputs("crashed=1\n", f);
        fclose(f);
    }
}

static const wchar_t* exceptionName(DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION: return L"access violation";
        case EXCEPTION_STACK_OVERFLOW: return L"stack overflow";
        case EXCEPTION_INT_DIVIDE_BY_ZERO: return L"division by zero";
        case EXCEPTION_ILLEGAL_INSTRUCTION: return L"illegal instruction";
        case EXCEPTION_IN_PAGE_ERROR: return L"in-page error";
        case 0xE06D7363: return L"C++ exception";
        case 0xC0000409: return L"stack buffer overrun / fast fail";
        case 0xC0000374: return L"heap corruption";
        default: return L"exception";
    }
}

static LONG WINAPI onUnhandledException(EXCEPTION_POINTERS* info) {
    const EXCEPTION_RECORD* r = info->ExceptionRecord;
    std::wstring what = std::wstring(exceptionName(r->ExceptionCode)) + L" " + hex(r->ExceptionCode) +
        L" at " + describeAddress((DWORD64) (ULONG_PTR) r->ExceptionAddress);
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2) {
        const wchar_t* op = r->ExceptionInformation[0] == 0 ? L"reading" : (r->ExceptionInformation[0] == 1 ? L"writing" : L"executing");
        what += std::wstring(L", ") + op + L" address " + hex(r->ExceptionInformation[1]);
    }
    reportCrash(what, info);
    return EXCEPTION_CONTINUE_SEARCH;
}

static void onTerminate() {
    std::wstring what = L"uncaught C++ exception";
    try {
        std::exception_ptr e = std::current_exception();
        if (e) {
            std::rethrow_exception(e);
        }
    }
    catch (const std::exception& e) {
        what += L": " + u8to16(e.what());
    }
    catch (...) {
    }
    reportCrash(what, nullptr);
    std::abort();
}

static void onAbort(int) {
    reportCrash(L"abort() was called", nullptr);
}

static void onPureCall() {
    reportCrash(L"pure virtual function call", nullptr);
    std::abort();
}

static void onInvalidParameter(const wchar_t*, const wchar_t*, const wchar_t*, unsigned int, uintptr_t) {
    reportCrash(L"invalid parameter passed to a C runtime function", nullptr);
    std::abort();
}

/* ---- hangs ---- */

static DWORD WINAPI watchForHangs(void*) {
    bool reported = false;
    for (;;) {
        Sleep(5000);
        LONG64 last = lastAlive;
        if (last == 0) {
            continue;
        }
        double seconds = (double) ((LONG64) awakeTime() - last) / 1e7;
        if (seconds < 30) {
            if (reported) {
                writeLog(L"responding again");
            }
            reported = false;
            continue;
        }
        if (reported) {
            continue;
        }
        reported = true;
        writeLog(L"NOT RESPONDING for " + std::to_wstring((int) seconds) + L" seconds (the dimming can not be updated)");
        /* where the main thread is stuck: read its position while it is paused,
        then let it go before doing anything that could wait on it */
        CONTEXT context = {};
        context.ContextFlags = CONTEXT_FULL;
        DWORD64 frames[40] = {};
        int count = 0;
        if (SuspendThread(mainThread) != (DWORD) -1) {
            if (GetThreadContext(mainThread, &context)) {
#if defined(_M_X64) || defined(__x86_64__)
                /* walk its stack with the unwind tables only: nothing here may
                allocate memory, the paused thread could be holding the heap lock */
                CONTEXT c = context;
                while (count < 40 && c.Rip) {
                    frames[count++] = c.Rip;
                    DWORD64 imageBase = 0;
                    PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(c.Rip, &imageBase, nullptr);
                    if (function) {
                        void* handlerData = nullptr;
                        DWORD64 establisher = 0;
                        RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, c.Rip, function, &c, &handlerData, &establisher, nullptr);
                    }
                    else {
                        /* a leaf function: the return address is on top of the stack.
                        read it safely, a bad pointer must not crash the program */
                        DWORD64 ret = 0;
                        SIZE_T read = 0;
                        if (!ReadProcessMemory(GetCurrentProcess(), (void*) c.Rsp, &ret, sizeof(ret), &read) || read != sizeof(ret)) {
                            break;
                        }
                        c.Rip = ret;
                        c.Rsp += 8;
                    }
                }
#elif defined(_M_IX86) || defined(__i386__)
                frames[count++] = context.Eip;
#endif
            }
            ResumeThread(mainThread);
        }
        if (count > 0) {
            initSymbols();
            std::wstring text = L"main thread is at:";
            for (int i = 0; i < count; i++) {
                text += L"\r\n      #" + std::to_wstring(i) + L"  " + describeAddress(frames[i]);
            }
            writeLog(text);
        }
        writeLog(resourceSummary());
        writeDump(nullptr, L"hang");
    }
    return 0;
}

void dimmer::installCrashHandlers() {
    /* room for the crash handler to run after a stack overflow */
    ULONG guarantee = 64 * 1024;
    SetThreadStackGuarantee(&guarantee);

    /* by default windows silently swallows crashes inside timer callbacks and
    the program goes on in a broken state; report them instead */
    BOOL suppress = FALSE;
    SetUserObjectInformationW(GetCurrentProcess(), UOI_TIMERPROC_EXCEPTION_SUPPRESSION, &suppress, sizeof(suppress));

    SetUnhandledExceptionFilter(onUnhandledException);
    std::set_terminate(onTerminate);
    signal(SIGABRT, onAbort);
#ifdef _MSC_VER
    _set_purecall_handler(onPureCall);
    _set_invalid_parameter_handler(onInvalidParameter);
    _set_abort_behavior(0, _WRITE_ABORT_MSG);
#else
    (void) onPureCall;
    (void) onInvalidParameter;
#endif

    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &mainThread,
        THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0);
    HANDLE watcher = CreateThread(nullptr, 64 * 1024, watchForHangs, nullptr, 0, nullptr);
    if (watcher) {
        CloseHandle(watcher);
    }
}

/* ---- runs that ended without a word ---- */

static std::wstring field(const std::wstring& text, const std::wstring& name) {
    size_t at = text.find(name + L"=");
    if (at == std::wstring::npos) return L"";
    at += name.size() + 1;
    size_t end = text.find(L'\n', at);
    return text.substr(at, end == std::wstring::npos ? std::wstring::npos : end - at);
}

static void writeRunFile() {
    static std::wstring started = nowText();
    std::string text = u16to8(
        L"pid=" + std::to_wstring(GetCurrentProcessId()) + L"\n" +
        L"version=" + std::wstring(getVersion()) + L"\n" +
        L"started=" + started + L"\n" +
        L"alive=" + nowText() + L"\n");
    stringToFile(runFile(), text);
}

/* what windows itself recorded about dimmer ending: "Application Error"
(crashes, including ones a program can not catch) and "Application Hang" */
static void logWindowsReports(bool crashLogged) {
    EVT_HANDLE query = EvtQuery(nullptr, L"Application",
        L"*[System[Provider[@Name='Application Error' or @Name='Application Hang' or @Name='Windows Error Reporting']"
        L" and TimeCreated[timediff(@SystemTime) <= 1209600000]]]",
        EvtQueryChannelPath | EvtQueryReverseDirection);
    if (!query) {
        writeLog(L"  (could not read the windows event log)");
        return;
    }
    int found = 0;
    EVT_HANDLE events[16];
    DWORD returned = 0;
    int seen = 0;
    while (found < 3 && seen < 200 && EvtNext(query, 16, events, 2000, 0, &returned)) {
        for (DWORD i = 0; i < returned; i++, seen++) {
            DWORD used = 0, count = 0;
            EvtRender(nullptr, events[i], EvtRenderEventXml, 0, nullptr, &used, &count);
            std::vector<wchar_t> xml(used / sizeof(wchar_t) + 1);
            if (found < 3 && EvtRender(nullptr, events[i], EvtRenderEventXml, (DWORD) (xml.size() * sizeof(wchar_t)), xml.data(), &used, &count)) {
                std::wstring text = xml.data();
                std::wstring lower = text;
                std::transform(lower.begin(), lower.end(), lower.begin(), ::towlower);
                if (lower.find(L"dimmer.exe") != std::wstring::npos) {
                    /* keep the time and the <Data> values */
                    std::wstring line = L"windows recorded:";
                    size_t t = text.find(L"SystemTime='");
                    if (t != std::wstring::npos) line += L" " + text.substr(t + 12, 19);
                    size_t p = text.find(L"Provider Name='");
                    if (p != std::wstring::npos) line += L" [" + text.substr(p + 15, text.find(L'\'', p + 15) - p - 15) + L"]";
                    for (size_t at = text.find(L"<Data"); at != std::wstring::npos; at = text.find(L"<Data", at + 1)) {
                        size_t open = text.find(L'>', at);
                        size_t close = text.find(L"</Data>", open);
                        if (open == std::wstring::npos || close == std::wstring::npos) break;
                        std::wstring value = text.substr(open + 1, close - open - 1);
                        if (!value.empty()) line += L" | " + value.substr(0, 200);
                    }
                    writeLog(line.substr(0, 1500));
                    found++;
                }
            }
            EvtClose(events[i]);
        }
    }
    EvtClose(query);
    if (!found && !crashLogged) {
        writeLog(L"  windows has no crash or hang report for dimmer.exe from the last 2 weeks "
            L"(so it was most likely closed or killed, not crashed)");
    }
}

void dimmer::beginRun(const std::vector<DWORD>& closedCopies) {
    std::wstring previous = u8to16(fileToString(runFile()));
    if (!previous.empty()) {
        DWORD pid = (DWORD) wcstoul(field(previous, L"pid").c_str(), nullptr, 10);
        bool closedByUs = std::find(closedCopies.begin(), closedCopies.end(), pid) != closedCopies.end();
        if (closedByUs) {
            writeLog(L"the previous run (pid " + std::to_wstring(pid) + L") was still going; this start replaced it");
        }
        else {
            writeLog(L"THE PREVIOUS RUN ENDED UNEXPECTEDLY: " + field(previous, L"version") +
                L", started " + field(previous, L"started") + L", last seen alive " + field(previous, L"alive") +
                L" (checked every minute)" +
                (field(previous, L"crashed") == L"1" ? L"; its crash report is above" : L"; it did not get to write a crash report"));
            logWindowsReports(field(previous, L"crashed") == L"1");
        }
    }
    writeRunFile();
    writeLog(L"resources at start: " + resourceSummary());
}

void dimmer::heartbeat() {
    lastAlive = (LONG64) awakeTime();
    beats++;
    if (beats % 30 == 0) {           /* every minute (called every 2 s) */
        writeRunFile();
    }
    if (beats % 300 == 0) {          /* every 10 minutes */
        writeLog(L"still running: " + resourceSummary());
    }
}

void dimmer::endRun(const std::wstring& reason) {
    writeLog(L"exited: " + reason + L"; " + resourceSummary());
    DeleteFile(runFile().c_str());
}
