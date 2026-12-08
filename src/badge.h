#pragma once
// "ResonanceTweaks x.y.z" under the game's own version text on its title and main menu screens.
//
// The game runs its screens as a state machine: one GlobalFlowStateClass_* object per screen
// (MENU_MAIN, PAUSE_MAIN, GAME_PLAY, LOADING...), with enter / exit / update virtuals (vtable
// slots 6, 7 and 9). Each hooked function gets a tiny stub that only counts the call
// (mov rax,&count; lock inc [rax]; jmp original), so no argument register is touched. The panel's
// 30 ms timer reads the counters: a screen whose update counter moved recently is active.
//
// The text is a separate click-through layered window owned by the game window, drawn with
// per-pixel alpha so it sits on the game like the game's own text. It never takes focus.

namespace badge {

struct StateHook {
    const char* name;
    uint32_t vtable;            // RVA of the class's vtable (checked before hooking)
    uint32_t fn[3];             // RVAs of enter / exit / update (slots 6, 7, 9); 0 = not hooked
    volatile LONG64 count[3];   // calls seen
    LONG64 seen[3];             // counts at the last tick
    DWORD lastUpdate;           // tick of the last update seen
    bool active;
};

// Functions shared by several states (the base class's) are left out: they can't tell states apart.
static StateHook g_states[] = {
    {"MENU", 0x2b31920, {0x109ab20, 0x109abb0, 0x109ac40}},
    {"MENU_LOGO", 0x2b31a68, {0x109a240, 0, 0}},
    {"MENU_MAIN", 0x2b31bc0, {0x109a5f0, 0x109a620, 0x109a630}},
    {"MENU_PAUSE", 0x2b335a8, {0x109aad0, 0x109aae0, 0x109aaf0}},
    {"MENU_SELECT_SLOT", 0x2b332f8, {0x1033570, 0, 0}},
    {"MENU_USER_AGREEMENTS", 0x2b32d98, {0x1032cd0, 0, 0}},
    {"MENU_WAITPROFILE", 0x2b31d18, {0x109ae10, 0x109aed0, 0x109aee0}},
    {"GAME", 0x2b30910, {0x10702f0, 0x10704e0, 0x10706e0}},
    {"GAME_PLAY", 0x2b30e70, {0x109c440, 0x109c470, 0x109c480}},
    {"PAUSE", 0x2b31278, {0x109b930, 0x109baa0, 0x109bc20}},
    {"PAUSE_MAIN", 0x2b313c0, {0x109b370, 0x109b480, 0x109b5b0}},
    {"LOADING", 0x2b2fbb0, {0x1099720, 0x1099af0, 0x1099cd0}},
};
static const int kSlots[3] = {6, 7, 9};
static const char* kWhat[3] = {"enter", "exit", "update"};
static bool g_hooked;
static HWND g_wnd, g_gameWnd;
static bool g_shown;
static int g_w, g_h;
static StateHook* g_lastEnter;  // the screen state entered last

static StateHook* State(const char* name) {
    for (auto& s : g_states)
        if (!strcmp(s.name, name)) return &s;
    return nullptr;
}

static void Install(HWND game) {
    g_gameWnd = game;
    auto base = (uint8_t*)GetModuleHandleW(nullptr);
    // One page of stubs, 32 bytes each.
    auto page = (uint8_t*)VirtualAlloc(nullptr, 4096, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!page) return;
    int n = 0, used = 0;
    for (auto& s : g_states) {
        void** vt = (void**)(base + s.vtable);
        for (int k = 0; k < 3; ++k) {
            if (!s.fn[k]) continue;
            uint8_t* target = base + s.fn[k];
            if (vt[kSlots[k]] != target) {  // another game version: leave this one alone
                Log("badge: %s %s not where expected", s.name, kWhat[k]);
                s.fn[k] = 0;
                continue;
            }
            uint8_t* st = page + used;
            used += 32;
            uint64_t cnt = (uint64_t)&s.count[k];
            st[0] = 0x48, st[1] = 0xB8, memcpy(st + 2, &cnt, 8);          // mov rax, &count
            st[10] = 0xF0, st[11] = 0x48, st[12] = 0xFF, st[13] = 0x00;   // lock inc qword [rax]
            st[14] = 0xFF, st[15] = 0x25, memset(st + 16, 0, 4);          // jmp [rip+0]
            void* orig = nullptr;
            if (MH_CreateHook(target, st, &orig) != MH_OK) { s.fn[k] = 0; continue; }
            memcpy(st + 20, &orig, 8);
            FlushInstructionCache(GetCurrentProcess(), st, 32);
            if (MH_EnableHook(target) != MH_OK) { s.fn[k] = 0; continue; }
            ++n;
        }
    }
    g_hooked = n > 0;
    Log("badge: %d screen-state functions hooked", n);
}

// ---------------------------------------------------------------- the text window

static void Render() {
    RECT gc;
    GetClientRect(g_gameWnd, &gc);
    int H = gc.bottom;
    if (H < 200) return;
    int px = (std::max)(12, (int)lroundf(H * 0.024f));
    HDC screen = GetDC(nullptr);
    HDC dc = CreateCompatibleDC(screen);
    HFONT f = CreateFontW(-px, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, ANTIALIASED_QUALITY, 0, L"Bahnschrift SemiLight Condensed");
    HGDIOBJ of = SelectObject(dc, f);
    const wchar_t* text = L"ResonanceTweaks " RTK_VERSION_W;
    SIZE ts{};
    GetTextExtentPoint32W(dc, text, (int)wcslen(text), &ts);
    int pad = (std::max)(2, px / 8);
    int w = ts.cx + pad * 2, h = ts.cy + pad * 2;
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ ob = SelectObject(dc, bmp);
    // Coverage masks: the text, and the same text offset as a soft shadow.
    std::vector<uint8_t> text_a(w * h), shadow_a(w * h);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    auto mask = [&](int dx, std::vector<uint8_t>& out) {
        memset(bits, 0, (size_t)w * h * 4);
        RECT r{pad + dx, pad + dx, w, h};
        DrawTextW(dc, text, -1, &r, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
        GdiFlush();
        auto p = (uint8_t*)bits;
        for (int i = 0; i < w * h; ++i) out[i] = (std::max)({p[i * 4], p[i * 4 + 1], p[i * 4 + 2]});
    };
    mask((std::max)(1, px / 14), shadow_a);
    mask(0, text_a);
    // Composite (premultiplied BGRA): text colour over a black shadow at 40%.
    const float tr = 236, tg = 230, tb = 218;
    auto p = (uint8_t*)bits;
    for (int i = 0; i < w * h; ++i) {
        float a = text_a[i] / 255.0f, s = shadow_a[i] / 255.0f * 0.4f;
        float outA = a + s * (1 - a);
        p[i * 4 + 0] = (uint8_t)lroundf(tb * a);
        p[i * 4 + 1] = (uint8_t)lroundf(tg * a);
        p[i * 4 + 2] = (uint8_t)lroundf(tr * a);
        p[i * 4 + 3] = (uint8_t)lroundf(outA * 255);
    }
    // Under the game's version text, right-aligned with it (measured at 16:9: right edge at
    // 95.3% of the width, its line ends at about 18.6% of the height).
    POINT org{0, 0};
    ClientToScreen(g_gameWnd, &org);
    POINT pos{org.x + (int)lroundf(gc.right * 0.953f) - w + pad, org.y + (int)lroundf(H * 0.186f)};
    SIZE sz{w, h};
    POINT src{0, 0};
    BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(g_wnd, screen, &pos, &sz, dc, &src, 0, &bf, ULW_ALPHA);
    g_w = w, g_h = h;
    SelectObject(dc, ob);
    SelectObject(dc, of);
    DeleteObject(bmp);
    DeleteObject(f);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
}

static LRESULT CALLBACK Proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
    if (m == WM_NCHITTEST) return HTTRANSPARENT;
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(h, m, wp, lp);
}

static void Create(HINSTANCE inst) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = Proc;
    wc.hInstance = inst;
    wc.lpszClassName = L"ResonanceTweaksBadge";
    RegisterClassW(&wc);
    g_wnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
                            wc.lpszClassName, L"", WS_POPUP, 0, 0, 1, 1, g_gameWnd, nullptr, inst, nullptr);
    if (!g_wnd) Log("badge: window failed: %lu", GetLastError());
}

// Every 30 ms from the panel's timer.
static void Tick(bool panelOpen) {
    if (!g_hooked || !g_wnd) return;
    DWORD now = GetTickCount();
    for (auto& s : g_states) {
        for (int k = 0; k < 3; ++k) {
            LONG64 c = s.count[k];
            if (c == s.seen[k]) continue;
            if (k == 0) g_lastEnter = &s;
            if (k < 2) Log("badge: %s %s", s.name, kWhat[k]);
            else s.lastUpdate = now;
            s.seen[k] = c;
        }
        bool active = s.fn[2] && s.lastUpdate && now - s.lastUpdate < 300;
        if (active != s.active) s.active = active, Log("badge: %s %s", s.name, active ? "running" : "stopped");
    }
    // The game shows its version on the title screen (MENU_LOGO, which has no update of its own:
    // its parent MENU runs) and the main menu.
    bool menu = State("MENU_MAIN")->active || (State("MENU")->active && g_lastEnter == State("MENU_LOGO"));
    bool want = menu && !panelOpen && !IsIconic(g_gameWnd) && GetForegroundWindow() == g_gameWnd;
    if (want) {
        static RECT last;
        RECT r;
        GetWindowRect(g_gameWnd, &r);
        if (!g_shown || memcmp(&r, &last, sizeof r)) last = r, Render();
        if (!g_shown) ShowWindow(g_wnd, SW_SHOWNOACTIVATE), g_shown = true;
    } else if (g_shown) {
        ShowWindow(g_wnd, SW_HIDE), g_shown = false;
    }
}

}  // namespace badge
