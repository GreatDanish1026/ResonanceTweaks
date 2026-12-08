// Live memory scanner for Resonance.exe (writable private/mapped memory).
//   memscan proj [aspect]           find 4x4 perspective matrices (P00*aspect ~= P11, zeros around)
//   memscan f value tol             find floats within tol of value
//   memscan cmp file                re-read addresses listed in file (one hex per line), print floats
//   memscan w addr_hex float        write a float
// Build: cl /O2 /EHsc memscan.cpp
#include <windows.h>
#include <tlhelp32.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static DWORD FindPid() {
    HANDLE s = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    PROCESSENTRY32W e{sizeof(e)};
    for (BOOL ok = Process32FirstW(s, &e); ok; ok = Process32NextW(s, &e))
        if (!_wcsicmp(e.szExeFile, L"Resonance.exe")) { CloseHandle(s); return e.th32ProcessID; }
    CloseHandle(s);
    return 0;
}

template <class F> static void ForRegions(HANDLE h, F f) {
    std::vector<unsigned char> buf;
    MEMORY_BASIC_INFORMATION mi;
    for (unsigned char* a = nullptr; VirtualQueryEx(h, a, &mi, sizeof(mi)); a = (unsigned char*)mi.BaseAddress + mi.RegionSize) {
        if (mi.State != MEM_COMMIT || (mi.Protect & (PAGE_GUARD | PAGE_NOACCESS))) continue;
        if (!(mi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE))) continue;
        if (mi.RegionSize > (1ull << 31)) continue;
        buf.resize(mi.RegionSize);
        SIZE_T got = 0;
        if (!ReadProcessMemory(h, mi.BaseAddress, buf.data(), mi.RegionSize, &got) || got < 64) continue;
        f((uintptr_t)mi.BaseAddress, buf.data(), got);
    }
}

int main(int argc, char** argv) {
    if (argc < 2) return 1;
    DWORD pid = FindPid();
    if (!pid) { puts("game not running"); return 1; }
    HANDLE h = OpenProcess(PROCESS_VM_READ | PROCESS_VM_WRITE | PROCESS_VM_OPERATION | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!strcmp(argv[1], "proj")) {
        float asp = argc > 2 ? (float)atof(argv[2]) : 16.f / 9.f;
        int n = 0;
        ForRegions(h, [&](uintptr_t base, unsigned char* p, SIZE_T sz) {
            for (SIZE_T i = 0; i + 64 <= sz; i += 4) {
                const float* m = (const float*)(p + i);
                float a = m[0], b = m[5];
                if (!(a > 0.3f && a < 4.f && b > 0.5f && b < 6.f)) continue;
                if (fabsf(a * asp - b) > 1e-3f * b) continue;
                if (m[1] != 0 || m[2] != 0 || m[3] != 0 || m[4] != 0 || m[6] != 0 || m[7] != 0) continue;
                if (fabsf(fabsf(m[11]) - 1.f) > 1e-4f && fabsf(fabsf(m[14]) - 1.f) > 1e-4f) continue;
                printf("%p  P00 %.6f P11 %.6f  fovY %.3f deg  [8..15] %g %g %g %g %g %g %g %g\n", (void*)(base + i), a, b,
                       2 * atanf(1 / b) * 57.29578f, m[8], m[9], m[10], m[11], m[12], m[13], m[14], m[15]);
                if (++n > 400) return;
            }
        });
    } else if (!strcmp(argv[1], "ortho")) {  // square orthographic projections: width = 2 / P00
        int n = 0;
        ForRegions(h, [&](uintptr_t base, unsigned char* p, SIZE_T sz) {
            for (SIZE_T i = 0; i + 64 <= sz; i += 16) {
                const float* m = (const float*)(p + i);
                float a = m[0], b = m[5];
                if (!(a > 1e-5f && a < 2.f) || fabsf(fabsf(b) - a) > 1e-6f * a + 1e-9f) continue;
                if (m[1] != 0 || m[2] != 0 || m[3] != 0 || m[4] != 0 || m[6] != 0 || m[7] != 0) continue;
                if (m[15] != 1.f || m[11] != 0 || m[8] != 0 || m[9] != 0) continue;
                printf("%p  width %.2f m  P22 %g P32 %g\n", (void*)(base + i), 2 / a, m[10], m[14]);
                if (++n > 300) return;
            }
        });
    } else if (!strcmp(argv[1], "wh")) {  // wh w h: objects with ints w,h at +0x20/+0x24; floats at +0x460
        int w = atoi(argv[2]), hh = atoi(argv[3]), n = 0;
        ForRegions(h, [&](uintptr_t base, unsigned char* p, SIZE_T sz) {
            for (SIZE_T i = 0x20; i + 0x480 <= sz; i += 4) {
                const int* q = (const int*)(p + i);
                if (q[0] != w || q[1] != hh) continue;
                const float* o = (const float*)(p + i - 0x20);
                if (!(o[0x460 / 4] > 0 && o[0x460 / 4] < 1e5f)) continue;
                printf("%p  +460: %g %g %g %g  +470: %g %g %g %g  +cc %g +d0 %g\n", (void*)(base + i - 0x20),
                       o[0x118], o[0x119], o[0x11a], o[0x11b], o[0x11c], o[0x11d], o[0x11e], o[0x11f], o[0x33], o[0x34]);
                if (++n > 100) return;
            }
        });
    } else if (!strcmp(argv[1], "seq")) {  // seq a b [c d ...]: consecutive floats
        std::vector<float> v;
        for (int i = 2; i < argc; ++i) v.push_back((float)atof(argv[i]));
        int n = 0;
        ForRegions(h, [&](uintptr_t base, unsigned char* p, SIZE_T sz) {
            for (SIZE_T i = 0; i + v.size() * 4 <= sz; i += 4) {
                const float* m = (const float*)(p + i);
                bool ok = true;
                for (size_t k = 0; k < v.size() && ok; ++k) ok = m[k] == v[k];
                if (ok && n++ < 200) printf("%p\n", (void*)(base + i));
            }
        });
        fprintf(stderr, "%d hits\n", n);
    } else if (!strcmp(argv[1], "f")) {
        float v = (float)atof(argv[2]), tol = (float)atof(argv[3]);
        int n = 0;
        ForRegions(h, [&](uintptr_t base, unsigned char* p, SIZE_T sz) {
            for (SIZE_T i = 0; i + 4 <= sz; i += 4) {
                float x = *(const float*)(p + i);
                if (fabsf(x - v) <= tol && n++ < 3000) printf("%p %.6f\n", (void*)(base + i), x);
            }
        });
        fprintf(stderr, "%d hits\n", n);
    } else if (!strcmp(argv[1], "cmp")) {
        FILE* f = fopen(argv[2], "r");
        char line[256];
        while (f && fgets(line, sizeof line, f)) {
            unsigned long long a = strtoull(line, nullptr, 16);
            float x = 0;
            ReadProcessMemory(h, (void*)a, &x, 4, nullptr);
            printf("%llx %.6f\n", a, x);
        }
    } else if (!strcmp(argv[1], "ptr")) {  // ptr lo_hex hi_hex: qwords pointing into [lo, hi)
        unsigned long long lo = strtoull(argv[2], nullptr, 16), hi = strtoull(argv[3], nullptr, 16);
        int n = 0;
        ForRegions(h, [&](uintptr_t base, unsigned char* p, SIZE_T sz) {
            for (SIZE_T i = 0; i + 8 <= sz; i += 8) {
                unsigned long long q = *(const unsigned long long*)(p + i);
                if (q >= lo && q < hi && n++ < 500) printf("%p -> %llx (+%llx)\n", (void*)(base + i), q, hi - q);
            }
        });
        fprintf(stderr, "%d hits\n", n);
    } else if (!strcmp(argv[1], "dump")) {  // dump addr_hex count: floats/qwords
        unsigned long long a = strtoull(argv[2], nullptr, 16);
        int c = atoi(argv[3]);
        std::vector<unsigned char> b(c * 4);
        ReadProcessMemory(h, (void*)a, b.data(), b.size(), nullptr);
        for (int i = 0; i < c; i += 2)
            printf("+%03x  %08x %08x  %12g %12g  q %016llx\n", i * 4, ((unsigned*)b.data())[i], ((unsigned*)b.data())[i + 1],
                   ((float*)b.data())[i], ((float*)b.data())[i + 1], *(unsigned long long*)(b.data() + i * 4));
    } else if (!strcmp(argv[1], "wf")) {  // wf file value [first count]: write to listed addresses
        FILE* f = fopen(argv[2], "r");
        float x = (float)atof(argv[3]);
        int first = argc > 4 ? atoi(argv[4]) : 0, count = argc > 5 ? atoi(argv[5]) : 1 << 30, i = 0, n = 0;
        char line[256];
        while (f && fgets(line, sizeof line, f)) {
            if (i++ < first || n >= count) continue;
            unsigned long long a = strtoull(line, nullptr, 16);
            n += WriteProcessMemory(h, (void*)a, &x, 4, nullptr) ? 1 : 0;
        }
        printf("wrote %d\n", n);
    } else if (!strcmp(argv[1], "w")) {
        unsigned long long a = strtoull(argv[2], nullptr, 16);
        float x = (float)atof(argv[3]);
        printf("%s\n", WriteProcessMemory(h, (void*)a, &x, 4, nullptr) ? "ok" : "fail");
    }
    return 0;
}
