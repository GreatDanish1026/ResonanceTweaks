#pragma once
// Volumetric fog detail. The fog is computed in a froxel grid: screen tiles of N pixels
// (16 at the game's Low fog quality, 8 above) by Z depth slices (64). The grid is sized every
// frame (game+1e99a30) from three developer-menu variables that live in the exe's data:
//   override tile size (byte)  game+43c21ec   read at game+1e99a82
//   tile size (int, px)        game+43c253c   initialised at game+265c0c
//   Z slices (int)             game+43c288c   initialised at game+2657fb
// Writing them is live. Tile 4 / 128 slices costs about 1% at 4K DLSS Quality; tile 2 / 256
// slices drops to single-digit fps, so the choices stop at 4.

namespace fog {

static uint8_t* g_override;
static int32_t* g_tile;
static int32_t* g_slices;

// Target of a rip-relative operand: instruction at site, disp32 at site+dispAt, length len.
static uint8_t* RipTarget(uint8_t* base, uintptr_t site, const uint8_t* op, size_t opLen, int dispAt, int len) {
    uint8_t* p = base + site;
    if (memcmp(p, op, opLen)) return nullptr;
    int32_t d;
    memcpy(&d, p + dispAt, 4);
    return p + len + d;
}

static void Install(uint8_t* base) {
    static const uint8_t movImm[] = {0xC7, 0x05};              // mov dword [rip+d], imm32
    static const uint8_t movzx[] = {0x44, 0x0F, 0xB6, 0x15};   // movzx r10d, byte [rip+d]
    auto slices = RipTarget(base, 0x2657fb, movImm, 2, 2, 10);
    auto tile = RipTarget(base, 0x265c0c, movImm, 2, 2, 10);
    auto ovr = RipTarget(base, 0x1e99a82, movzx, 4, 4, 8);
    if (slices != base + 0x43c288c || tile != base + 0x43c253c || ovr != base + 0x43c21ec) {
        Log("fog: grid variables not where expected (other game version); fog detail off");
        return;
    }
    g_override = ovr, g_tile = (int32_t*)tile, g_slices = (int32_t*)slices;
    Log("fog: grid variables found (tile %d, slices %d)", *g_tile, *g_slices);
}

// level 0 = the game's grid, 1 = High (6 px, 96 slices), 2 = Ultra (4 px, 128 slices).
static void Apply(int level) {
    if (!g_tile) return;
    static const int tiles[] = {8, 6, 4}, slices[] = {64, 96, 128};
    if (level < 0 || level > 2) level = 0;
    *g_tile = tiles[level];
    *g_slices = slices[level];
    *g_override = level ? 1 : 0;
}

}  // namespace fog
