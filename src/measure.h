// Per-option cost measurement (included by main.cpp after the panel globals).
//
// Frame time: the game marks every rendered frame for NVIDIA's latency tools (Streamline PCL,
// slPCLSetMarker). The function comes from sl.interposer's slGetFeatureFunction; hooking it
// counts rendered frames only, also with frame generation on (generated frames have no marker).
//
// A measurement runs stages one after another: each sets the measured options (every other
// measured option goes back to the game), settles, then averages the frame time. "Each option"
// runs Game, then every option on the Lighting, Shadows, Detail and Ray tracing pages at the
// values worth knowing, one at a time, then Game again (to show drift). "Presets" runs Game,
// Ultra+ and Cinematic. Nothing is saved to the ini; the previous state comes back afterwards.

// ---------------------------------------------------------------- frame timing

static volatile LONG64 g_frameTicks, g_frameCount, g_frameLast;
static volatile LONG g_markerSeen[32];
static int (*oPCLSetMarker)(uint32_t, const void*);
static bool g_frameHooked;

static int hkPCLSetMarker(uint32_t marker, const void* frame) {
    if (marker < 32) InterlockedIncrement(&g_markerSeen[marker]);
    if (marker == 4) {  // ePresentStart: once per rendered frame
        LARGE_INTEGER t;
        QueryPerformanceCounter(&t);
        LONG64 last = InterlockedExchange64(&g_frameLast, t.QuadPart);
        static LONG64 freq;
        if (!freq) { LARGE_INTEGER f; QueryPerformanceFrequency(&f); freq = f.QuadPart; }
        LONG64 d = t.QuadPart - last;
        if (last && d > 0 && d < freq) {  // skip the first and anything over a second (loads, pauses)
            InterlockedAdd64(&g_frameTicks, d);
            InterlockedIncrement64(&g_frameCount);
        }
    }
    return oPCLSetMarker(marker, frame);
}

// Called on the UI thread (MinHook is set up there) until it succeeds.
static void TryFrameHook() {
    if (g_frameHooked) return;
    HMODULE sl = GetModuleHandleW(L"sl.interposer.dll");
    if (!sl) return;
    using GetFeatureFunction = int (*)(uint32_t, const char*, void*&);
    auto get = (GetFeatureFunction)GetProcAddress(sl, "slGetFeatureFunction");
    if (!get) return;
    void* fn = nullptr;
    int r = get(4 /* kFeaturePCL */, "slPCLSetMarker", fn);
    if (r != 0 || !fn) return;
    g_frameHooked = true;
    if (MH_CreateHook(fn, (void*)hkPCLSetMarker, (void**)&oPCLSetMarker) != MH_OK || MH_EnableHook(fn) != MH_OK) {
        Log("frame timing: hook on slPCLSetMarker failed");
        return;
    }
    Log("frame timing: slPCLSetMarker hooked at %p", fn);
}

struct FrameMark { LONG64 ticks, count; };
static FrameMark FrameNow() { return {g_frameTicks, g_frameCount}; }
static float FrameMsSince(const FrameMark& m, LONG64* frames = nullptr) {
    LONG64 dt = g_frameTicks - m.ticks, n = g_frameCount - m.count;
    if (frames) *frames = n;
    if (n <= 0) return NAN;
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return (float)(dt * 1000.0 / f.QuadPart / n);
}

// ---------------------------------------------------------------- stages

struct Stage {
    std::wstring label;
    std::vector<std::pair<int, float>> vals;  // option index, value
    int ref = -1;    // stage to compare with (-1: Game); used when a parent switch had to be turned on
    int opt = -1;    // option measured (for the per-option summary)
    std::wstring valueText;
};

static struct Measure {
    int mode = 0;  // 0 idle, 1 each option, 2 presets
    std::vector<Stage> stages;
    std::vector<int> keys;  // options the stages control
    std::vector<std::pair<bool, float>> saved;  // their set/value before
    size_t stage = 0;
    DWORD stageStart = 0, settleMs = 0;
    bool sampling = false;
    FrameMark mark{};
    std::vector<float> resultMs;
} g_m;
static volatile int g_measureRequest;  // set by the panel: 1 each option, 2 presets
static std::map<std::wstring, std::wstring> g_costs;  // option key -> measured cost text ([Costs] in the ini)
static std::wstring g_measureNote;  // last outcome, shown on the action rows

static std::wstring ValueText(const Option& o, float v);

static int FindOpt(const wchar_t* key) {
    for (int i = 0; i < (int)g_opts.size(); ++i)
        if (!wcscmp(g_opts[i].key, key)) return i;
    return -1;
}

// Quality options and the switch they need.
static const wchar_t* ParentOf(const wchar_t* key) {
    static const wchar_t* map[][2] = {
        {L"AOFullRes", L"AmbientOcclusion"}, {L"AOQuality", L"AmbientOcclusion"},
        {L"ContactShadowQuality", L"ContactShadows"}, {L"SSRHalfRes", L"Reflections"}, {L"SSRQuality", L"Reflections"},
        {L"VolumetricLightQuality", L"VolumetricLights"}, {L"VolumetricFogQuality", L"VolumetricFog"},
        {L"LightShaftQuality", L"LightShafts"}, {L"SkinScatteringQuality", L"SkinScattering"},
    };
    for (auto& m : map)
        if (!wcscmp(m[0], key)) return m[1];
    return nullptr;
}

static bool Measurable(const Option& o) {
    if (o.page < 2 || o.restart || o.mgr || o.preset || o.action || o.hook) return false;
    return wcscmp(o.key, L"ShadowCascades") != 0;  // fewer cascades only lowers quality
}

// The values worth measuring for one option, given the game's own value.
static std::vector<float> MeasureValues(const Option& o) {
    std::vector<float> v;
    auto add = [&](float x) {
        if (fabsf(x - o.native) < 1e-4f) return;
        for (float y : v) if (fabsf(x - y) < 1e-4f) return;
        v.push_back(x);
    };
    if (o.kind == kToggle) add(o.native != 0 ? 0.f : 1.f);
    else if (!wcscmp(o.key, L"ShadowMapSize")) add(4096), add(8192);
    else if (o.kind == kChoice) add(3), add(0);  // Ultra, Low
    else
        for (int p = 1; p < kPresetCount; ++p)
            if (const float* x = PresetValue(kPresets[p], o.key)) add(*x);
    return v;
}

// Under g_optLock.
static void ApplyStage(const Stage& st) {
    bool reload = false;
    for (int k : g_m.keys) {
        Option& o = g_opts[k];
        bool was = o.set;
        float wv = o.value;
        o.set = false;
        for (auto& [i, v] : st.vals)
            if (i == k) o.set = true, o.value = v;
        if (o.reload && (was != o.set || (o.set && fabsf(wv - o.value) > 1e-4f))) reload = true;
    }
    if (reload) g_lastChange = GetTickCount();
    g_m.settleMs = reload ? 8000 : 4000;  // draw distance rebuilds objects for a few seconds
    g_m.stageStart = GetTickCount();
    g_m.sampling = false;
}

static void StartMeasure(int mode) {
    g_m = {};
    g_m.mode = mode;
    g_m.stages.push_back({L"Game"});
    if (mode == 1) {
        for (int i = 0; i < (int)g_opts.size(); ++i)
            if (Measurable(g_opts[i])) g_m.keys.push_back(i);
        std::map<int, int> parentStage;  // parent option -> its "on" stage
        for (int i : g_m.keys) {
            const Option& o = g_opts[i];
            const wchar_t* pk = ParentOf(o.key);
            int pi = pk ? FindOpt(pk) : -1;
            bool forceParent = pi >= 0 && g_opts[pi].native == 0;
            for (float v : MeasureValues(o)) {
                Stage st;
                st.opt = i;
                st.valueText = ValueText(o, v);
                st.label = std::wstring(o.label) + L" " + st.valueText;
                st.vals.push_back({i, v});
                if (forceParent) {
                    st.vals.push_back({pi, 1.f});
                    st.label += std::wstring(L" (with ") + g_opts[pi].label + L" on)";
                    auto it = parentStage.find(pi);
                    st.ref = it != parentStage.end() ? it->second : -1;
                }
                if (o.kind == kToggle && v != 0) parentStage[i] = (int)g_m.stages.size();
                g_m.stages.push_back(st);
            }
        }
        g_m.stages.push_back({L"Game (again)"});
    } else {
        for (int i = 0; i < (int)g_opts.size(); ++i)
            if (InAnyPreset(g_opts[i].key)) g_m.keys.push_back(i);
        for (int p = 1; p < kPresetCount; ++p) {
            Stage st;
            st.label = kPresets[p].name;
            for (auto& kv : kPresets[p].vals) st.vals.push_back({FindOpt(kv.first), kv.second});
            g_m.stages.push_back(st);
        }
    }
    for (int k : g_m.keys) g_m.saved.push_back({g_opts[k].set, g_opts[k].value});
    g_m.resultMs.assign(g_m.stages.size(), NAN);
    g_measureNote = L"Running...";
    ApplyStage(g_m.stages[0]);
    int seconds = 0;
    for (size_t i = 0; i < g_m.stages.size(); ++i) seconds += 9;
    Log("measure: started (%s, %zu stages, about %d min)", mode == 1 ? "each option" : "presets", g_m.stages.size(),
        (seconds + 59) / 60);
}

static void FinishMeasure(const wchar_t* why) {
    for (size_t j = 0; j < g_m.keys.size(); ++j) {
        Option& o = g_opts[g_m.keys[j]];
        o.set = g_m.saved[j].first, o.value = g_m.saved[j].second;
    }
    g_lastChange = GetTickCount();
    g_m.mode = 0;
    g_measureNote = why;
    Log("measure: %ls", why);
}

static std::wstring CostText(float ms, float base) {
    wchar_t b[64];
    swprintf(b, 64, L"%+.1f ms (%+.0f%%)", ms, ms / base * 100);
    return b;
}

static void SummarizeMeasure() {
    const auto& r = g_m.resultMs;
    if (g_m.mode == 2) {
        std::wstring sum;
        for (size_t i = 1; i < r.size(); ++i)
            sum += (i > 1 ? L", " : L"") + g_m.stages[i].label + L" " + CostText(r[i] - r[0], r[0]);
        Log("measure: presets vs Game %.2f ms (%.0f fps): %ls", r[0], 1000 / r[0], sum.c_str());
        g_costs[L"Preset"] = sum;
        WritePrivateProfileStringW(L"Costs", L"Preset", sum.c_str(), g_ini);
        return;
    }
    float base = (r.front() + r.back()) / 2;
    std::vector<size_t> order;
    std::vector<float> delta(r.size(), 0);
    for (size_t i = 1; i + 1 < r.size(); ++i) {
        int ref = g_m.stages[i].ref;
        delta[i] = r[i] - (ref >= 0 ? r[ref] : base);
        order.push_back(i);
    }
    std::sort(order.begin(), order.end(), [&](size_t x, size_t y) { return delta[x] > delta[y]; });
    Log("measure: each option vs Game %.2f ms (start %.2f, end %.2f), costliest first:", base, r.front(), r.back());
    for (size_t i : order)
        Log("measure:   %+6.2f ms  %+5.1f%%  %ls", delta[i], delta[i] / base * 100, g_m.stages[i].label.c_str());
    std::map<int, std::wstring> per;
    for (size_t i = 1; i + 1 < r.size(); ++i) {
        const Stage& s = g_m.stages[i];
        std::wstring& t = per[s.opt];
        t += (t.empty() ? L"" : L", ") + s.valueText + L" " + CostText(delta[i], base);
        if (s.ref >= 0) t += L" over on";
    }
    WritePrivateProfileStringW(L"Costs", nullptr, nullptr, g_ini);  // new run: drop the old ones
    if (g_costs.count(L"Preset")) WritePrivateProfileStringW(L"Costs", L"Preset", g_costs[L"Preset"].c_str(), g_ini);
    for (auto& [i, t] : per) {
        g_costs[g_opts[i].key] = t;
        WritePrivateProfileStringW(L"Costs", g_opts[i].key, t.c_str(), g_ini);
    }
    wchar_t b[64];
    swprintf(b, 64, L"%.1f ms", base);
    g_costs[L"Base"] = b;
    WritePrivateProfileStringW(L"Costs", L"Base", b, g_ini);
}

static void LoadCosts() {
    for (const wchar_t* k : {L"Preset", L"Base"}) {
        wchar_t buf[512];
        GetPrivateProfileStringW(L"Costs", k, L"", buf, 512, g_ini);
        if (buf[0]) g_costs[k] = buf;
    }
    for (auto& o : g_opts) {
        wchar_t buf[512];
        GetPrivateProfileStringW(L"Costs", o.key, L"", buf, 512, g_ini);
        if (buf[0]) g_costs[o.key] = buf;
    }
}

// Called every 100 ms from the apply thread, under g_optLock, before the options are applied.
static void MeasureTick() {
    if (int req = g_measureRequest) {
        g_measureRequest = 0;
        if (!g_frameHooked || g_frameCount < 30) {
            g_measureNote = L"Unavailable: no frame timing from the game";
            Log("measure: no frame timing (hooked %d, frames %lld, PresentStart markers %ld)", g_frameHooked,
                g_frameCount, g_markerSeen[4]);
        } else {
            StartMeasure(req);
        }
    }
    if (!g_m.mode) return;
    if (GetForegroundWindow() != g_game) return FinishMeasure(L"Stopped: the game lost focus");
    if (g_open) return FinishMeasure(L"Stopped: panel opened");
    DWORD now = GetTickCount();
    if (!g_m.sampling) {
        if (now - g_m.stageStart >= g_m.settleMs) g_m.sampling = true, g_m.stageStart = now, g_m.mark = FrameNow();
        return;
    }
    if (now - g_m.stageStart < 5000) return;
    LONG64 frames;
    float ms = FrameMsSince(g_m.mark, &frames);
    if (std::isnan(ms) || frames < 20) return FinishMeasure(L"Stopped: frames stopped (loading or paused?)");
    g_m.resultMs[g_m.stage] = ms;
    Log("measure: %ls %.2f ms (%.1f fps) over %lld frames", g_m.stages[g_m.stage].label.c_str(), ms, 1000 / ms, frames);
    if (++g_m.stage < g_m.stages.size()) return ApplyStage(g_m.stages[g_m.stage]);
    SummarizeMeasure();
    FinishMeasure(L"Done");
    MessageBeep(MB_OK);
}
