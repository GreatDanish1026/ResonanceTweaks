#pragma once
// Diagnostic only (ini [Debug] AddrWatch=1): a hardware data breakpoint (DR0) on any address,
// given at run time in "ResonanceTweaks.watch" next to the game's exe as "<hex address> [w|rw]".
// Each distinct instruction that hits it is logged once with its return address and registers.
// The file is re-read every second; deleting it disarms. (An external debugger closes the game.)
#include <tlhelp32.h>

namespace addrwatch {

static uintptr_t g_mod, g_modSize;
static volatile uintptr_t g_addr;
static volatile LONG g_rw = 1;
static volatile LONG g_count;
static uintptr_t g_rips[128];

static uintptr_t Rel(uintptr_t a) { return a >= g_mod && a < g_mod + g_modSize ? a - g_mod : a; }

static LONG CALLBACK Handler(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT* c = e->ContextRecord;
    if (!(c->Dr6 & 1)) return EXCEPTION_CONTINUE_SEARCH;
    c->Dr6 = 0;
    uintptr_t rip = c->Rip;  // the instruction after the access
    LONG n = g_count;
    for (LONG i = 0; i < n && i < 128; ++i)
        if (g_rips[i] == rip) return EXCEPTION_CONTINUE_EXECUTION;
    LONG slot = InterlockedIncrement(&g_count) - 1;
    if (slot < 128) {
        g_rips[slot] = rip;
        float v = *(float*)g_addr;
        Log("addrwatch: hit after game+%llx [rsp] %llx value %g thread %lu rax %llx rbx %llx rcx %llx rdx %llx rsi %llx rdi %llx",
            (unsigned long long)Rel(rip), (unsigned long long)Rel(*(uintptr_t*)c->Rsp), v, GetCurrentThreadId(), c->Rax,
            c->Rbx, c->Rcx, c->Rdx, c->Rsi, c->Rdi);
    }
    return EXCEPTION_CONTINUE_EXECUTION;
}

static void Arm(HANDLE t, uintptr_t addr, LONG rw) {
    CONTEXT c{};
    c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (!GetThreadContext(t, &c)) return;
    c.Dr0 = addr;
    c.Dr7 &= ~0xF0003ull;
    if (addr) c.Dr7 |= 1 | ((rw ? 3ull : 1ull) << 16) | (3ull << 18);  // 4 bytes
    c.Dr6 = 0;
    SetThreadContext(t, &c);
}

static DWORD WINAPI Thread(void*) {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (wchar_t* s = wcsrchr(path, L'\\')) wcscpy_s(s + 1, MAX_PATH - (s + 1 - path), L"ResonanceTweaks.watch");
    std::vector<DWORD> armed;
    uintptr_t cur = 0;
    LONG curRw = 0;
    for (;;) {
        uintptr_t want = 0;
        LONG rw = 0;
        if (FILE* f = _wfopen(path, L"r")) {
            char buf[64] = {};
            fgets(buf, sizeof buf, f);
            fclose(f);
            want = (uintptr_t)strtoull(buf, nullptr, 16);
            rw = strstr(buf, "rw") ? 1 : 0;
        }
        if (want != cur || rw != curRw) {
            cur = want, curRw = rw;
            g_addr = want, g_rw = rw;
            g_count = 0;
            armed.clear();
            Log("addrwatch: %s %p (%s)", want ? "watching" : "disarmed", (void*)want, rw ? "read/write" : "write");
        }
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        THREADENTRY32 te{sizeof te};
        DWORD self = GetCurrentThreadId(), pid = GetCurrentProcessId();
        for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
            if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
            if (std::find(armed.begin(), armed.end(), te.th32ThreadID) != armed.end()) continue;
            HANDLE t = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, te.th32ThreadID);
            if (!t) continue;
            SuspendThread(t);
            Arm(t, cur, curRw);
            ResumeThread(t);
            CloseHandle(t);
            armed.push_back(te.th32ThreadID);
        }
        CloseHandle(snap);
        Sleep(1000);
    }
}

static void Start() {
    g_mod = (uintptr_t)GetModuleHandleW(nullptr);
    auto* nt = (IMAGE_NT_HEADERS*)(g_mod + ((IMAGE_DOS_HEADER*)g_mod)->e_lfanew);
    g_modSize = nt->OptionalHeader.SizeOfImage;
    AddVectoredExceptionHandler(1, Handler);
    CloseHandle(CreateThread(nullptr, 0, Thread, nullptr, 0, nullptr));
    Log("addrwatch: enabled");
}

}  // namespace addrwatch
