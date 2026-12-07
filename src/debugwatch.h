#pragma once
// Diagnostic only (ini [Debug] Watch=1): hardware data breakpoints on the draw-distance fields,
// logging each distinct instruction in the game that reads or writes them.
// DR0 watches the live settings (module copy). DR1..DR3 watch the render context's own copy of
// the settings (the per-frame copy made at game+18beb61, into [ctx+0xcc8]), up to three buffers.
#include <tlhelp32.h>

namespace dbgwatch {

static uintptr_t g_settings;
static volatile uintptr_t g_ctx[3];  // ctx copies + 8 (draw distance lod/fade)
static volatile LONG g_ctxCount;
static volatile LONG g_ctxGen;
static volatile LONG g_count;
static uintptr_t g_rips[256];
static uintptr_t g_mod;
static size_t g_modSize;

static LONG CALLBACK Handler(EXCEPTION_POINTERS* e) {
    if (e->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT* c = e->ContextRecord;
    if (!(c->Dr6 & 0xf)) return EXCEPTION_CONTINUE_SEARCH;
    uintptr_t rip = c->Rip;
    int which = (c->Dr6 & 1) ? 0 : (c->Dr6 & 2) ? 1 : (c->Dr6 & 4) ? 2 : 3;
    c->Dr6 = 0;
    // Per-frame copy into the render context: the copy function is a leaf, so [rsp] is its return.
    if (rip == g_mod + 0x1288a4a && c->Rdx == g_settings && *(uintptr_t*)c->Rsp == g_mod + 0x18beb66) {
        uintptr_t a = c->Rcx + 8;
        LONG n = g_ctxCount;
        bool known = false;
        for (LONG i = 0; i < n; ++i) known |= g_ctx[i] == a;
        if (!known && n < 2) {
            g_ctx[n] = a;
            g_ctxCount = n + 1;
            InterlockedIncrement(&g_ctxGen);
            Log("watch: render context settings copy #%ld at %p", n, (void*)c->Rcx);
        }
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (rip == g_mod + 0x1288a4a || rip == g_mod + 0x1288a4e) return EXCEPTION_CONTINUE_EXECUTION;
    LONG n = g_count;
    for (LONG i = 0; i < n && i < 256; ++i)
        if (g_rips[i] == rip) return EXCEPTION_CONTINUE_EXECUTION;
    LONG slot = InterlockedIncrement(&g_count) - 1;
    if (slot < 256) {
        g_rips[slot] = rip;
        bool inGame = rip >= g_mod && rip < g_mod + g_modSize;
        uintptr_t ret = *(uintptr_t*)c->Rsp;
        Log("watch[%d]: %s+%llx [rsp] %llx thread %lu rax %llx rbx %llx rcx %llx rdx %llx rsi %llx rdi %llx", which,
            inGame ? "game" : "other", (unsigned long long)(inGame ? rip - g_mod : rip),
            (unsigned long long)(ret >= g_mod && ret < g_mod + g_modSize ? ret - g_mod : ret), GetCurrentThreadId(),
            c->Rax, c->Rbx, c->Rcx, c->Rdx, c->Rsi, c->Rdi);
    }
    return EXCEPTION_CONTINUE_EXECUTION;
}

static void Arm(HANDLE t) {
    CONTEXT c{};
    c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    if (!GetThreadContext(t, &c)) return;
    c.Dr0 = g_settings + 8;
    c.Dr7 = 1 | (3ull << 16) | (2ull << 18);  // DR0: read/write, 8 bytes
    c.Dr3 = g_mod + 0x39b0d98;  // saved settings copy: +4..+0xb (draw distance lod at +8)
    c.Dr7 |= (1ull << 6) | (3ull << 28) | (2ull << 30);
    uintptr_t* drs[3] = {(uintptr_t*)&c.Dr1, (uintptr_t*)&c.Dr2, (uintptr_t*)&c.Dr3};
    for (LONG i = 0; i < g_ctxCount; ++i) {
        *drs[i] = g_ctx[i];
        int n = i + 1;
        c.Dr7 |= (1ull << (n * 2)) | (3ull << (16 + n * 4)) | (2ull << (18 + n * 4));
    }
    SetThreadContext(t, &c);
}

static DWORD WINAPI Thread(void*) {
    std::vector<DWORD> armed;
    LONG gen = 0;
    for (int round = 0; round < 1200; ++round) {  // 20 minutes, catching new threads
        if (g_ctxGen != gen) {  // new buffer found: re-arm every thread
            gen = g_ctxGen;
            armed.clear();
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
            Arm(t);
            ResumeThread(t);
            CloseHandle(t);
            armed.push_back(te.th32ThreadID);
        }
        CloseHandle(snap);
        if (round == 0) Log("watch armed on %zu threads", armed.size());
        Sleep(1000);
    }
    Log("watch: stopped arming new threads (%ld sites)", g_count);
    return 0;
}

static void Start(uint8_t* settings) {
    g_mod = (uintptr_t)GetModuleHandleW(nullptr);
    auto* nt = (IMAGE_NT_HEADERS*)(g_mod + ((IMAGE_DOS_HEADER*)g_mod)->e_lfanew);
    g_modSize = nt->OptionalHeader.SizeOfImage;
    g_settings = (uintptr_t)settings;
    AddVectoredExceptionHandler(1, Handler);
    CloseHandle(CreateThread(nullptr, 0, Thread, nullptr, 0, nullptr));
}

}  // namespace dbgwatch
