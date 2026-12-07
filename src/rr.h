#pragma once
// DLSS Ray Reconstruction. The game has its own Ray Reconstruction mode ("AntiAliasing DLSSD"
// in ENGINESETTINGS) but does not ship the files it needs (sl.dlss_d.dll, nvngx_dlssd.dll).
// The mode is read once at startup, so the add-on sets the line before the game reads the
// file (from DllMain) according to ini [Settings] RayReconstruction; the game keeps it when it
// rewrites the file. The previous mode is kept in ini [Game] AntiAliasing for switching back.

// g_rrSession / g_rrFilesOk are declared in main.cpp next to the options.

static std::wstring ExeDir() {
    wchar_t b[MAX_PATH];
    GetModuleFileNameW(nullptr, b, MAX_PATH);
    if (wchar_t* s = wcsrchr(b, L'\\')) s[1] = 0;
    return b;
}

static bool FileExists(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static void ApplyAAModeAtStartup() {
    std::wstring dir = ExeDir();
    g_rrFilesOk = FileExists(dir + L"sl.dlss_d.dll") && FileExists(dir + L"nvngx_dlssd.dll");
    wchar_t appdata[MAX_PATH];
    if (!GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH)) return;
    std::wstring path = std::wstring(appdata) + L"\\Resonance A Plague Tale Legacy\\ENGINESETTINGS";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) { Log("ENGINESETTINGS not found (first start?)"); return; }
    std::string s;
    char buf[4096];
    for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) s.append(buf, n);
    fclose(f);

    // "\tAntiAliasing <MODE>" in the {Video section
    size_t key = s.find("AntiAliasing ");
    while (key != std::string::npos && key > 0 && s[key - 1] != '\t' && s[key - 1] != ' ' && s[key - 1] != '\n')
        key = s.find("AntiAliasing ", key + 1);
    if (key == std::string::npos) { Log("ENGINESETTINGS has no AntiAliasing line"); return; }
    size_t vb = key + 13, ve = s.find_first_of("\r\n", vb);
    if (ve == std::string::npos) ve = s.size();
    std::string cur = s.substr(vb, ve - vb), next = cur;

    int want = GetPrivateProfileIntW(L"Settings", L"RayReconstruction", -1, g_ini);
    if (want == 1) {
        if (!g_rrFilesOk) {
            Log("Ray Reconstruction is on but sl.dlss_d.dll / nvngx_dlssd.dll are missing next to the game: not switching");
        } else if (cur != "DLSSD") {
            std::wstring w(cur.begin(), cur.end());
            WritePrivateProfileStringW(L"Game", L"AntiAliasing", w.c_str(), g_ini);
            next = "DLSSD";
        }
    } else if (want == 0 && cur == "DLSSD") {
        wchar_t prev[32];
        GetPrivateProfileStringW(L"Game", L"AntiAliasing", L"DLSS", prev, 32, g_ini);
        next.clear();
        for (const wchar_t* c = prev; *c; ++c) next += (char)*c;  // ASCII mode names
        if (next.empty() || next == "DLSSD") next = "DLSS";
    }
    if (next != cur) {
        s.replace(vb, ve - vb, next);
        std::wstring tmp = path + L".rtk";
        FILE* o = _wfopen(tmp.c_str(), L"wb");
        bool ok = o && fwrite(s.data(), 1, s.size(), o) == s.size();
        if (o) fclose(o);
        if (ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            Log("anti-aliasing set to %s (was %s)", next.c_str(), cur.c_str());
        } else {
            DeleteFileW(tmp.c_str());
            Log("could not write ENGINESETTINGS; anti-aliasing stays %s", cur.c_str());
            next = cur;
        }
    } else {
        Log("anti-aliasing %s", cur.c_str());
    }
    g_rrSession = next == "DLSSD";
}
