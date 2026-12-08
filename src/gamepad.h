#pragma once
// Controller support for the panel, from two sources that drive the same navigation (Nav):
//  - XInput (Xbox pads), polled every 30 ms from the panel's timer. While the panel is open the
//    game's XInputGetState calls get an idle pad. GameInput's IGameInput::GetCurrentReading /
//    GetNextReading are blanked the same way (hooked through an IGameInput object of our own;
//    the methods are shared code), though this game was never seen calling them.
//  - DualSense over HID. The game reads the DualSense itself (ReadFile + GetOverlappedResult on
//    the HID device; DS5 Bridge presents a Bluetooth pad as a USB one). Those reads are hooked:
//    every DualSense input report the game receives also drives the panel, and while the panel is
//    open the report is neutralised (sticks centred, no buttons) before the game sees it. Handles
//    are recognised by HidD_GetAttributes (Sony 054C, DualSense 0CE6 / Edge 0DF2), cached until
//    CloseHandle.

#include <xinput.h>
#include <hidsdi.h>
#include <unordered_map>
#pragma comment(lib, "xinput.lib")
#pragma comment(lib, "hid.lib")

namespace pad {

static volatile bool* g_block;  // = &g_open
static volatile bool g_used;    // the panel was last driven from the pad (footer hints)
static HWND g_panel, g_game;
static void (*g_toggle)(const char*);

// ---------------------------------------------------------------- navigation
// Buttons in XInput bits; the left stick is folded into the D-pad bits by the caller.
// L3 + R3 opens and closes the panel; in it: D-pad up/down selects (repeats when held),
// left/right changes the value, LB/RB change page, A changes, X resets to the game value,
// B closes. The results are posted as the keys the panel already understands.
struct NavState {
    WORD prev = 0;
    DWORD held[4] = {}, heldSince[4] = {}, lastRepeat[4] = {};
    bool swapArmed = false;
};

// Shoulder swap button (an XInput bit, 0 = off). It acts on release, and only for a tap that was
// not part of the L3 + R3 panel chord, so R3 or L3 can be used. While set, the game never sees
// the button (StripSwap), so the press doesn't also do whatever the game maps to it.
static volatile WORD g_swapButton;

static void Nav(NavState& s, WORD b, const char* via) {
    HWND fg = GetForegroundWindow();
    WORD sw = g_swapButton;
    if (fg != g_game && fg != g_panel) { s.prev = b, s.swapArmed = false; return; }
    DWORD now = GetTickCount();
    WORD pressed = b & ~s.prev, released = s.prev & ~b;
    s.prev = b;
    const WORD chord = XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB;
    if (sw) {
        if ((b & chord) == chord || *g_block) s.swapArmed = false;
        else if (pressed & sw) s.swapArmed = true;
        if ((released & sw) && s.swapArmed) s.swapArmed = false, cam::RequestSwap();
    }
    if ((b & chord) == chord && (pressed & chord)) { g_toggle(via); return; }
    if (!*g_block) return;
    auto key = [&](UINT vk) {
        if (!g_used) g_used = true, InvalidateRect(g_panel, nullptr, FALSE);
        PostMessageW(g_panel, WM_APP + 1, vk, 0);
    };
    if (pressed & XINPUT_GAMEPAD_A) key(VK_RIGHT);
    if (pressed & XINPUT_GAMEPAD_X) key(VK_BACK);
    if (pressed & XINPUT_GAMEPAD_B) key(VK_ESCAPE);
    if (pressed & XINPUT_GAMEPAD_RIGHT_SHOULDER) key('E');
    if (pressed & XINPUT_GAMEPAD_LEFT_SHOULDER) key('Q');
    static const WORD dirs[4] = {XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_RIGHT};
    static const UINT vks[4] = {VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT};
    for (int i = 0; i < 4; ++i) {
        if (!(b & dirs[i])) { s.held[i] = 0; continue; }
        if (!s.held[i]) { s.held[i] = 1, s.heldSince[i] = s.lastRepeat[i] = now; key(vks[i]); continue; }
        if (now - s.heldSince[i] >= 400 && now - s.lastRepeat[i] >= 90) s.lastRepeat[i] = now, key(vks[i]);
    }
}

// ---------------------------------------------------------------- XInput
static DWORD(WINAPI* oXInputGetState)(DWORD, XINPUT_STATE*);
static DWORD WINAPI hkXInputGetState(DWORD i, XINPUT_STATE* s) {
    DWORD r = oXInputGetState(i, s);
    if (r == ERROR_SUCCESS && g_block && *g_block && s) memset(&s->Gamepad, 0, sizeof s->Gamepad);
    else if (r == ERROR_SUCCESS && s) s->Gamepad.wButtons &= ~g_swapButton;
    return r;
}

// IGameInput vtable: 0-2 IUnknown, 3 GetCurrentTimestamp, 4 GetCurrentReading, 5 GetNextReading.
typedef HRESULT(STDMETHODCALLTYPE* ReadingFn)(void* self, UINT32 kind, void* device, void** reading);
static ReadingFn oGetCurrentReading, oGetNextReading;

// GameInputKind: controller axis/button/switch 0x2/0x4/0x8, keyboard 0x10, mouse 0x20, arcade stick
// 0x10000, flight stick 0x20000, gamepad 0x40000, racing wheel 0x80000, UI navigation 0x1000000.
static const UINT32 kPadKinds = 0xE | 0x10000 | 0x20000 | 0x40000 | 0x80000 | 0x1000000;
static bool BlockKind(UINT32 kind) { return g_block && *g_block && (kind & kPadKinds) && !(kind & 0x30); }
static HRESULT STDMETHODCALLTYPE hkGetCurrentReading(void* self, UINT32 kind, void* device, void** reading) {
    if (BlockKind(kind)) {
        if (reading) *reading = nullptr;
        return (HRESULT)0x838A0003;  // GAMEINPUT_E_READING_NOT_FOUND
    }
    return oGetCurrentReading(self, kind, device, reading);
}
static HRESULT STDMETHODCALLTYPE hkGetNextReading(void* ref, UINT32 kind, void* device, void** reading) {
    if (BlockKind(kind)) {
        if (reading) *reading = nullptr;
        return (HRESULT)0x838A0003;
    }
    return oGetNextReading(ref, kind, device, reading);
}

// GameInput.dll is loaded by the game after the panel starts, so this is retried from Poll.
static bool g_giDone;
static void TryGameInput() {
    HMODULE gi = GetModuleHandleW(L"GameInput.dll");
    auto create = gi ? (HRESULT(WINAPI*)(void**))GetProcAddress(gi, "GameInputCreate") : nullptr;
    if (!create) return;
    g_giDone = true;
    void* obj = nullptr;
    if (FAILED(create(&obj)) || !obj) { Log("pad: GameInputCreate failed"); return; }
    void** vt = *(void***)obj;
    if (MH_CreateHook(vt[4], (void*)hkGetCurrentReading, (void**)&oGetCurrentReading) == MH_OK && MH_EnableHook(vt[4]) == MH_OK &&
        MH_CreateHook(vt[5], (void*)hkGetNextReading, (void**)&oGetNextReading) == MH_OK && MH_EnableHook(vt[5]) == MH_OK)
        Log("pad: GameInput readings hooked");
    else
        Log("pad: GameInput hooks failed");
    // obj is kept: releasing the last reference could unload what the hooks point into.
}

// Polled every 30 ms from the panel's timer.
static void Poll() {
    static DWORD giTry;
    if (!g_giDone && GetTickCount() - giTry > 5000) giTry = GetTickCount(), TryGameInput();
    // Every connected pad is read and their buttons combined: a bridge tool can hold index 0 with
    // an idle virtual pad while the real one is at index 1. Indices with no pad are slow to query,
    // so they are only retried twice a second.
    auto get = oXInputGetState ? oXInputGetState : XInputGetState;
    static bool connected[4];
    static DWORD nextScan;
    DWORD now = GetTickCount();
    bool scan = now >= nextScan;
    if (scan) nextScan = now + 500;
    WORD b = 0;
    for (DWORD i = 0; i < 4; ++i) {
        if (!connected[i] && !scan) continue;
        XINPUT_STATE st{};
        connected[i] = get(i, &st) == ERROR_SUCCESS;
        if (!connected[i]) continue;
        const XINPUT_GAMEPAD& g = st.Gamepad;
        b |= g.wButtons;
        if (g.sThumbLY > 16000) b |= XINPUT_GAMEPAD_DPAD_UP;
        if (g.sThumbLY < -16000) b |= XINPUT_GAMEPAD_DPAD_DOWN;
        if (g.sThumbLX > 16000) b |= XINPUT_GAMEPAD_DPAD_RIGHT;
        if (g.sThumbLX < -16000) b |= XINPUT_GAMEPAD_DPAD_LEFT;
    }
    static NavState s;
    Nav(s, b, "controller");
}

// ---------------------------------------------------------------- DualSense (HID)
static SRWLOCK g_hidLock = SRWLOCK_INIT;
static std::unordered_map<HANDLE, bool> g_isPad;  // handle -> is a DualSense
struct PendingRead { BYTE* buf; DWORD len; };
static std::unordered_map<OVERLAPPED*, PendingRead> g_pending;

static bool IsPadHandle(HANDLE h) {
    AcquireSRWLockShared(&g_hidLock);
    auto it = g_isPad.find(h);
    bool known = it != g_isPad.end(), pad = known && it->second;
    ReleaseSRWLockShared(&g_hidLock);
    if (known) return pad;
    HIDD_ATTRIBUTES a{sizeof a};
    pad = HidD_GetAttributes(h, &a) && a.VendorID == 0x054C && (a.ProductID == 0x0CE6 || a.ProductID == 0x0DF2);
    AcquireSRWLockExclusive(&g_hidLock);
    g_isPad[h] = pad;
    ReleaseSRWLockExclusive(&g_hidLock);
    if (pad) Log("pad: game reads a DualSense over HID (handle %p, product %04x)", h, a.ProductID);
    return pad;
}

static uint32_t Crc32(const BYTE* p, size_t n, uint32_t c) {
    for (size_t i = 0; i < n; ++i) {
        c ^= p[i];
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
    }
    return c;
}

// An input report the game just received: USB report 0x01 (64 bytes) or Bluetooth 0x31 (78
// bytes, with a CRC-32 over 0xA1 + bytes 0..73 at 74). Layout from the report's data start d:
// d[0..3] sticks LX LY RX RY (0x80 centre, Y down), d[4..5] triggers, d[7] D-pad (low nibble,
// 0 = up clockwise, 8 = none) + square 0x10 cross 0x20 circle 0x40 triangle 0x80, d[8] L1 0x01
// R1 0x02 L2 0x04 R2 0x08 create 0x10 options 0x20 L3 0x40 R3 0x80, d[9] PS 0x01 touchpad 0x02.
static void OnReport(BYTE* r, DWORD n) {
    BYTE* d;
    bool bt;
    if (n == 64 && r[0] == 0x01) d = r + 1, bt = false;
    else if (n >= 78 && r[0] == 0x31) d = r + 2, bt = true;
    else return;
    static const WORD dpad[9] = {XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT,
                                 XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_DOWN,
                                 XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT,
                                 XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_LEFT, 0};
    WORD b = dpad[std::min(d[7] & 0xF, 8)];
    if (d[7] & 0x20) b |= XINPUT_GAMEPAD_A;
    if (d[7] & 0x10) b |= XINPUT_GAMEPAD_X;
    if (d[7] & 0x40) b |= XINPUT_GAMEPAD_B;
    if (d[7] & 0x80) b |= XINPUT_GAMEPAD_Y;
    if (d[8] & 0x01) b |= XINPUT_GAMEPAD_LEFT_SHOULDER;
    if (d[8] & 0x02) b |= XINPUT_GAMEPAD_RIGHT_SHOULDER;
    if (d[8] & 0x40) b |= XINPUT_GAMEPAD_LEFT_THUMB;
    if (d[8] & 0x80) b |= XINPUT_GAMEPAD_RIGHT_THUMB;
    if (d[8] & 0x10) b |= XINPUT_GAMEPAD_BACK;  // Create
    if (d[1] < 40) b |= XINPUT_GAMEPAD_DPAD_UP;
    if (d[1] > 215) b |= XINPUT_GAMEPAD_DPAD_DOWN;
    if (d[0] < 40) b |= XINPUT_GAMEPAD_DPAD_LEFT;
    if (d[0] > 215) b |= XINPUT_GAMEPAD_DPAD_RIGHT;
    static NavState s;
    Nav(s, b, "DualSense");
    bool both = (d[8] & 0xC0) == 0xC0;
    WORD sw = g_swapButton;
    BYTE swBits = (sw & XINPUT_GAMEPAD_RIGHT_THUMB ? 0x80 : 0) | (sw & XINPUT_GAMEPAD_LEFT_THUMB ? 0x40 : 0) |
                  (sw & XINPUT_GAMEPAD_BACK ? 0x10 : 0);  // R3, L3, Create
    if (!*g_block && !both && !(d[8] & swBits)) return;
    if (*g_block) {  // the game sees an idle pad
        d[0] = d[1] = d[2] = d[3] = 0x80;
        d[4] = d[5] = 0;
        d[7] = 0x08;
        d[8] = 0;
        d[9] &= ~0x03;
    } else {
        if (both) d[8] &= ~0xC0;  // the L3 + R3 chord opens the panel, not whatever the game does with it
        d[8] &= ~swBits;          // the shoulder swap button is ours
    }
    if (bt) {
        static const BYTE seed = 0xA1;
        uint32_t c = ~Crc32(r, 74, Crc32(&seed, 1, 0xFFFFFFFFu));
        memcpy(r + 74, &c, 4);
    }
}

static BOOL(WINAPI* oReadFile)(HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
static BOOL(WINAPI* oGetOverlappedResult)(HANDLE, LPOVERLAPPED, LPDWORD, BOOL);
static BOOL(WINAPI* oGetOverlappedResultEx)(HANDLE, LPOVERLAPPED, LPDWORD, DWORD, BOOL);
static BOOL(WINAPI* oCloseHandle)(HANDLE);

static BOOL WINAPI hkReadFile(HANDLE h, LPVOID buf, DWORD len, LPDWORD got, LPOVERLAPPED ov) {
    // The game reads one report at a time into a 2048-byte buffer; smaller reads are not pad reads.
    bool pad = len >= 64 && buf && IsPadHandle(h);
    if (pad && ov) {
        AcquireSRWLockExclusive(&g_hidLock);
        g_pending[ov] = {(BYTE*)buf, len};
        ReleaseSRWLockExclusive(&g_hidLock);
    }
    BOOL ok = oReadFile(h, buf, len, got, ov);
    if (pad && ok) {
        DWORD n = got ? *got : 0;
        if (!n && ov && ov->InternalHigh) n = (DWORD)ov->InternalHigh;
        if (n) OnReport((BYTE*)buf, n);
    }
    return ok;
}

static void Completed(LPOVERLAPPED ov, DWORD n) {
    if (!ov || !n) return;
    PendingRead p{};
    AcquireSRWLockShared(&g_hidLock);
    auto it = g_pending.find(ov);
    if (it != g_pending.end()) p = it->second;
    ReleaseSRWLockShared(&g_hidLock);
    if (p.buf && n <= p.len) OnReport(p.buf, n);
}

static BOOL WINAPI hkGetOverlappedResult(HANDLE h, LPOVERLAPPED ov, LPDWORD n, BOOL wait) {
    BOOL ok = oGetOverlappedResult(h, ov, n, wait);
    if (ok && n) Completed(ov, *n);
    return ok;
}

static BOOL WINAPI hkGetOverlappedResultEx(HANDLE h, LPOVERLAPPED ov, LPDWORD n, DWORD ms, BOOL alertable) {
    BOOL ok = oGetOverlappedResultEx(h, ov, n, ms, alertable);
    if (ok && n) Completed(ov, *n);
    return ok;
}

static BOOL WINAPI hkCloseHandle(HANDLE h) {
    AcquireSRWLockExclusive(&g_hidLock);
    g_isPad.erase(h);
    ReleaseSRWLockExclusive(&g_hidLock);
    return oCloseHandle(h);
}

// ---------------------------------------------------------------- install
static void Install(volatile bool* block, HWND panel, HWND game, void (*toggle)(const char*)) {
    g_block = block, g_panel = panel, g_game = game, g_toggle = toggle;
    HMODULE xi = GetModuleHandleW(L"xinput1_4.dll");
    if (!xi) xi = LoadLibraryW(L"xinput1_4.dll");
    void* f = xi ? (void*)GetProcAddress(xi, "XInputGetState") : nullptr;
    if (!f || MH_CreateHook(f, (void*)hkXInputGetState, (void**)&oXInputGetState) != MH_OK || MH_EnableHook(f) != MH_OK)
        Log("pad: XInputGetState hook failed");

    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    struct { const char* name; void* hook; void** orig; } hooks[] = {
        {"ReadFile", (void*)hkReadFile, (void**)&oReadFile},
        {"GetOverlappedResult", (void*)hkGetOverlappedResult, (void**)&oGetOverlappedResult},
        {"GetOverlappedResultEx", (void*)hkGetOverlappedResultEx, (void**)&oGetOverlappedResultEx},
        {"CloseHandle", (void*)hkCloseHandle, (void**)&oCloseHandle},
    };
    bool ok = true;
    for (auto& h : hooks) {
        void* t = (void*)GetProcAddress(k32, h.name);
        ok &= t && MH_CreateHook(t, h.hook, h.orig) == MH_OK;
    }
    ok &= MH_EnableHook(MH_ALL_HOOKS) == MH_OK;
    Log(ok ? "pad: XInput and HID read hooks installed" : "pad: some HID read hooks failed");
}

}  // namespace pad
