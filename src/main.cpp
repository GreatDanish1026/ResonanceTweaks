// ResonanceTweaks: live graphics settings for Resonance: A Plague Tale Legacy.
// Loaded as an ASI plugin. Press F1 in game to open the panel.
//
// The game keeps its graphics settings in one global struct (parsed from ENGINESETTINGS).
// Effect switches and many quality values are read from it every frame, so writing the
// struct changes them live. We find the struct by pattern: the renderer checks features with
//   lea rcx,[rip+settings] ; call IsFeatureEnabled ; test al,al
// and IsFeatureEnabled starts with  mov r8,rcx ; cmp rdx,imm32.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <xinput.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <cwchar>
#include <map>
#include <vector>
#include <string>
#include "version.h"
#include "MinHook.h"
#include <algorithm>

// ---------------------------------------------------------------- logging

static HMODULE g_self;
static wchar_t g_dir[MAX_PATH];  // folder of the ASI, with trailing backslash
static FILE* g_log;
static SRWLOCK g_logLock = SRWLOCK_INIT;

static void Log(const char* fmt, ...) {
    AcquireSRWLockExclusive(&g_logLock);
    if (g_log) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        fprintf(g_log, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
        va_list a;
        va_start(a, fmt);
        vfprintf(g_log, fmt, a);
        va_end(a);
        fputc('\n', g_log);
        fflush(g_log);
    }
    ReleaseSRWLockExclusive(&g_logLock);
}

// ---------------------------------------------------------------- settings struct

static uint8_t* g_settings;  // the game's live graphics settings struct
static bool g_settingsValid;  // parsed (sane values seen)

static bool FindSettings() {
    auto base = (uint8_t*)GetModuleHandleW(nullptr);
    auto dos = (IMAGE_DOS_HEADER*)base;
    auto nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    auto sec = IMAGE_FIRST_SECTION(nt);
    uint8_t* text = nullptr;
    size_t textSize = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        if (!memcmp(sec[i].Name, ".text", 5)) {
            text = base + sec[i].VirtualAddress;
            textSize = sec[i].Misc.VirtualSize;
        }
    if (!text) return false;
    std::map<std::pair<uint8_t*, uint8_t*>, int> counts;
    for (size_t i = 0; i + 16 < textSize; ++i) {
        uint8_t* p = text + i;
        if (p[0] != 0x48 || p[1] != 0x8D || p[2] != 0x0D || p[7] != 0xE8 || p[12] != 0x84 || p[13] != 0xC0) continue;
        uint8_t* s = p + 7 + *(int32_t*)(p + 3);
        uint8_t* f = p + 12 + *(int32_t*)(p + 8);
        if (f < text || f + 8 > text + textSize) continue;
        // mov r8,rcx ; cmp rdx,imm32
        if (f[0] != 0x4C || f[1] != 0x8B || f[2] != 0xC1 || f[3] != 0x48 || f[4] != 0x81 || f[5] != 0xFA) continue;
        ++counts[{s, f}];
    }
    int best = 0;
    for (auto& [k, n] : counts)
        if (n > best) best = n, g_settings = k.first;
    Log("settings struct: %p (%d feature checks, %zu candidates), module %p", g_settings, best, counts.size(), base);
    return best >= 10;
}

template <class T> static T Rd(int off) { T v; memcpy(&v, g_settings + off, sizeof v); return v; }
template <class T> static void Wr(int off, T v) { memcpy(g_settings + off, &v, sizeof v); }

static bool SettingsSane() {
    int slices = Rd<int>(0x38), size = Rd<int>(0x3c);
    float pom = Rd<float>(0x24), dd = Rd<float>(0x8);
    return slices >= 1 && slices <= 4 && size >= 128 && size <= 16384 && pom >= 0 && pom <= 100 && dd >= 0.1f && dd <= 10;
}

// ---------------------------------------------------------------- options

enum Kind { kToggle, kChoice, kFloat };
enum Type { tByte, tInt, tFloat };

struct Option {
    int page;
    const wchar_t* key;     // ini key
    const wchar_t* label;
    const wchar_t* help;
    Kind kind;
    Type type;
    std::vector<int> offs;  // fields written with the same value
    float minv = 0, maxv = 1, step = 1;
    std::vector<const wchar_t*> names;  // kChoice labels
    std::vector<float> values;          // kChoice stored values (default: index)
    const wchar_t* fmt = L"%.2f";       // kFloat display
    bool reload = false;    // applied through the game's settings-changed path (see ApplyReload)
    bool restart = false;   // read by the game at startup only (Ray Reconstruction, see rr.h)
    bool entry = false;     // also written into the game's settings entry (see WriteBoth)
    bool mgr = false;       // float field of the settings manager, not the settings struct
    bool preset = false;    // the preset chooser (sets other options; see ApplyPreset)
    int action = 0;         // a button: 1 measure each option, 2 measure presets (measure.h)
    bool hook = false;      // held by a code hook, not a settings field (camera.h)
    // state
    bool set = false;       // overriding the game
    float value = 0;        // our value (stored representation)
    float native = 0;       // the game's own value
    bool haveNative = false;
    float written = NAN;    // what we last wrote
};

static const wchar_t* kQuality[] = {L"Low", L"Medium", L"High", L"Ultra"};
static std::vector<Option> g_opts;
static SRWLOCK g_optLock = SRWLOCK_INIT;
static const wchar_t* kPages[] = {L"Presets", L"Effects", L"Lighting", L"Shadows", L"Detail", L"Ray tracing", L"Camera"};
static const int kPageCount = 7;

// Quality presets: overrides for the listed options; every other preset option goes back to the
// game. Look-and-taste options (effects, exposure) and Ray Reconstruction are never touched.
struct Preset {
    const wchar_t* name;
    std::vector<std::pair<const wchar_t*, float>> vals;
};
static const Preset kPresets[] = {
    {L"Game", {}},
    // Measure presets 2026-12-08 (save XIV, 4K, DLSS Quality + RR, RTX 5080), after ray tracing was
    // taken out of the presets (it is experimental): Game 14.0 ms, Ultra+ 16.6 (+19%),
    // Cinematic 16.9 (+21%). Presets never touch the Ray tracing page.
    {L"Ultra+", {{L"ShadowMapSize", 8192.f}, {L"SunShadowCulling", 0.05f}, {L"LocalShadowCulling", 0.01f},
                 {L"AOFullRes", 1.f}, {L"AOQuality", 3.f}, {L"SSRHalfRes", 0.f}, {L"SSRQuality", 3.f},
                 {L"VolumetricFog", 1.f}, {L"VolumetricFogQuality", 3.f}, {L"VolumetricLightQuality", 3.f},
                 {L"LightShaftQuality", 3.f}, {L"ContactShadowQuality", 3.f}, {L"SkinScatteringQuality", 3.f},
                 {L"DrawDistance", 3.0f}, {L"FoliageDrawDistance", 3.0f}, {L"TerrainDetail", 1.5f},
                 {L"ParallaxDistance", 11.0f}, {L"FogDetail", 1.f}}},
    {L"Cinematic", {{L"ShadowMapSize", 8192.f}, {L"SunShadowCulling", 0.f}, {L"LocalShadowCulling", 0.f},
                    {L"AOFullRes", 1.f}, {L"AOQuality", 3.f}, {L"SSRHalfRes", 0.f}, {L"SSRQuality", 3.f},
                    {L"VolumetricFog", 1.f}, {L"VolumetricFogQuality", 3.f}, {L"VolumetricLightQuality", 3.f},
                    {L"LightShaftQuality", 3.f}, {L"ContactShadowQuality", 3.f}, {L"SkinScatteringQuality", 3.f},
                    {L"DrawDistance", 4.0f}, {L"FoliageDrawDistance", 4.0f}, {L"TerrainDetail", 2.0f},
                    {L"ParallaxDistance", 15.0f}, {L"FogDetail", 2.f}}},
};
static const int kPresetCount = 3;
static bool g_rrSession;  // Ray Reconstruction active this session (rr.h)
static bool g_rrFilesOk;  // its files are next to the game

static void AddToggle(int page, const wchar_t* key, const wchar_t* label, int off, const wchar_t* help) {
    Option o{page, key, label, help, kToggle, tByte, {off}};
    g_opts.push_back(o);
}
static void AddQuality(int page, const wchar_t* key, const wchar_t* label, int off, const wchar_t* help) {
    Option o{page, key, label, help, kChoice, tInt, {off}};
    o.names.assign(kQuality, kQuality + 4);
    g_opts.push_back(o);
}

static void BuildOptions() {
    // Presets
    {
        Option o{0, L"Preset", L"Quality preset",
                 L"Ultra+ (about 20% slower): 8K shadow maps, full-res AO and reflections, volumetric fog, all at Ultra, 3x draw distance. "
                 L"Cinematic (about 20% slower): adds no shadow culling, 4x draw distance, more terrain detail, finer fog. "
                 L"Effects, exposure, camera and the experimental ray tracing options are left alone.",
                 kChoice, tInt, {}};
        for (const auto& p : kPresets) o.names.push_back(p.name);
        o.preset = true;
        g_opts.push_back(o);
    }
    {
        Option o{0, L"MeasureOptions", L"Measure each option",
                 L"Measures the cost of each option on the Lighting, Shadows, Detail and Ray tracing pages against the game's "
                 L"settings (about 6 minutes). Stand still, don't touch anything; a beep says it's done. Costs then show below each option's help.",
                 kToggle, tByte, {}};
        o.action = 1;
        g_opts.push_back(o);
        o.key = L"MeasurePresets", o.label = L"Measure presets", o.action = 2;
        o.help = L"Measures Game, Ultra+ and Cinematic here (about 30 seconds). The panel closes; a beep says it's done.";
        g_opts.push_back(o);
    }

    // Effects (post-process switches; off removes the effect where the scene uses it)
    AddToggle(1, L"DepthOfField", L"Depth of field", 0xb0, L"Blur outside the focus distance, mostly in cutscenes.");
    AddToggle(1, L"MotionBlur", L"Motion blur", 0xb8, L"Blur from camera and object movement.");
    AddToggle(1, L"FilmGrain", L"Film grain", 0xc8, L"Fine noise over the image.");
    AddToggle(1, L"Vignette", L"Vignette", 0xc9, L"Darkened screen edges.");
    AddToggle(1, L"LensFlare", L"Lens flare", 0xc7, L"Streaks and ghosts from bright lights.");
    AddToggle(1, L"LensDirt", L"Lens dirt", 0xc6, L"Dirt on the lens lit by bright lights.");
    AddToggle(1, L"ChromaticAberration", L"Chromatic aberration", 0xc4, L"Colour fringes towards the screen edges.");
    AddToggle(1, L"LensDistortion", L"Lens distortion", 0xc5, L"Barrel distortion towards the screen edges.");
    AddToggle(1, L"Sharpen", L"Sharpening", 0xc3, L"The game's own sharpening pass.");
    AddToggle(1, L"ColorGrading", L"Color grading", 0xc2, L"The game's colour and contrast look. Off is very flat.");
    AddToggle(1, L"EyeAdaptation", L"Eye adaptation", 0xc1, L"Exposure that adjusts to bright and dark areas. Off can over- or under-expose.");

    // Lighting
    AddToggle(2, L"AmbientOcclusion", L"Ambient occlusion", 0x98, L"Shading in corners and under objects (SSAO).");
    AddToggle(2, L"AOFullRes", L"AO at full resolution", 0x99, L"Renders ambient occlusion at full instead of half resolution. Finer, costs a little.");
    AddQuality(2, L"AOQuality", L"AO quality", 0x9c, L"Ambient occlusion sample quality.");
    AddToggle(2, L"ContactShadows", L"Contact shadows", 0x5c, L"Small shadows where objects meet surfaces.");
    AddQuality(2, L"ContactShadowQuality", L"Contact shadow quality", 0x60, L"Contact shadow ray quality.");
    AddToggle(2, L"Reflections", L"Screen-space reflections", 0x90, L"Reflections of what is on screen (water, wet floors).");
    AddToggle(2, L"SSRHalfRes", L"Reflections at half resolution", 0x91, L"Off renders reflections at full resolution.");
    AddQuality(2, L"SSRQuality", L"Reflection quality", 0x94, L"Screen-space reflection quality.");
    AddToggle(2, L"VolumetricLights", L"Volumetric lights", 0x70, L"Light scattering in the air around lamps and torches.");
    AddQuality(2, L"VolumetricLightQuality", L"Volumetric light quality", 0x74, L"Volumetric light resolution and samples.");
    AddToggle(2, L"VolumetricFog", L"Volumetric fog", 0x78, L"Fog volumes that catch light. Off in the game's menu presets; scenes without fog volumes do not change.");
    AddQuality(2, L"VolumetricFogQuality", L"Volumetric fog quality", 0x7c, L"Volumetric fog resolution and samples.");
    {
        Option o{2, L"FogDetail", L"Volumetric fog detail",
                 L"A finer volumetric fog grid than the game's highest quality, live: High uses 6 px tiles and 96 depth slices, Ultra 4 px and 128 (the game: 8 px, 64). Sharper light shafts and fog edges around lights; Ultra costs about 1%. Needs volumetric fog on.",
                 kChoice, tInt, {}};
        o.names = {L"Game", L"High", L"Ultra"};
        o.hook = true;
        g_opts.push_back(o);
    }
    AddToggle(2, L"LightShafts", L"Light shafts", 0x84, L"Screen-space sun shafts.");
    AddQuality(2, L"LightShaftQuality", L"Light shaft quality", 0x88, L"Light shaft samples.");
    AddToggle(2, L"SkinScattering", L"Skin scattering", 0xa4, L"Subsurface scattering on skin (SSSSS).");
    AddQuality(2, L"SkinScatteringQuality", L"Skin scattering quality", 0xa8, L"Not in the game's menu, which uses High.");
    AddToggle(2, L"ParallaxMapping", L"Parallax mapping", 0xac, L"Depth on ground and wall textures.");
    {
        Option o{2, L"Exposure", L"Exposure", L"Brightens or darkens the whole picture, in stops (EV). The game uses 0.",
                 kFloat, tFloat, {0x494}, -2.0f, 2.0f, 0.1f};
        o.fmt = L"%+.1f EV";
        o.mgr = true;
        g_opts.push_back(o);
    }

    // Shadows
    {
        Option o{3, L"ShadowMapSize", L"Shadow map resolution", L"Sun shadow map size per cascade. Ultra in the game is 2048. 8192 uses a lot of VRAM.",
                 kChoice, tInt, {0x3c}};
        o.names = {L"512", L"1024", L"2048", L"4096", L"8192"};
        o.values = {512, 1024, 2048, 4096, 8192};
        g_opts.push_back(o);
    }
    {
        Option o{3, L"ShadowCascades", L"Shadow cascades", L"Number of sun shadow cascades (distance bands). The game uses 4.",
                 kChoice, tInt, {0x38}};
        o.names = {L"1", L"2", L"3", L"4"};
        o.values = {1, 2, 3, 4};
        g_opts.push_back(o);
    }
    {
        Option o{3, L"SunShadowDistance", L"Sun shadow distance", L"Scales how far the sun shadow cascades reach, live. The game ends them at about 150 m. Longer reaches further but each band gets blurrier; pair it with a larger shadow map.",
                 kFloat, tFloat, {}, 0.5f, 4.0f, 0.1f};
        o.fmt = L"%.1fx";
        o.hook = true;
        g_opts.push_back(o);
    }
    {
        Option o{3, L"SunShadowCulling", L"Sun shadow culling", L"Objects contributing less than this are left out of sun shadows. Lower keeps more small shadow casters. The game uses 0.10.",
                 kFloat, tFloat, {0x40, 0x44, 0x48, 0x4c}, 0.0f, 0.2f, 0.01f};
        g_opts.push_back(o);
    }
    {
        Option o{3, L"LocalShadowCulling", L"Local light shadow culling", L"Same for lamps and torches. The game uses 0.02.",
                 kFloat, tFloat, {0x50}, 0.0f, 0.1f, 0.005f};
        o.fmt = L"%.3f";
        g_opts.push_back(o);
    }

    // Detail: baked into objects when they load, so these go through the game's own
    // settings-changed path (ApplyReload), which rebuilds them live.
    {
        Option o{4, L"DrawDistance", L"Object draw distance", L"Detail and fade distance for objects. Ultra is 2.0. Applies after a short refresh.",
                 kFloat, tFloat, {0x8, 0xc}, 0.2f, 5.0f, 0.1f};
        o.fmt = L"%.1fx";
        o.reload = true;
        g_opts.push_back(o);
    }
    {
        Option o{4, L"FoliageDrawDistance", L"Foliage draw distance", L"Detail and fade distance for mass-placed objects such as plants and ivy. Ultra is 2.0.",
                 kFloat, tFloat, {0x10, 0x14}, 0.2f, 5.0f, 0.1f};
        o.fmt = L"%.1fx";
        o.reload = true;
        g_opts.push_back(o);
    }
    {
        Option o{4, L"TerrainDetail", L"Terrain detail", L"Terrain level-of-detail factor. The game uses 1.0.",
                 kFloat, tFloat, {0x20}, 0.25f, 4.0f, 0.25f};
        o.reload = true;
        g_opts.push_back(o);
    }
    {
        Option o{4, L"ParallaxDistance", L"Parallax fine distance", L"Distance (m) with extra parallax subdivision. The game uses 7.5.",
                 kFloat, tFloat, {0x28}, 0.0f, 15.0f, 0.5f};
        o.fmt = L"%.1f m";
        o.reload = true;
        g_opts.push_back(o);
    }

    // Ray tracing. The struct's ray-traced reflections (+0x81) and Photon GI (+0x82) switches
    // are checked through a second feature test (0x1985a20, not IsFeatureEnabled). +0x81 alone
    // only darkens covered areas a little (+0.95 ms); +0x82 alone does nothing; both together
    // give ray-traced bounce light at about no cost (measured 2026-12-08, save XIV). So one
    // option drives both.
    {
        Option o{5, L"RayReconstruction", L"Ray Reconstruction (experimental)",
                 L"The game's own Ray Reconstruction mode (not in its menu): DLSS with NVIDIA's AI denoiser. Cleaner ray-traced shadows and a more stable image; costs about 10 fps at 4K. Applies the next time the game starts. On replaces the game's anti-aliasing choice; Off goes back to it.",
                 kToggle, tByte, {}};
        o.restart = true;
        g_opts.push_back(o);
    }
    AddToggle(5, L"RTShadows", L"Ray-traced shadows (experimental)", 0x80,
              L"Ray-traced sun and light shadows (the game's own option); also switches ambient occlusion to ray-traced AO. Best with Ray Reconstruction on. Heavy: about -15 fps at 4K.");
    {
        Option o{5, L"RTGI", L"Ray-traced GI (experimental)",
                 L"The game's hidden Photon GI (not in its menu): ray-traced bounce light, e.g. sunlit ground lighting walls and "
                 L"shaded areas. A big change in sunny scenes; costs about nothing on an RTX 5080. Only works together with "
                 L"ray-traced shadows (without them the picture breaks up), so it stays off while those are off.",
                 kToggle, tByte, {0x81, 0x82}};
        g_opts.push_back(o);
    }

    // Camera (camera.h: a hook on the game's FOV setter)
    {
        Option o{6, L"FieldOfView", L"Field of view",
                 L"Vertical field of view in gameplay, live. The game uses 50 degrees (about 80 horizontal at 16:9). "
                 L"Zooms such as aiming keep their ratio. Wider shows more but costs a little.",
                 kFloat, tFloat, {}, 35.0f, 90.0f, 1.0f};
        o.fmt = L"%.0f\u00b0";  // escaped: the source is compiled as code page 1252
        o.hook = true;
        g_opts.push_back(o);
    }
    {
        Option o{6, L"CameraDistance", L"Camera distance",
                 L"Moves the gameplay camera further back (or closer), live, keeping its view direction. "
                 L"There is no wall collision for the extra distance, so it can pass through walls in tight spots.",
                 kFloat, tFloat, {}, -0.5f, 3.0f, 0.1f};
        o.fmt = L"%+.1f m";
        o.hook = true;
        g_opts.push_back(o);
    }
    {
        Option o{6, L"CameraShoulder", L"Shoulder offset",
                 L"Moves the gameplay camera sideways, live: positive to the right, negative to the left.",
                 kFloat, tFloat, {}, -1.0f, 1.0f, 0.05f};
        o.fmt = L"%+.2f m";
        o.hook = true;
        g_opts.push_back(o);
    }
    {
        Option o{6, L"CameraHeight", L"Camera height",
                 L"Moves the gameplay camera up or down, live, keeping its view direction.",
                 kFloat, tFloat, {}, -0.5f, 1.0f, 0.05f};
        o.fmt = L"%+.2f m";
        o.hook = true;
        g_opts.push_back(o);
    }
    {
        Option o{6, L"ShoulderSwapKey", L"Shoulder swap key",
                 L"A key that moves the camera over to Sophia's other shoulder and back, smoothly, while you play.",
                 kChoice, tInt, {}};
        o.names = {L"Off", L"Middle mouse", L"Mouse 4", L"Mouse 5", L"F2", L"F3"};
        o.values = {0, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2, VK_F2, VK_F3};
        o.hook = true;
        g_opts.push_back(o);
    }
    {
        Option o{6, L"ShoulderSwapButton", L"Shoulder swap button",
                 L"The same swap from an Xbox controller or DualSense: tap the button. The game no longer sees that button "
                 L"while this is set. L3 and R3 still open the panel together. View is Create on a DualSense.",
                 kChoice, tInt, {}};
        o.names = {L"Off", L"R3", L"L3", L"View"};
        o.values = {0, XINPUT_GAMEPAD_RIGHT_THUMB, XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_BACK};
        o.hook = true;
        g_opts.push_back(o);
    }

    // Every plain settings-struct option also goes into the game's settings entry (WriteBoth).
    for (auto& o : g_opts) o.entry = !o.reload && !o.restart && !o.preset && !o.mgr && !o.action && !o.hook;
}

static uint8_t** g_mgrPtr;  // global holding the settings manager (FindReloadPath)

// Fields of the settings manager itself (its {Video values, e.g. ExposureBias at +0x494).
static uint8_t* Mgr() { return g_mgrPtr ? *g_mgrPtr : nullptr; }

static float ReadField(const Option& o, int off) {
    if (o.mgr) return *(float*)(Mgr() + off);  // ApplyOption checks Mgr() first
    switch (o.type) {
        case tByte: return (float)Rd<uint8_t>(off);
        case tInt: return (float)Rd<int>(off);
        default: return Rd<float>(off);
    }
}
static void WriteField(const Option& o, int off, float v) {
    if (o.mgr) { *(float*)(Mgr() + off) = v; return; }
    switch (o.type) {
        case tByte: Wr<uint8_t>(off, (uint8_t)(v != 0)); break;
        case tInt: Wr<int>(off, (int)lroundf(v)); break;
        default: Wr<float>(off, v); break;
    }
}

static int ChoiceIndex(const Option& o, float v) {
    if (o.values.empty()) {
        int n = (int)o.names.size(), i = (int)lroundf(v);
        return i < 0 ? 0 : i >= n ? n - 1 : i;
    }
    int best = 0;
    for (int i = 0; i < (int)o.values.size(); ++i)
        if (fabsf(o.values[i] - v) < fabsf(o.values[best] - v)) best = i;
    return best;
}
static float ChoiceValue(const Option& o, int i) {
    int n = (int)o.names.size();
    i = i < 0 ? 0 : i >= n ? n - 1 : i;
    return o.values.empty() ? (float)i : o.values[i];
}

// Called under g_optLock. Keeps native up to date and writes our overrides.
static uint8_t* SavedEntry();
static void SaveNative(const Option& o);
static void SaveOption(const Option& o);

// ---------------------------------------------------------------- presets (under g_optLock)

static const float* PresetValue(const Preset& p, const wchar_t* key) {
    for (const auto& kv : p.vals)
        if (!wcscmp(kv.first, key)) return &kv.second;
    return nullptr;
}
static bool InAnyPreset(const wchar_t* key) {
    for (const auto& p : kPresets)
        if (PresetValue(p, key)) return true;
    return false;
}
// The preset the current overrides amount to, or -1 (Custom).
static int CurrentPreset() {
    for (int i = 0; i < kPresetCount; ++i) {
        bool match = true;
        for (const auto& o : g_opts) {
            if (!InAnyPreset(o.key)) continue;
            const float* v = PresetValue(kPresets[i], o.key);
            if (v ? !(o.set && fabsf(o.value - *v) < 1e-3f) : o.set) { match = false; break; }
        }
        if (match) return i;
    }
    return -1;
}
static void ApplyPreset(int i) {
    for (auto& o : g_opts) {
        if (!InAnyPreset(o.key)) continue;
        const float* v = PresetValue(kPresets[i], o.key);
        o.set = v != nullptr;
        if (v) o.value = *v;
        SaveOption(o);
    }
}

// The live struct is a copy of the game's settings entry, and the game copies the entry back
// over it whenever the two differ (see the settings-changed path below), so settings-struct
// options are written to both. The entry is saved to ENGINESETTINGS, so the game's own value is
// kept in the ini ([Game]).
static float ReadEntry(Type t, int off) {
    __try {
        if (uint8_t* e = SavedEntry()) {
            switch (t) {
                case tByte: return (float)e[off];
                case tInt: return (float)*(int*)(e + off);
                default: return *(float*)(e + off);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return NAN;
}
static void WriteEntry(Type t, int off, float v) {
    __try {
        if (uint8_t* e = SavedEntry()) {
            switch (t) {
                case tByte: e[off] = (uint8_t)(v != 0); break;
                case tInt: *(int*)(e + off) = (int)lroundf(v); break;
                default: *(float*)(e + off) = v; break;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

static void WriteBoth(const Option& o, float v) {
    for (int off : o.offs) {
        WriteField(o, off, v);
        if (o.entry) WriteEntry(o.type, off, v);
    }
}

static void SetNative(Option& o, float v) {
    bool changed = !o.haveNative || fabsf(o.native - v) > 1e-4f;
    o.native = v, o.haveNative = true;
    if (changed && (o.entry || o.mgr)) SaveNative(o);
}

// The game's current value. For struct options that is the settings entry: the game loads
// ENGINESETTINGS into it at once, but the live struct holds startup defaults until the game
// copies the entry over it (seconds later, when its window appears).
static float CurrentValue(const Option& o) {
    if (o.entry) {
        float e = ReadEntry(o.type, o.offs[0]);
        if (!std::isnan(e)) return e;
    }
    return ReadField(o, o.offs[0]);
}

static wchar_t g_ini[MAX_PATH];
#include "camera.h"
#include "gamepad.h"
#include "fog.h"
#include "badge.h"

static void ApplyOption(Option& o) {
    if (o.reload || o.action) return;  // ApplyReload / buttons
    if (o.hook) {  // camera.h
        o.haveNative = true;
        if (!wcscmp(o.key, L"SunShadowDistance")) {
            o.native = 1.0f;
            cam::g_shadowScale = o.set ? o.value : 1.0f;
        } else if (!wcscmp(o.key, L"FogDetail")) {
            o.native = 0.0f;
            fog::Apply(o.set ? (int)o.value : 0);
        } else if (!wcscmp(o.key, L"ShoulderSwapKey")) {
            o.native = 0.0f;
            cam::g_swapKey = o.set ? (int)o.value : 0;
        } else if (!wcscmp(o.key, L"ShoulderSwapButton")) {
            o.native = 0.0f;
            pad::g_swapButton = o.set ? (WORD)o.value : 0;
        } else if (!wcsncmp(o.key, L"Camera", 6)) {  // CameraDistance / CameraShoulder / CameraHeight
            o.native = 0.0f;
            float v = o.set ? o.value : 0.0f;
            if (!wcscmp(o.key, L"CameraDistance")) cam::g_camBack = v;
            else if (!wcscmp(o.key, L"CameraShoulder")) cam::g_camSide = v;
            else cam::g_camUp = v;
        } else {
            o.native = cam::kGameFovDeg;
            cam::g_scale = o.set ? o.value / cam::kGameFovDeg : 1.0f;
        }
        return;
    }
    if (o.restart) { o.native = g_rrSession, o.haveNative = true; return; }
    if (o.preset) { o.native = (float)CurrentPreset(), o.haveNative = true; return; }
    if (o.mgr && !Mgr()) return;
    float cur = CurrentValue(o);
    // Ray-traced GI without ray-traced shadows corrupts the picture (blocky magenta noise, seen
    // 2026-12-08), so while the shadows are off it is held off, whatever the option says.
    float want = o.value;
    if (!wcscmp(o.key, L"RTGI") && ReadField(o, 0x80) == 0) {
        want = 0;
        if (!o.set) { if (cur != 0) WriteBoth(o, 0), o.written = 0; SetNative(o, 0); return; }
    }
    if (!o.set) {
        if (o.haveNative && !std::isnan(o.written)) {  // just released: give the game its value back
            WriteBoth(o, o.native);
            o.written = NAN;
            return;
        }
        SetNative(o, cur);
        return;
    }
    if (!o.haveNative) SetNative(o, cur);
    else if (!std::isnan(o.written) && fabsf(cur - o.written) > 1e-4f) SetNative(o, cur);  // the game changed it (menu)
    bool differs = false;
    for (int off : o.offs) {
        differs |= fabsf(ReadField(o, off) - want) > 1e-4f;
        if (o.entry) { float e = ReadEntry(o.type, off); differs |= !std::isnan(e) && fabsf(e - want) > 1e-4f; }
    }
    if (differs || std::isnan(o.written)) {
        WriteBoth(o, want);
        o.written = CurrentValue(o);
    }
}

// ---------------------------------------------------------------- settings-changed path
// The live struct is a copy of the settings manager's current entry (manager + 0x4a4 +
// index * 0x14c). The game's settings menu writes that entry and raises a "settings changed"
// byte on the renderer; the next frame copies the entry over the live struct and rebuilds what
// was baked at load (object and foliage LOD distances). Writing the live struct alone is
// undone by that copy, so reload options are written into the entry, the byte is raised, and
// once the game has consumed it the entry gets the game's own values back (so the game's
// settings file is not changed by our overrides).

static uint8_t** g_dirtyObjPtr;  // global holding the object with the settings-changed byte
static uint32_t g_dirtyOff;
static volatile DWORD g_lastChange;

static bool Match(const uint8_t* p, const char* pat) {  // "4C 8B 05 ?? ..." hex with ?? wildcards
    for (size_t n = strlen(pat), i = 0; i + 1 < n; i += 3, ++p) {
        if (pat[i] == '?') continue;
        char hex[3] = {pat[i], pat[i + 1], 0};
        if (*p != (uint8_t)strtoul(hex, nullptr, 16)) return false;
    }
    return true;
}

static void FindReloadPath() {
    auto base = (uint8_t*)GetModuleHandleW(nullptr);
    auto nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    auto sec = IMAGE_FIRST_SECTION(nt);
    uint8_t* text = nullptr;
    size_t size = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        if (!memcmp(sec[i].Name, ".text", 5)) text = base + sec[i].VirtualAddress, size = sec[i].Misc.VirtualSize;
    if (!text) return;
    // mov r8,[mgr] ; mov rbx,rcx ; lea rcx,[settings] ; mov eax,[r8+4A0h] ; add r8,4A4h ; imul rdx,rax,14Ch
    const char* a = "4C 8B 05 ?? ?? ?? ?? 48 8B D9 48 8D 0D ?? ?? ?? ?? 41 8B 80 A0 04 00 00 49 81 C0 A4 04 00 00 48 69 D0 4C 01 00 00";
    // mov rcx,[obj] ; test rcx,rcx ; je ; add rsp,28h ; jmp SetChanged   (SetChanged: mov byte [rcx+imm32],1 ; ret)
    const char* b = "48 8B 0D ?? ?? ?? ?? 48 85 C9 74 ?? 48 83 C4 28 E9 ?? ?? ?? ??";
    for (size_t i = 0; i + 64 < size; ++i) {
        uint8_t* p = text + i;
        if (!g_mgrPtr && Match(p, a) && p + 17 + *(int32_t*)(p + 13) == g_settings)
            g_mgrPtr = (uint8_t**)(p + 7 + *(int32_t*)(p + 3));
        if (!g_dirtyObjPtr && Match(p, b)) {
            uint8_t* f = p + 21 + *(int32_t*)(p + 17);
            if (f >= text && f + 8 <= text + size && f[0] == 0xC6 && f[1] == 0x81 && f[6] == 0x01 && f[7] == 0xC3) {
                g_dirtyObjPtr = (uint8_t**)(p + 7 + *(int32_t*)(p + 3));
                g_dirtyOff = *(uint32_t*)(f + 2);
            }
        }
    }
    Log("settings manager %p, settings-changed byte [%p]+%x", g_mgrPtr, g_dirtyObjPtr, g_dirtyOff);
}

static uint8_t* SavedEntry() {
    uint8_t* mgr = g_mgrPtr ? *g_mgrPtr : nullptr;
    if (!mgr) return nullptr;
    uint32_t idx = *(uint32_t*)(mgr + 0x4a0);
    return idx < 27 ? mgr + 0x4a4 + idx * 0x14c : nullptr;
}

static void SaveNative(const Option& o);

// Called under g_optLock from the apply thread.
// While overridden, our value stays in the manager entry too (the game copies the entry over
// the live struct at times, which would otherwise undo it and refresh again and again). The
// game's own value is kept in our ini ([Game]) so it can be given back when the override is
// released, even though the game's settings file saves ours meanwhile.
static void ApplyReload() {
    static bool waiting;
    static DWORD since, lastRefresh, lastWrite;
    static int failures;
    uint8_t* saved = SavedEntry();
    uint8_t* obj = g_dirtyObjPtr ? *g_dirtyObjPtr : nullptr;
    if (!saved || !obj) return;
    volatile uint8_t* flag = obj + g_dirtyOff;
    DWORD now = GetTickCount();
    auto desired = [](const Option& o) { return o.set ? o.value : o.native; };
    if (waiting) {
        if (*flag && now - since < 3000) return;
        waiting = false;
        bool took = !*flag;
        for (auto& o : g_opts)
            if (o.reload) took &= fabsf(Rd<float>(o.offs[0]) - desired(o)) < 1e-4f;
        if (took) {
            failures = 0;
        } else if (++failures >= 3) {
            Log("draw distance refresh not taken by the game 3 times; waiting for the next change");
        }
        return;
    }
    bool need = false;
    for (auto& o : g_opts) {
        if (!o.reload) continue;
        float sv;
        memcpy(&sv, saved + o.offs[0], 4);
        if (std::isnan(o.written)) {
            if (o.set && o.haveNative && fabsf(sv - o.value) < 1e-4f) {
                o.written = sv;  // ours, left in the entry by the last session
            } else if (!o.haveNative || fabsf(sv - o.native) > 1e-4f) {
                o.native = sv, o.haveNative = true;  // the game's own value
                SaveNative(o);
            }
        } else if (fabsf(sv - o.written) > 1e-4f) {
            o.native = sv;  // the game's menu changed it
            o.written = NAN;
            SaveNative(o);
        }
        float want = desired(o);
        if (fabsf(sv - want) > 1e-4f) {  // the game picks up a changed entry by itself
            for (int off : o.offs) memcpy(saved + off, &want, 4);
            o.written = o.set ? want : NAN;
            lastWrite = now;
        }
        need |= o.set && fabsf(Rd<float>(o.offs[0]) - want) > 1e-4f;
    }
    static DWORD seenChange;
    if (g_lastChange != seenChange) seenChange = g_lastChange, failures = 0;  // a new change from the panel
    // Fallback only: the settings-changed byte is the game's heavy path (a full re-apply).
    if (!need || *flag || failures >= 3 || now - lastWrite < 1500 || now - g_lastChange < 1500 || now - lastRefresh < 5000) return;
    *flag = 1;
    waiting = true;
    since = lastRefresh = now;
    Log("draw distance refresh");
}

// ---------------------------------------------------------------- ini

// g_ini is declared above, before camera.h

static void LoadIni() {
    for (auto& o : g_opts) {
        wchar_t buf[64];
        GetPrivateProfileStringW(L"Settings", o.key, L"", buf, 64, g_ini);
        if (!buf[0] || o.action) continue;
        float v = (float)_wtof(buf);
        if (o.kind == kToggle) v = v != 0;
        else if (o.kind == kChoice) v = ChoiceValue(o, ChoiceIndex(o, v));
        else v = v < o.minv ? o.minv : v > o.maxv ? o.maxv : v;
        o.set = true;
        o.value = v;
    }
    for (auto& o : g_opts) {  // the game's own value of reload options, if we have seen it
        if (!o.reload && !o.entry && !o.mgr) continue;
        wchar_t buf[64];
        GetPrivateProfileStringW(L"Game", o.key, L"", buf, 64, g_ini);
        if (buf[0]) o.native = (float)_wtof(buf), o.haveNative = true;
    }
}

#include "rr.h"

static void SaveNative(const Option& o) {
    wchar_t buf[64];
    swprintf(buf, 64, L"%.3f", o.native);
    WritePrivateProfileStringW(L"Game", o.key, buf, g_ini);
}

static void SaveOption(const Option& o) {
    if (!o.set) {
        WritePrivateProfileStringW(L"Settings", o.key, nullptr, g_ini);
        return;
    }
    wchar_t buf[64];
    if (o.type == tFloat) swprintf(buf, 64, L"%.3f", o.value);
    else swprintf(buf, 64, L"%d", (int)lroundf(o.value));
    WritePrivateProfileStringW(L"Settings", o.key, buf, g_ini);
}

// ---------------------------------------------------------------- apply thread

static volatile bool g_quit;
static void MeasureTick();

static DWORD WINAPI ApplyThread(void*) {
    while (!g_quit) {
        if (!g_settingsValid) {
            __try {
                if (SettingsSane()) {
                    g_settingsValid = true;
                    Log("settings parsed: draw distance %.2f, shadow size %d, cascades %d",
                        Rd<float>(0x8), Rd<int>(0x3c), Rd<int>(0x38));
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                Log("settings read faulted; stopping");
                return 0;
            }
        }
        if (g_settingsValid) {
            AcquireSRWLockExclusive(&g_optLock);
            MeasureTick();
            for (auto& o : g_opts) ApplyOption(o);
            __try {
                ApplyReload();
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                g_mgrPtr = nullptr;  // stop using the settings-changed path
                Log("settings-changed path faulted; draw distance options disabled");
            }
            ReleaseSRWLockExclusive(&g_optLock);
        }
        Sleep(100);
    }
    return 0;
}

// ---------------------------------------------------------------- panel window

static HWND g_game, g_panel;
static volatile bool g_open;  // panel shown (read by the input hooks on game threads)
static int g_page, g_sel, g_hoverRow = -1, g_scroll;
static float g_dpi = 1;
static HFONT g_fTitle, g_fBody, g_fSmall;
static const COLORREF cBg = RGB(14, 13, 11), cPanel = RGB(30, 28, 24), cRow = RGB(52, 47, 39),
                      cText = RGB(240, 234, 220), cDim = RGB(180, 171, 152), cGold = RGB(222, 184, 108),
                      cSet = RGB(255, 214, 130), cLine = RGB(84, 77, 64);

#include "measure.h"

static int S(int v) { return (int)lroundf(v * g_dpi); }

static std::vector<int> PageRows() {
    std::vector<int> r;
    for (int i = 0; i < (int)g_opts.size(); ++i)
        if (g_opts[i].page == g_page) r.push_back(i);
    return r;
}

static std::wstring ValueText(const Option& o, float v) {
    wchar_t b[64];
    if (o.kind == kToggle) return v != 0 ? L"On" : L"Off";
    if (o.kind == kChoice) return o.names[ChoiceIndex(o, v)];
    swprintf(b, 64, o.fmt, v);
    return b;
}

// layout
static const int kW = 760, kH = 812, kHeader = 92, kTabs = 56, kRowH = 36, kFooter = 156;

static RECT RowRect(int vis) {
    int top = S(kHeader + kTabs) + vis * S(kRowH) - g_scroll;
    return RECT{S(16), top, S(kW - 16), top + S(kRowH)};
}
static int VisibleRows() { return (S(kH) - S(kHeader + kTabs) - S(kFooter)) / S(kRowH); }

static void Paint(HDC dc) {
    RECT rc;
    GetClientRect(g_panel, &rc);
    HDC m = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    auto old = SelectObject(m, bmp);
    auto fill = [&](RECT r, COLORREF c) { HBRUSH b = CreateSolidBrush(c); FillRect(m, &r, b); DeleteObject(b); };
    auto text = [&](const std::wstring& s, RECT r, COLORREF c, HFONT f, UINT fl) {
        SelectObject(m, f); SetTextColor(m, c); DrawTextW(m, s.c_str(), -1, &r, fl | DT_NOPREFIX);
    };
    fill(rc, cBg);
    SetBkMode(m, TRANSPARENT);

    // header
    text(L"RESONANCE TWEAKS", RECT{S(20), S(16), rc.right, S(50)}, cGold, g_fTitle, DT_LEFT | DT_SINGLELINE);
    std::wstring status = g_settingsValid ? L"Live  \x2022  v" RTK_VERSION_W : L"Waiting for the game's settings...";
    text(status, RECT{S(20), S(52), rc.right - S(20), S(76)}, g_settingsValid ? cDim : cSet, g_fSmall, DT_LEFT | DT_SINGLELINE);
    text(L"F1  Close", RECT{0, S(20), rc.right - S(20), S(44)}, cDim, g_fSmall, DT_RIGHT | DT_SINGLELINE);

    // tabs
    int tw = (rc.right - S(32)) / kPageCount;
    for (int i = 0; i < kPageCount; ++i) {
        RECT t{S(16) + i * tw, S(kHeader), S(16) + (i + 1) * tw, S(kHeader + kTabs) - S(8)};
        if (i == g_page) fill(t, cRow);
        if (i == 5) {  // Ray tracing: the game doesn't officially offer these, so the tab says so
            int mid = (t.top + t.bottom) / 2 + S(4);
            text(kPages[i], RECT{t.left, t.top, t.right, mid}, i == g_page ? cGold : cDim, g_fBody, DT_CENTER | DT_BOTTOM | DT_SINGLELINE);
            text(L"experimental", RECT{t.left, mid, t.right, t.bottom}, cGold, g_fSmall, DT_CENTER | DT_TOP | DT_SINGLELINE);
        } else {
            text(kPages[i], t, i == g_page ? cGold : cDim, g_fBody, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
    }
    fill(RECT{S(16), S(kHeader + kTabs) - S(8), rc.right - S(16), S(kHeader + kTabs) - S(7)}, cLine);

    // rows
    AcquireSRWLockShared(&g_optLock);
    auto rows = PageRows();
    HRGN clip = CreateRectRgn(0, S(kHeader + kTabs), rc.right, rc.bottom - S(kFooter));
    SelectClipRgn(m, clip);
    for (int v = 0; v < (int)rows.size(); ++v) {
        const Option& o = g_opts[rows[v]];
        RECT r = RowRect(v);
        if (v == g_sel) fill(r, cRow);
        else if (v == g_hoverRow) fill(r, cPanel);
        RECT l = r; l.left += S(12);
        text(o.label, l, cText, g_fBody, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        float shown = o.set ? o.value : o.native;
        std::wstring val = o.preset ? L"" : o.haveNative || o.set ? ValueText(o, shown) : L"-";  // preset: below
        if (!wcscmp(o.key, L"RTGI") && shown != 0 && ReadField(o, 0x80) == 0) val += L" (needs RT shadows)";
        if (!o.set) val = L"Game (" + val + L")";
        if (o.restart) {
            if (!g_rrFilesOk) val = L"Files missing";
            else if ((shown != 0) != g_rrSession) val += L"  \x2022 restart";
        }
        bool hot = o.set;
        if (o.action) {
            val = g_m.mode == o.action ? L"Running..." : L"Start";
            hot = false;
        }
        if (o.preset) {
            int p = CurrentPreset();
            val = p < 0 ? L"Custom" : kPresets[p].name;
            hot = p != 0;
        }
        RECT vr = r; vr.right -= S(40); vr.left = r.left + S(330);
        text(val, vr, hot ? cSet : cDim, g_fBody, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (v == g_sel) {
            text(L"\x25C0", RECT{vr.left - S(4), r.top, vr.left + S(24), r.bottom}, cGold, g_fSmall, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            text(L"\x25B6", RECT{vr.right - S(24), r.top, vr.right + S(4), r.bottom}, cGold, g_fSmall, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
    }
    SelectClipRgn(m, nullptr);
    DeleteObject(clip);

    // footer: help for the selected option
    RECT f{S(16), rc.bottom - S(kFooter), rc.right - S(16), rc.bottom - S(16)};
    fill(RECT{f.left, f.top, f.right, f.top + 1}, cLine);
    if (g_sel >= 0 && g_sel < (int)rows.size()) {
        const Option& o = g_opts[rows[g_sel]];
        RECT h{f.left + S(4), f.top + S(10), f.right - S(4), f.bottom - S(50)};
        text(o.help, h, cText, g_fSmall, DT_LEFT | DT_WORDBREAK);
        std::wstring cost;
        if (o.action) {
            cost = g_measureNote;
            if (o.action == 2 && g_costs.count(L"Preset")) cost += (cost.empty() ? L"" : L"  \x2022  ") + g_costs[L"Preset"];
            else if (o.action == 1 && g_costs.count(L"Base")) cost += (cost.empty() ? L"" : L"  \x2022  ") + std::wstring(L"Game measured at ") + g_costs[L"Base"];
        } else if (g_costs.count(o.key)) {
            cost = L"Measured: " + g_costs[o.key];
        }
        if (!cost.empty())
            text(cost, RECT{h.left, f.bottom - S(46), h.right, f.bottom - S(26)}, cGold, g_fSmall, DT_LEFT | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    ReleaseSRWLockShared(&g_optLock);
    text(pad::g_used ? L"A / D-pad change    X: back to game    LB / RB: page    B or L3+R3: close"
                     : L"Click / \x2190\x2192 change    Right-click / Backspace: back to game    Q / E: page",
         RECT{f.left, f.bottom - S(22), f.right, f.bottom}, cDim, g_fSmall, DT_LEFT | DT_SINGLELINE);

    BitBlt(dc, 0, 0, rc.right, rc.bottom, m, 0, 0, SRCCOPY);
    SelectObject(m, old);
    DeleteObject(bmp);
    DeleteDC(m);
}

static void ShowPanel(bool show);

static void Change(int dir) {  // dir -1/+1 changes, 0 resets to game
    AcquireSRWLockExclusive(&g_optLock);
    auto rows = PageRows();
    if (g_sel < 0 || g_sel >= (int)rows.size()) { ReleaseSRWLockExclusive(&g_optLock); return; }
    Option& o = g_opts[rows[g_sel]];
    if (o.action) {
        bool start = dir != 0 && !g_m.mode;
        if (start) g_measureRequest = o.action, g_measureNote = L"Starting...";
        ReleaseSRWLockExclusive(&g_optLock);
        if (start) ShowPanel(false);  // the panel window would be in the measurement
        return;
    }
    if (o.preset) {
        int cur = CurrentPreset();
        int next = dir == 0 ? 0 : cur < 0 ? (dir > 0 ? 1 : 0) : (std::max)(0, (std::min)(kPresetCount - 1, cur + dir));
        ApplyPreset(next);
        o.native = (float)next;
        g_lastChange = GetTickCount();
        Log("preset %ls", kPresets[next].name);
        ReleaseSRWLockExclusive(&g_optLock);
        InvalidateRect(g_panel, nullptr, FALSE);
        return;
    }
    if (dir == 0) {
        o.set = false;
    } else {
        float base = o.set ? o.value : o.native;
        if (o.kind == kToggle) o.value = base != 0 ? 0.0f : 1.0f;
        else if (o.kind == kChoice) o.value = ChoiceValue(o, ChoiceIndex(o, base) + dir);
        else {
            float v = roundf((base + dir * o.step) / o.step) * o.step;
            o.value = v < o.minv ? o.minv : v > o.maxv ? o.maxv : v;
        }
        o.set = true;
    }
    SaveOption(o);
    g_lastChange = GetTickCount();
    Log("%ls = %s%.3f", o.key, o.set ? "" : "game ", o.set ? o.value : o.native);
    ReleaseSRWLockExclusive(&g_optLock);
    InvalidateRect(g_panel, nullptr, FALSE);
}

static void EnsureVisible() {
    int vis = VisibleRows();
    int first = g_scroll / S(kRowH);
    if (g_sel < first) g_scroll = g_sel * S(kRowH);
    else if (g_sel >= first + vis) g_scroll = (g_sel - vis + 1) * S(kRowH);
}

static int RowAt(int y) {
    if (y < S(kHeader + kTabs)) return -1;
    RECT rc; GetClientRect(g_panel, &rc);
    if (y >= rc.bottom - S(kFooter)) return -1;
    int v = (y - S(kHeader + kTabs) + g_scroll) / S(kRowH);
    return v < (int)PageRows().size() ? v : -1;
}

// ---------------------------------------------------------------- input (in-process)
// The panel never takes focus (the game pauses when it loses focus), so keys are read inside
// the game: its window messages, its raw input and its key-state calls. F1 toggles the panel;
// while it is open, keys drive the panel and the game sees none of them.


static volatile LONG g_toggleTick;
static WNDPROC g_gameProc;

static bool IsModifier(UINT vk) {
    return vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT || vk == VK_CONTROL || vk == VK_LCONTROL ||
           vk == VK_RCONTROL || vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU || vk == VK_LWIN || vk == VK_RWIN;
}

// The same press can arrive several ways (message, raw input, poll): act on it once.
static void RequestToggle(const char* via) {
    LONG now = (LONG)GetTickCount();
    LONG last = g_toggleTick;
    if (now - last < 250) return;
    if (InterlockedCompareExchange(&g_toggleTick, now, last) != last) return;
    Log("F1 via %s", via);
    PostMessageW(g_panel, WM_APP + 2, 0, 0);
}

// The game gets each press as a window message and as raw input, but does not read every raw
// event: window messages drive the panel once any has been seen, raw input only until then.
static volatile bool g_msgKeys;

static void PanelKey(UINT vk, bool raw) {
    pad::g_used = false;  // footer shows keyboard hints again
    if (!raw) g_msgKeys = true;
    else if (g_msgKeys) return;
    PostMessageW(g_panel, WM_APP + 1, vk, 0);
}

static SHORT (WINAPI* oGetAsyncKeyState)(int) = GetAsyncKeyState;
static SHORT (WINAPI* oGetKeyState)(int) = GetKeyState;
static UINT (WINAPI* oGetRawInputData)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
static UINT (WINAPI* oGetRawInputBuffer)(PRAWINPUT, PUINT, UINT);

static void FilterRaw(RAWINPUT* ri) {
    if (ri->header.dwType != RIM_TYPEKEYBOARD) return;
    RAWKEYBOARD& k = ri->data.keyboard;
    bool down = !(k.Flags & RI_KEY_BREAK);
    if (k.VKey == VK_F1) {
        if (down) RequestToggle("raw input");
    } else if (g_open && !IsModifier(k.VKey)) {
        if (down) PanelKey(k.VKey, true);
    } else {
        return;
    }
    k.VKey = 0xFF;  // the game sees no key
    k.MakeCode = 0;
    k.Message = WM_NULL;
}

static UINT WINAPI hkGetRawInputData(HRAWINPUT h, UINT cmd, LPVOID data, PUINT size, UINT hdr) {
    UINT r = oGetRawInputData(h, cmd, data, size, hdr);
    if (cmd == RID_INPUT && data && r != (UINT)-1 && r >= sizeof(RAWINPUTHEADER)) FilterRaw((RAWINPUT*)data);
    return r;
}

static UINT WINAPI hkGetRawInputBuffer(PRAWINPUT data, PUINT size, UINT hdr) {
    UINT n = oGetRawInputBuffer(data, size, hdr);
    if (data && n != (UINT)-1) {
        RAWINPUT* ri = data;
        for (UINT i = 0; i < n; ++i) {
            FilterRaw(ri);
            ri = (RAWINPUT*)(((uintptr_t)ri + ri->header.dwSize + 7) & ~(uintptr_t)7);  // NEXTRAWINPUTBLOCK
        }
    }
    return n;
}

static SHORT WINAPI hkGetAsyncKeyState(int vk) {
    if (vk == VK_F1 || (g_open && !IsModifier(vk) && vk > VK_XBUTTON2)) return 0;
    return oGetAsyncKeyState(vk);
}

static SHORT WINAPI hkGetKeyState(int vk) {
    if (vk == VK_F1 || (g_open && !IsModifier(vk) && vk > VK_XBUTTON2)) return 0;
    return oGetKeyState(vk);
}

static void InstallInputHooks() {
    if (MH_Initialize() != MH_OK) { Log("MinHook init failed"); return; }
    struct { const char* name; void* hook; void** orig; } hooks[] = {
        {"GetRawInputData", (void*)hkGetRawInputData, (void**)&oGetRawInputData},
        {"GetRawInputBuffer", (void*)hkGetRawInputBuffer, (void**)&oGetRawInputBuffer},
        {"GetAsyncKeyState", (void*)hkGetAsyncKeyState, (void**)&oGetAsyncKeyState},
        {"GetKeyState", (void*)hkGetKeyState, (void**)&oGetKeyState},
    };
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    for (auto& h : hooks) {
        void* target = (void*)GetProcAddress(u32, h.name);
        if (!target || MH_CreateHook(target, h.hook, h.orig) != MH_OK || MH_EnableHook(target) != MH_OK)
            Log("hook %s failed", h.name);
    }
}

static LRESULT CALLBACK GameProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (!g_open && cam::IsSwapMessage(msg, wp, lp)) cam::RequestSwap();
    switch (msg) {
        case WM_KEYDOWN: case WM_SYSKEYDOWN: case WM_KEYUP: case WM_SYSKEYUP: {
            bool down = msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN;
            g_msgKeys = true;
            static int logged;
            if (down && logged < 8) ++logged, Log("game window key %02llx", (unsigned long long)wp);
            if (wp == VK_F1) {
                if (down && !(lp & (1 << 30))) RequestToggle("window message");
                return 0;
            }
            if (g_open && !IsModifier((UINT)wp) && msg != WM_SYSKEYDOWN && msg != WM_SYSKEYUP) {
                if (down) PanelKey((UINT)wp, false);
                return 0;
            }
            break;
        }
        case WM_CHAR:
            if (g_open) return 0;
            break;
        case WM_ACTIVATEAPP:
            if (!wp && g_open) PostMessageW(g_panel, WM_APP + 3, 0, 0);  // alt-tabbed away: hide
            break;
    }
    return CallWindowProcW(g_gameProc, h, msg, wp, lp);
}

static void ShowPanel(bool show) {
    g_open = show;
    if (show) {
        RECT g;
        GetWindowRect(g_game, &g);
        int w = S(kW), h = S(kH);
        int x = g.left + S(60), y = g.top + ((g.bottom - g.top) - h) / 2;
        // Never activate: the game pauses into its own menu when it loses focus.
        SetWindowPos(g_panel, HWND_TOPMOST, x, y, w, h, SWP_SHOWWINDOW | SWP_NOACTIVATE);
    } else {
        ShowWindow(g_panel, SW_HIDE);
    }
    Log("panel %s", show ? "opened" : "closed");
}

static LRESULT CALLBACK PanelProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            Paint(dc);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_APP + 1: {  // key read inside the game (the panel never takes focus)
            int n = (int)PageRows().size();
            switch (wp) {
                case VK_ESCAPE: case VK_F1: ShowPanel(false); return 0;
                case VK_UP: g_sel = (g_sel + n - 1) % n; EnsureVisible(); break;
                case VK_DOWN: g_sel = (g_sel + 1) % n; EnsureVisible(); break;
                case VK_LEFT: Change(-1); break;
                case VK_RIGHT: case VK_RETURN: case VK_SPACE: Change(+1); break;
                case VK_BACK: case VK_DELETE: Change(0); break;
                // Shift+Tab is Steam's overlay key, so the previous page is Q / Page Up instead.
                case VK_TAB: case 'E': case VK_NEXT: case VK_PRIOR: case 'Q': {
                    bool back = wp == VK_PRIOR || wp == 'Q';
                    g_page = (g_page + (back ? kPageCount - 1 : 1)) % kPageCount;
                    g_sel = 0; g_scroll = 0;
                    break;
                }
            }
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            if (y >= S(kHeader) && y < S(kHeader + kTabs)) {
                RECT rc; GetClientRect(h, &rc);
                int tw = (rc.right - S(32)) / kPageCount;
                int t = (x - S(16)) / tw;
                if (t >= 0 && t < kPageCount) g_page = t, g_sel = 0, g_scroll = 0;
            } else {
                int r = RowAt(y);
                if (r >= 0) {
                    g_sel = r;
                    if (msg == WM_RBUTTONDOWN) Change(0);
                    else if (x >= S(330)) Change(x < S(330) + (S(kW - 56) - S(330)) / 2 ? -1 : +1);
                }
            }
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        case WM_MOUSEMOVE: {
            int r = RowAt(GET_Y_LPARAM(lp));
            if (r != g_hoverRow) g_hoverRow = r, InvalidateRect(h, nullptr, FALSE);
            TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0};
            TrackMouseEvent(&t);
            return 0;
        }
        case WM_MOUSELEAVE: g_hoverRow = -1; InvalidateRect(h, nullptr, FALSE); return 0;
        case WM_MOUSEWHEEL: {
            int n = (int)PageRows().size();
            int maxScroll = std::max(0, n * S(kRowH) - VisibleRows() * S(kRowH));
            g_scroll = std::min(maxScroll, std::max(0, g_scroll - GET_WHEEL_DELTA_WPARAM(wp) / 120 * S(kRowH)));
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        case WM_APP + 2: ShowPanel(!IsWindowVisible(h)); return 0;  // F1
        case WM_APP + 3: if (IsWindowVisible(h)) ShowPanel(false); return 0;  // game deactivated
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_TIMER:
            if (wp == 2) {  // F1 fallback poll
                static bool prev;
                SHORT st = oGetAsyncKeyState(VK_F1);
                bool f1 = st < 0;
                HWND fg = GetForegroundWindow();
                if (((f1 && !prev) || (st & 1)) && (fg == g_game || fg == h)) RequestToggle("poll");
                prev = f1;
                if (!g_open && fg == g_game) cam::PollSwapKey(oGetAsyncKeyState);
                pad::Poll();
                badge::Tick(g_open);
                return 0;
            }
            if (!g_frameHooked && g_settingsValid) {  // Streamline is set up by then
                static int ticks;
                if (++ticks >= 10) TryFrameHook();
            }
            InvalidateRect(h, nullptr, FALSE);  // refresh "Game (x)" values
            return 0;
        case WM_NCHITTEST: {
            LRESULT r = DefWindowProcW(h, msg, wp, lp);
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(h, &p);
            return r == HTCLIENT && p.y < S(kHeader - 10) ? HTCAPTION : r;  // drag by the header
        }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static BOOL CALLBACK FindGameWindow(HWND h, LPARAM) {
    DWORD pid;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    RECT r;
    GetClientRect(h, &r);
    if (r.right < 640) return TRUE;
    g_game = h;
    return FALSE;
}

static DWORD WINAPI UiThread(void*) {
    for (int i = 0; i < 1200 && !g_game; ++i) {  // up to 2 minutes
        EnumWindows(FindGameWindow, 0);
        if (!g_game) Sleep(100);
    }
    if (!g_game) { Log("game window not found"); return 0; }
    Log("game window %p", g_game);
    // Scale with the game's resolution (1.0 at 1080p, 2.0 at 4K), not Windows' DPI setting.
    RECT gc;
    GetClientRect(g_game, &gc);
    g_dpi = std::max(0.75f, gc.bottom / 1080.0f);
    auto font = [](int px, int weight, const wchar_t* face) {
        return CreateFontW(-S(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, face);
    };
    g_fTitle = font(26, FW_SEMIBOLD, L"Georgia");
    g_fBody = font(18, FW_MEDIUM, L"Segoe UI");
    g_fSmall = font(15, FW_NORMAL, L"Segoe UI");

    WNDCLASSW wc{};
    wc.lpfnWndProc = PanelProc;
    wc.hInstance = g_self;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"ResonanceTweaksPanel";
    RegisterClassW(&wc);
    g_panel = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, wc.lpszClassName, L"Resonance Tweaks", WS_POPUP | WS_BORDER,
                              0, 0, S(kW), S(kH), g_game, nullptr, g_self, nullptr);
    if (!g_panel) { Log("panel window failed: %lu", GetLastError()); return 0; }
    SetTimer(g_panel, 1, 500, nullptr);
    InstallInputHooks();
    cam::Install();
    pad::Install(&g_open, g_panel, g_game, RequestToggle);
    fog::Install((uint8_t*)GetModuleHandleW(nullptr));
    badge::Install(g_game);
    badge::Create(g_self);
    g_gameProc = (WNDPROC)SetWindowLongPtrW(g_game, GWLP_WNDPROC, (LONG_PTR)GameProc);
    if (!g_gameProc) Log("game window subclass failed: %lu", GetLastError());
    Log("panel ready (scale %.2f); F1 opens it", g_dpi);

    // F1 is also polled, in case the game reads keys some other way.
    SetTimer(g_panel, 2, 30, nullptr);
    MSG msg;
    while (!g_quit && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

#include "debugwatch.h"
#include "addrwatch.h"

// ---------------------------------------------------------------- entry

static DWORD WINAPI InitThread(void*) {
    __try {
        if (!FindSettings()) {
            Log("settings struct not found: this game build is not supported; doing nothing");
            return 0;
        }
        FindReloadPath();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("pattern scan faulted; doing nothing");
        return 0;
    }
    BuildOptions();
    LoadIni();
    LoadCosts();
    int n = 0;
    for (auto& o : g_opts) n += o.set;
    Log("%zu options, %d overridden in %ls", g_opts.size(), n, g_ini);
    CloseHandle(CreateThread(nullptr, 0, ApplyThread, nullptr, 0, nullptr));
    CloseHandle(CreateThread(nullptr, 0, UiThread, nullptr, 0, nullptr));
    if (GetPrivateProfileIntW(L"Debug", L"Watch", 0, g_ini)) dbgwatch::Start(g_settings);
    if (GetPrivateProfileIntW(L"Debug", L"AddrWatch", 0, g_ini)) addrwatch::Start();
    return 0;
}

BOOL WINAPI DllMain(HMODULE mod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = mod;
        DisableThreadLibraryCalls(mod);
        GetModuleFileNameW(mod, g_dir, MAX_PATH);
        wcscpy_s(g_ini, g_dir);
        if (wchar_t* dot = wcsrchr(g_ini, L'.')) wcscpy_s(dot, MAX_PATH - (dot - g_ini), L".ini");
        if (wchar_t* slash = wcsrchr(g_dir, L'\\')) slash[1] = 0;
        std::wstring logPath = std::wstring(g_dir) + L"ResonanceTweaks.log";
        g_log = _wfopen(logPath.c_str(), L"w");
        Log("ResonanceTweaks " RTK_VERSION " loaded");
        ApplyAAModeAtStartup();  // before the game reads ENGINESETTINGS
        CloseHandle(CreateThread(nullptr, 0, InitThread, nullptr, 0, nullptr));
    } else if (reason == DLL_PROCESS_DETACH) {
        g_quit = true;
    }
    return TRUE;
}
