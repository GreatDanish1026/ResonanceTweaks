#pragma once
// Controller support for the panel. The panel reads the pad itself through XInput (Xbox pads,
// and DualSense pads bridged to a virtual Xbox pad). While the panel is open the game must not
// see the pad, so the ways the game reads it are hooked: XInputGetState, and GameInput's
// IGameInput::GetCurrentReading / GetNextReading (hooked through an IGameInput object of our own;
// the methods are shared code, so the game's calls go through the same hooks).

#include <xinput.h>
#pragma comment(lib, "xinput.lib")

namespace pad {

static volatile LONG g_xiCalls, g_giCurCalls, g_giNextCalls;
static volatile bool* g_block;  // = &g_open
static volatile bool g_used;    // the panel was last driven from the pad (footer hints)

static DWORD(WINAPI* oXInputGetState)(DWORD, XINPUT_STATE*);
static DWORD WINAPI hkXInputGetState(DWORD i, XINPUT_STATE* s) {
    InterlockedIncrement(&g_xiCalls);
    DWORD r = oXInputGetState(i, s);
    if (r == ERROR_SUCCESS && g_block && *g_block && s) memset(&s->Gamepad, 0, sizeof s->Gamepad);
    return r;
}

// IGameInput vtable: 0-2 IUnknown, 3 GetCurrentTimestamp, 4 GetCurrentReading, 5 GetNextReading.
typedef HRESULT(STDMETHODCALLTYPE* ReadingFn)(void* self, UINT32 kind, void* device, void** reading);
static ReadingFn oGetCurrentReading, oGetNextReading;
static volatile LONG g_giKinds;

// GameInputKind: controller axis/button/switch 0x2/0x4/0x8, keyboard 0x10, mouse 0x20, arcade stick
// 0x10000, flight stick 0x20000, gamepad 0x40000, racing wheel 0x80000, UI navigation 0x1000000.
static const UINT32 kPadKinds = 0xE | 0x10000 | 0x20000 | 0x40000 | 0x80000 | 0x1000000;
static bool BlockKind(UINT32 kind) { return g_block && *g_block && (kind & kPadKinds) && !(kind & 0x30); }
static HRESULT STDMETHODCALLTYPE hkGetCurrentReading(void* self, UINT32 kind, void* device, void** reading) {
    InterlockedIncrement(&g_giCurCalls);
    InterlockedOr(&g_giKinds, (LONG)kind);
    if (BlockKind(kind)) {
        if (reading) *reading = nullptr;
        return (HRESULT)0x838A0003;  // GAMEINPUT_E_READING_NOT_FOUND
    }
    return oGetCurrentReading(self, kind, device, reading);
}
static HRESULT STDMETHODCALLTYPE hkGetNextReading(void* ref, UINT32 kind, void* device, void** reading) {
    InterlockedIncrement(&g_giNextCalls);
    InterlockedOr(&g_giKinds, (LONG)kind);
    if (BlockKind(kind)) {
        if (reading) *reading = nullptr;
        return (HRESULT)0x838A0003;
    }
    return oGetNextReading(ref, kind, device, reading);
}

static void Install(volatile bool* block) {
    g_block = block;
    HMODULE xi = GetModuleHandleW(L"xinput1_4.dll");
    if (!xi) xi = LoadLibraryW(L"xinput1_4.dll");
    void* f = xi ? (void*)GetProcAddress(xi, "XInputGetState") : nullptr;
    if (f && MH_CreateHook(f, (void*)hkXInputGetState, (void**)&oXInputGetState) == MH_OK && MH_EnableHook(f) == MH_OK)
        Log("pad: XInputGetState hooked");
    else
        Log("pad: XInputGetState hook failed");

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
        Log("pad: GameInput readings hooked (%p, %p)", vt[4], vt[5]);
    else
        Log("pad: GameInput hooks failed");
    // obj is kept: releasing the last reference could unload what the hooks point into.
}

// Panel navigation from the pad, polled every 30 ms. L3 + R3 (both sticks pressed) opens and
// closes the panel; in it: D-pad or left stick up/down selects (repeats when held), left/right
// changes the value, LB/RB change page, A changes, X resets to the game value, B closes.
// The results are posted as the keys the panel already understands.
static void Poll(HWND panel, bool open, void (*toggle)(const char*)) {
    static DWORD giTry;
    if (!g_giDone && GetTickCount() - giTry > 5000) giTry = GetTickCount(), TryGameInput();
    XINPUT_STATE st{};
    auto get = oXInputGetState ? oXInputGetState : XInputGetState;
    static DWORD lastIndex, nextTry;
    DWORD now = GetTickCount();
    bool ok = false;
    if (get(lastIndex, &st) == ERROR_SUCCESS) ok = true;
    else if (now >= nextTry) {  // look for another pad at most twice a second (missing pads are slow to query)
        nextTry = now + 500;
        for (DWORD i = 0; i < 4 && !ok; ++i)
            if (i != lastIndex && get(i, &st) == ERROR_SUCCESS) lastIndex = i, ok = true;
    }
    static WORD prevBtn;
    static DWORD held[4], heldSince[4], lastRepeat[4];
    static int connLogged = -1;
    if (ok != (connLogged == 1)) {
        connLogged = ok;
        Log("pad: controller %s (XInput index %lu)", ok ? "connected" : "not found", lastIndex);
    }
    if (!ok) { prevBtn = 0; return; }
    static int changes;
    if (st.Gamepad.wButtons != prevBtn && changes < 40) {  // diagnostics: first button changes
        ++changes;
        Log("pad: buttons %04x (index %lu, packet %lu)", st.Gamepad.wButtons, lastIndex, st.dwPacketNumber);
    }
    const XINPUT_GAMEPAD& g = st.Gamepad;
    WORD b = g.wButtons;
    if (g.sThumbLY > 16000) b |= XINPUT_GAMEPAD_DPAD_UP;
    if (g.sThumbLY < -16000) b |= XINPUT_GAMEPAD_DPAD_DOWN;
    if (g.sThumbLX > 16000) b |= XINPUT_GAMEPAD_DPAD_RIGHT;
    if (g.sThumbLX < -16000) b |= XINPUT_GAMEPAD_DPAD_LEFT;
    WORD pressed = b & ~prevBtn;
    prevBtn = b;
    const WORD chord = XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB;
    if ((b & chord) == chord && (pressed & chord)) { toggle("controller"); return; }
    if (!open) return;
    auto key = [&](UINT vk) {
        if (!g_used) g_used = true, InvalidateRect(panel, nullptr, FALSE);
        PostMessageW(panel, WM_APP + 1, vk, 0);
    };
    if (pressed & XINPUT_GAMEPAD_A) key(VK_RIGHT);
    if (pressed & XINPUT_GAMEPAD_X) key(VK_BACK);
    if (pressed & XINPUT_GAMEPAD_B) key(VK_ESCAPE);
    if (pressed & XINPUT_GAMEPAD_RIGHT_SHOULDER) key('E');
    if (pressed & XINPUT_GAMEPAD_LEFT_SHOULDER) key('Q');
    static const WORD dirs[4] = {XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_RIGHT};
    static const UINT vks[4] = {VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT};
    for (int i = 0; i < 4; ++i) {
        if (!(b & dirs[i])) { held[i] = 0; continue; }
        if (!held[i]) { held[i] = 1, heldSince[i] = lastRepeat[i] = now; key(vks[i]); continue; }
        if (now - heldSince[i] >= 400 && now - lastRepeat[i] >= 90) lastRepeat[i] = now, key(vks[i]);
    }
}


}  // namespace pad
