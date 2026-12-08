#pragma once
// Field of view. Every camera sets its vertical FOV (radians) through one tiny setter,
// `movss [rcx+0x3d0], xmm1; ret` (game+18f1990, the only copy of those bytes), which the
// renderer reads when it builds the projection. The game's own gameplay FOV is 50 degrees.
// The hook scales the value by (our FOV / 50) for the callers listed in kFovCallers, so the
// game's own zooms (aiming, focus) keep their ratio. Every distinct caller is logged once with
// the FOV it sets, to tell gameplay from cutscene cameras.

namespace cam {

static const float kGameFovDeg = 50.0f;
static volatile float g_scale = 1.0f;  // 1 = the game's FOV
static uintptr_t g_mod;
static void(__fastcall* oSetFov)(void* cam, float fov);  // 2nd argument = xmm1

// Distinct callers seen (return RVA), logged once each.
static volatile LONG64 g_seen[64];
static volatile LONG g_seenCount;

// Return RVAs whose FOV is scaled: game+f72179 sets the gameplay camera component's FOV
// ([component+0x35c]) every frame. Not scaled: game+22b0435 (a 27-degree view at startup),
// game+f737f3 (a component override at +0xa0) and game+f73cdd (a global degrees override).
static const uintptr_t kFovCallers[] = {0xf7217e};

static bool ScaleCaller(uintptr_t rva) {
    if (kFovCallers[0] == 0) return true;
    for (uintptr_t c : kFovCallers)
        if (c == rva) return true;
    return false;
}

// The gameplay caller keeps its camera component in rbx; a stub in front of the hook saves it.
static volatile uintptr_t g_rbx;
static uint8_t* volatile g_component;

static void __fastcall hkSetFov(void* camera, float fov) {
    uintptr_t rva = (uintptr_t)_ReturnAddress() - g_mod;
    if (rva == kFovCallers[0]) {
        uint8_t* c = (uint8_t*)g_rbx;
        if (c != g_component) {
            g_component = c;
            Log("camera: gameplay camera component %p", c);
        }
    }
    LONG n = g_seenCount;
    bool known = false;
    for (LONG i = 0; i < n && !known; ++i) known = (uintptr_t)g_seen[i] == rva;
    if (!known && n < 64 && InterlockedCompareExchange(&g_seenCount, n + 1, n) == n) {
        g_seen[n] = rva;
        Log("camera: FOV setter called from game+%llx with %.2f deg (camera %p)", (unsigned long long)rva,
            fov * 57.29578f, camera);
    }
    float s = g_scale;
    if (s != 1.0f && ScaleCaller(rva)) {
        fov *= s;
        if (fov > 2.7f) fov = 2.7f;  // the game's own clamp (155 degrees)
    }
    oSetFov(camera, fov);
}

// Sun shadow distance. The cascade setup (game+1b58940, rcx = view) reads the four cascade end
// distances as a float4 at [view+0x6d0]+0x460 (gameplay 5/20/80/150 m). The game rewrites them
// every frame (reset at game+19010c0, then blended from scene volumes), so scaling them on entry
// is live and never accumulates. The setup can run more than once a frame for one view: the
// values this hook wrote last are remembered per object and left alone when seen again.
static volatile float g_shadowScale = 1.0f;
static uintptr_t(__fastcall* oCascades)(uint8_t* view, void* a, void* b);

struct SplitCache { uint8_t* obj; float v[4]; };
static SplitCache g_splits[16];
static SRWLOCK g_splitLock = SRWLOCK_INIT;

static uintptr_t __fastcall hkCascades(uint8_t* view, void* a, void* b) {
    float s = g_shadowScale;
    uint8_t* obj = view ? *(uint8_t**)(view + 0x6d0) : nullptr;
    if (s != 1.0f && obj) {
        float* d = (float*)(obj + 0x460);
        AcquireSRWLockExclusive(&g_splitLock);
        SplitCache* slot = nullptr;
        for (auto& c : g_splits)
            if (c.obj == obj) { slot = &c; break; }
        if (!slot) {
            static int next;
            slot = &g_splits[next++ & 15];
            slot->obj = obj;
            memset(slot->v, 0, sizeof slot->v);
        }
        if (memcmp(slot->v, d, sizeof slot->v) && d[0] > 0 && d[3] < 1e5f) {
            for (int i = 0; i < 4; ++i) d[i] *= s;
            memcpy(slot->v, d, sizeof slot->v);
        }
        ReleaseSRWLockExclusive(&g_splitLock);
    }
    return oCascades(view, a, b);
}

// Camera distance, shoulder offset and height. The gameplay camera function ends by storing its
// eye at component+0x2c0, then handing the look-at target to the camera (game+18f1a20, called at
// game+f721bd) and the eye to the camera's scene node (generic node SetPosition, called at
// game+f721ef). Both points get the same offset: back along the view direction, sideways and up,
// so the view direction is kept. The game recomputes both every frame, so nothing accumulates.
// There is no collision for the extra distance.
static void(__fastcall* oSetTarget)(void* cam, const float* p);
static uintptr_t(__fastcall* oSetNodePos)(void* node, const float* p);
static volatile float g_camBack, g_camSide, g_camUp;  // metres
static float g_off[3];
static volatile bool g_offPending;
static const uintptr_t kTargetCall = 0xf721bd, kEyeCall = 0xf721ef;  // call sites in the gameplay camera function

// Shoulder swap: a key mirrors the camera to the other shoulder; it glides over in about a
// quarter of a second instead of jumping. The game's own camera already sits to the right of
// Sophia (about 0.6 m, measured from her screen position at several offsets), so the mirror of
// a total offset (game + ours) s + b is -(s + b), i.e. ours becomes -s - 2b.
static const float kGameShoulder = 0.6f;
static volatile int g_swapKey;          // virtual key, 0 = off
static volatile float g_sideTarget = 1.0f;  // +1 or -1
static float g_sideCur = 1.0f;
static LARGE_INTEGER g_sideTime;

static float SideFactor() {
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    float dt = g_sideTime.QuadPart ? (float)(now.QuadPart - g_sideTime.QuadPart) / freq.QuadPart : 0.0f;
    g_sideTime = now;
    float t = g_sideTarget, k = dt * 12.0f;
    if (k > 1.0f || dt < 0) k = 1.0f;
    g_sideCur += (t - g_sideCur) * k;
    if (fabsf(t - g_sideCur) < 0.002f) g_sideCur = t;
    return g_sideCur;
}

// The key arrives as a window message (GameProc) and is also polled every 30 ms from the
// panel's timer; the same press is acted on once.
static void RequestSwap() {
    static volatile LONG last;
    LONG now = (LONG)GetTickCount(), l = last;
    if (now - l < 200 || InterlockedCompareExchange(&last, now, l) != l) return;
    g_sideTarget = -g_sideTarget;
}

static void PollSwapKey(SHORT(WINAPI* keyState)(int)) {
    static bool prev;
    int vk = g_swapKey;
    bool down = vk && keyState(vk) < 0;
    if (down && !prev) RequestSwap();
    prev = down;
}

// Window message for the swap key? (keys: first press only, not auto-repeat)
static bool IsSwapMessage(UINT msg, WPARAM wp, LPARAM lp) {
    int vk = g_swapKey;
    if (!vk) return false;
    switch (msg) {
        case WM_KEYDOWN: case WM_SYSKEYDOWN: return (int)wp == vk && !(lp & (1 << 30));
        case WM_MBUTTONDOWN: return vk == VK_MBUTTON;
        case WM_XBUTTONDOWN: return vk == (HIWORD(wp) == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2);
    }
    return false;
}

static void __fastcall hkSetTarget(void* cam, const float* p) {
    uintptr_t rva = (uintptr_t)_ReturnAddress() - g_mod;
    float sf = SideFactor();  // +1 the normal side, -1 mirrored
    float back = g_camBack, side = sf * (g_camSide + kGameShoulder) - kGameShoulder, up = g_camUp;
    if (fabsf(side) < 1e-5f) side = 0;
    uint8_t* comp = g_component;
    if (rva != kTargetCall + 5 || !comp || (back == 0 && side == 0 && up == 0)) return oSetTarget(cam, p);
    const float* eye = (const float*)(comp + 0x2c0);
    float f[3] = {p[0] - eye[0], p[1] - eye[1], p[2] - eye[2]};
    float len = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
    if (!(len > 1e-4f && len < 1e4f)) return oSetTarget(cam, p);
    for (float& x : f) x /= len;
    float r[3] = {-f[2], 0, f[0]};  // horizontal, perpendicular to the view (Y is up)
    float rl = sqrtf(r[0] * r[0] + r[2] * r[2]);
    if (rl > 1e-4f) r[0] /= rl, r[2] /= rl;
    for (int i = 0; i < 3; ++i) g_off[i] = -f[i] * back + r[i] * side;
    g_off[1] += up;
    g_offPending = true;
    float q[3] = {p[0] + g_off[0], p[1] + g_off[1], p[2] + g_off[2]};
    oSetTarget(cam, q);
}

static uintptr_t __fastcall hkSetNodePos(void* node, const float* p) {
    if (g_offPending && (uintptr_t)_ReturnAddress() - g_mod == kEyeCall + 5) {
        g_offPending = false;
        float q[3] = {p[0] + g_off[0], p[1] + g_off[1], p[2] + g_off[2]};
        return oSetNodePos(node, q);
    }
    return oSetNodePos(node, p);
}

static uint8_t* CallTarget(uint8_t* base, uintptr_t site) {
    uint8_t* c = base + site;
    if (*c != 0xE8) return nullptr;
    int32_t rel;
    memcpy(&rel, c + 1, 4);
    return c + 5 + rel;
}

static uint8_t* FindCode(uint8_t* base, const uint8_t* pat, size_t n) {
    auto nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    auto sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        uint8_t* p = base + sec->VirtualAddress;
        uint8_t* end = p + sec->Misc.VirtualSize - n;
        for (; p < end; ++p)
            if (p[0] == pat[0] && !memcmp(p, pat, n)) return p;
    }
    return nullptr;
}

static void InstallShadows(uint8_t* base) {
    // Prologue up to the stack-probe call (its displacement is relative, so left out).
    static const uint8_t pat[] = {0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x56,
                                  0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0xAC,
                                  0x24, 0x00, 0xEE, 0xFF, 0xFF, 0xB8, 0x00, 0x13, 0x00, 0x00, 0xE8};
    uint8_t* f = FindCode(base, pat, sizeof pat);
    if (!f) { Log("shadows: cascade setup not found"); return; }
    if (MH_CreateHook(f, (void*)hkCascades, (void**)&oCascades) != MH_OK || MH_EnableHook(f) != MH_OK) {
        Log("shadows: cascade hook failed");
        return;
    }
    Log("shadows: cascade setup hooked at game+%llx", (unsigned long long)(f - base));
}

// The distance/offset hooks rely on fixed call sites in the gameplay camera function, so each one
// is checked to call what it should; any mismatch (another game version) leaves them off.
static void InstallOffsets(uint8_t* base, uint8_t* fovSetter) {
    static const uint8_t posPat[] = {0xF2, 0x0F, 0x10, 0x02, 0xF2, 0x0F, 0x11, 0x81, 0x88, 0x04, 0x00, 0x00,
                                     0x8B, 0x42, 0x08, 0x89, 0x81, 0x90, 0x04, 0x00, 0x00, 0xC3};
    uint8_t* sp = FindCode(base, posPat, sizeof posPat);
    uint8_t* np = CallTarget(base, kEyeCall);
    if (!sp || CallTarget(base, kTargetCall) != sp || !np || CallTarget(base, kFovCallers[0] - 5) != fovSetter) {
        Log("camera: gameplay camera code differs from this add-on's game version; distance/offset off");
        return;
    }
    if (MH_CreateHook(sp, (void*)hkSetTarget, (void**)&oSetTarget) == MH_OK && MH_EnableHook(sp) == MH_OK &&
        MH_CreateHook(np, (void*)hkSetNodePos, (void**)&oSetNodePos) == MH_OK && MH_EnableHook(np) == MH_OK)
        Log("camera: target setter game+%llx and node setter game+%llx hooked", (unsigned long long)(sp - base),
            (unsigned long long)(np - base));
    else
        Log("camera: distance/offset hooks failed");
}

static void Install() {
    auto base = (uint8_t*)GetModuleHandleW(nullptr);
    g_mod = (uintptr_t)base;
    InstallShadows(base);
    static const uint8_t pat[] = {0xF3, 0x0F, 0x11, 0x89, 0xD0, 0x03, 0x00, 0x00, 0xC3};
    uint8_t* found = nullptr;
    for (uint8_t* p = base; !found && (p = FindCode(p, pat, sizeof pat)) != nullptr;) {
        if (p[-1] == 0xCC || p[-1] == 0xC3) found = p;  // function start only
        else break;
    }
    if (!found) { Log("camera: FOV setter not found"); return; }
    // Stub in front of the hook: mov rax, &g_rbx; mov [rax], rbx; mov rax, hkSetFov; jmp rax
    auto stub = (uint8_t*)VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!stub) { Log("camera: no stub memory"); return; }
    uint8_t* s = stub;
    auto imm64 = [&](uint64_t v) { memcpy(s, &v, 8), s += 8; };
    *s++ = 0x48, *s++ = 0xB8, imm64((uint64_t)&g_rbx);
    *s++ = 0x48, *s++ = 0x89, *s++ = 0x18;
    *s++ = 0x48, *s++ = 0xB8, imm64((uint64_t)&hkSetFov);
    *s++ = 0xFF, *s++ = 0xE0;
    FlushInstructionCache(GetCurrentProcess(), stub, 64);
    if (MH_CreateHook(found, stub, (void**)&oSetFov) != MH_OK || MH_EnableHook(found) != MH_OK) {
        Log("camera: FOV hook failed");
        return;
    }
    Log("camera: FOV setter hooked at game+%llx", (unsigned long long)(found - base));
    InstallOffsets(base, found);
}

}  // namespace cam
