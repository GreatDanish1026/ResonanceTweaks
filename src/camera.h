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

static void __fastcall hkSetFov(void* camera, float fov) {
    uintptr_t rva = (uintptr_t)_ReturnAddress() - g_mod;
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

static void InstallShadows() {
    auto base = (uint8_t*)GetModuleHandleW(nullptr);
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

static void Install() {
    InstallShadows();
    auto base = (uint8_t*)GetModuleHandleW(nullptr);
    g_mod = (uintptr_t)base;
    auto nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    auto sec = IMAGE_FIRST_SECTION(nt);
    static const uint8_t pat[] = {0xF3, 0x0F, 0x11, 0x89, 0xD0, 0x03, 0x00, 0x00, 0xC3};
    uint8_t* found = nullptr;
    for (int i = 0; i < nt->FileHeader.NumberOfSections && !found; ++i, ++sec) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        uint8_t* p = base + sec->VirtualAddress;
        uint8_t* end = p + sec->Misc.VirtualSize - sizeof(pat);
        for (; p < end; ++p)
            if (p[0] == 0xF3 && !memcmp(p, pat, sizeof(pat))) {
                if (p[-1] != 0xCC && p[-1] != 0xC3) continue;  // function start only
                found = p;
                break;
            }
    }
    if (!found) { Log("camera: FOV setter not found"); return; }
    if (MH_CreateHook(found, (void*)hkSetFov, (void**)&oSetFov) != MH_OK || MH_EnableHook(found) != MH_OK) {
        Log("camera: FOV hook failed");
        return;
    }
    Log("camera: FOV setter hooked at game+%llx", (unsigned long long)(found - base));
}

}  // namespace cam
