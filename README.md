# ResonanceTweaks

An ASI add-on for **Resonance: A Plague Tale Legacy** with an in-game panel (**F1**). It changes graphics settings the
game's menu doesn't offer, most of them live, and turns on the game's hidden **DLSS Ray Reconstruction** mode and
**ray-traced GI**, and adds a field of view setting and a longer sun shadow distance.

Everything is read from the running game; no game files are patched. The only file it edits is the game's own
settings file, for Ray Reconstruction (see below).

## Install

1. An ASI loader must be next to `Resonance.exe`, for example `version.dll` from
   [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) (x64).
2. Copy everything in the zip next to `Resonance.exe`:
   - `ResonanceTweaks.asi`: the add-on;
   - `sl.dlss_d.dll` and `nvngx_dlssd.dll`: the NVIDIA files Ray Reconstruction needs, which the game doesn't ship.
     Leave them out if you won't use Ray Reconstruction.
3. Start the game and press **F1**.

On the title screen and main menu, `ResonanceTweaks` and its version show under the game's own version number, so you can see at a glance that the add-on loaded.

Don't run it together with another settings ASI that also uses F1.

## The panel

| Key | |
| --- | --- |
| F1 / Esc | Open / close |
| Up / Down | Choose an option |
| Left / Right, Enter, Space, click | Change it |
| Backspace / Delete, right-click | Give it back to the game (shown as `Game (...)`) |
| Q / E, Tab, PgUp / PgDn | Page |

The game pauses while its window doesn't have focus, so the panel draws over it without taking focus, and keys
pressed while it is open don't reach the game.

With a controller (an Xbox pad, or a DualSense; for a DualSense, Cross is A, Square is X, Circle is B, L1 / R1 are LB / RB):

| Button | |
| --- | --- |
| L3 + R3 (press both sticks) | Open / close |
| D-pad or left stick up / down | Choose an option (repeats when held) |
| D-pad or left stick left / right, A | Change it |
| X | Give it back to the game |
| LB / RB | Page |
| B | Close |

While the panel is open the game doesn't see the controller.

### Presets

| Preset | Cost* | |
| --- | --- | --- |
| Game | | The game's own settings |
| Ultra+ | about 20% | 8K shadow maps, less shadow culling, full-resolution AO and reflections, volumetric fog (fog detail High), every quality at Ultra, 3x draw distance, more terrain and parallax detail |
| Cinematic | about 20% | Ultra+ plus no shadow culling, 4x draw distance, more terrain and parallax detail again, fog detail Ultra |

\* Frame time at 4K with DLSS Quality and Ray Reconstruction on an RTX 5080, chapter XIV: Game 14.0 ms, Ultra+ 16.6 ms
(+19%), Cinematic 16.9 ms (+21%). Draw distance and culling cost more in open views. Presets leave effects, exposure,
the camera and the experimental Ray tracing page alone: ray-traced shadows (about +16%) are yours to add. Changing any
option afterwards shows `Custom`.

#### Measuring costs

**Measure each option** (Presets page) times every option on the Lighting, Shadows, Detail and Ray tracing pages, one
at a time, against the game's own settings (about 6 minutes; stand still and don't touch anything). **Measure
presets** does the same for the presets (about 30 seconds). The panel closes while it runs, a beep says it's done,
and each option then shows its measured cost under its help text. Results are also in `ResonanceTweaks.log` and the
ini's `[Costs]`. Leaving the game (alt-tab) or opening the panel stops it; your settings are put back either way.

Frame time comes from the game's own per-frame markers for NVIDIA's latency tools, so with frame generation on it
times rendered frames, not generated ones.

### Cost of each option

Measured with **Measure each option** in chapter XIV (4K, DLSS Quality + Ray Reconstruction, RTX 5080). The baseline
is the game's own settings (its Ultra, 13.9 ms per frame); each row changes one option from the game's value to the
one shown, everything else as the game has it. Positive costs frame time, negative saves it. Differences under about
0.1 ms are within measurement noise, which means the option is practically free.

| Page | Option | Game's value | Changed to | Cost |
| --- | --- | --- | --- | --- |
| Lighting | Ambient occlusion | On | Off | −0.04 ms (−0.3%) |
| Lighting | AO at full resolution | Off | On | **+0.47 ms (+3.4%)** |
| Lighting | AO quality | Ultra | Low | −0.10 ms (−0.7%) |
| Lighting | Contact shadows | On | Off | −0.11 ms (−0.8%) |
| Lighting | Contact shadow quality | Ultra | Low | +0.03 ms (+0.2%) |
| Lighting | Screen-space reflections | On | Off | +0.04 ms (+0.3%) |
| Lighting | Reflections at half resolution | Off | On | −0.08 ms (−0.5%) |
| Lighting | Reflection quality | Ultra | Low | −0.03 ms (−0.2%) |
| Lighting | Volumetric lights | On | Off | **−0.97 ms (−7.0%)** |
| Lighting | Volumetric light quality | Ultra | Low | **−0.31 ms (−2.3%)** |
| Lighting | Volumetric fog | Off | On | −0.07 ms (−0.5%) |
| Lighting | Volumetric fog quality (fog on) | High | Ultra / Low | +0.02 / +0.03 ms (+0.2%) |
| Lighting | Volumetric fog detail (fog on) | Game | Ultra | about 1% (measured by hand) |
| Lighting | Light shafts | On | Off | −0.18 ms (−1.3%) |
| Lighting | Light shaft quality | Ultra | Low | −0.08 ms (−0.6%) |
| Lighting | Skin scattering | On | Off | −0.23 ms (−1.6%) |
| Lighting | Skin scattering quality | High | Ultra / Low | +0.06 ms (+0.4%) / −0.11 ms (−0.8%) |
| Lighting | Parallax mapping | On | Off | −0.02 ms (−0.2%) |
| Shadows | Shadow map resolution | 2048 | 4096 | **+1.15 ms (+8.3%)** |
| Shadows | Shadow map resolution | 2048 | 8192 | **+3.77 ms (+27.1%)** |
| Shadows | Sun shadow culling | 0.10 | 0.05 / 0.00 | −0.02 / −0.08 ms (−0.6%) |
| Shadows | Local light shadow culling | 0.020 | 0.010 / 0.000 | −0.08 / −0.03 ms (−0.5%) |
| Detail | Object draw distance | 2.0x | 3.0x / 4.0x | +0.05 ms (+0.4%) / **+0.21 ms (+1.5%)** |
| Detail | Foliage draw distance | 2.0x | 3.0x / 4.0x | −0.02 / +0.05 ms (+0.4%) |
| Detail | Terrain detail | 1.0 | 1.5 / 2.0 | −0.03 / −0.01 ms (−0.2%) |
| Detail | Parallax fine distance | 7.5 m | 11 m / 15 m | −0.04 / −0.00 ms (−0.3%) |
| Ray tracing | Ray-traced shadows | Off | On | **+2.26 ms (+16.2%)** |
| Ray tracing | Ray-traced GI | Off | On | about 0 ms (measured by hand; RT reflections alone are +0.95 ms, Photon GI brings it back down) |
| Ray tracing | DLSS Ray Reconstruction | Off (DLSS) | On | about 10 fps at 4K (measured by hand; needs a restart, so not in the run) |

The Effects page (post-processing such as depth of field or film grain), exposure, shadow cascades, sun shadow
distance and field of view aren't measured: they change the look rather than the quality, only lower it, or cost
too little to tell from noise. Draw distance and culling depend on the
view: an open vista with more objects costs more than this enclosed spot. Run **Measure each option** in your own
scenes to see them on your PC.

### Effects

Depth of field, motion blur, film grain, vignette, lens flare, lens dirt, chromatic aberration, lens distortion,
sharpening, color grading, eye adaptation.

### Lighting

Ambient occlusion (with full resolution and quality), contact shadows, screen-space reflections (with full
resolution and quality), volumetric lights, volumetric fog (off in all of the game's presets), light shafts, skin
scattering (quality isn't in the game's menu), parallax mapping, exposure (−2 to +2 EV, live).

**Volumetric fog detail** (live) makes the fog's light grid finer than the game's highest quality: the game uses
8-pixel tiles and 64 depth slices, High 6 and 96, Ultra 4 and 128. Light shafts and the fog around lamps get sharper
edges and flicker less. Ultra costs about 1% at 4K; anything finer drops to single-digit frame rates, so it stops
there. Needs volumetric fog on.

Ambient occlusion has no radius or strength to change here: with ray-traced shadows on, the game uses ray-traced AO,
and its parameters made no visible difference even at extreme values.

### Shadows

| Option | |
| --- | --- |
| Shadow map resolution | 512 to 8192 per cascade (the game's Ultra is 2048) |
| Shadow cascades | 1 to 4 |
| Sun shadow distance | 0.5x to 4x, live. Scales how far the sun's shadow cascades reach (the game ends them at about 150 m), so distant buildings and hills get their shadows. Ray-traced shadows follow the same range. Longer spreads each cascade over more ground, so near shadows get a little softer; pair it with a larger shadow map |
| Sun / local light shadow culling | Lower keeps smaller objects in shadows |

### Detail

Object draw distance, foliage draw distance (0.2x to 5x; Ultra is 2x), terrain detail, parallax fine distance. These
are baked into objects when they load, so the add-on hands them to the game's own settings path and the game
rebuilds them live within a couple of seconds.

### Ray tracing (experimental)

Everything on this page is experimental: the game's own lighting is built and tuned without ray tracing, and none
of these modes is officially part of it (Ray Reconstruction and ray-traced GI aren't in its menu at all). They work
in the scenes tested, but expect rough edges elsewhere.

| Option | |
| --- | --- |
| Ray Reconstruction (experimental) | The game has a Ray Reconstruction mode that its menu doesn't show. On: DLSS with NVIDIA's AI denoiser, cleaner ray-traced shadows and a steadier image (about 10 fps at 4K on an RTX 5080). Applies at the next game start (the row says `restart`). Needs an NVIDIA RTX card and the two DLLs above. |
| Ray-traced shadows (experimental) | The game's own option, live. Also switches ambient occlusion to ray-traced AO, and covers lamps and torches as well as the sun. Best with Ray Reconstruction. Heavy: about 15 fps at 4K. |
| Ray-traced GI (experimental) | The game's hidden Photon GI, live: switches on its ray-traced reflections and Photon GI together (GI does nothing without the reflections). In sunny scenes, sunlit ground bounces warm light into walls and shaded areas. In dark, wet places, the ray-traced reflections replace the shine from the game's reflection probes, so wet floors and metal look much less glossy. About free on an RTX 5080. Needs ray-traced shadows: without them the picture breaks up into blocky noise, so it stays off (the row says `needs RT shadows`) until they are on. |

Everything that can go into the ray-traced scene (characters, foliage, terrain, buildings) is already in it by
default.

The game also has a developer path tracer, but it is a reference view, not a mode to play in: about 4 fps at 4K, with
unfinished-looking speckle on surfaces and characters lit solid cyan. It isn't in the panel.

### Camera

| Option | |
| --- | --- |
| Field of view | 35 to 90 degrees vertical, live (the game uses 50, about 80 horizontal at 16:9). Only the gameplay camera changes; zooms such as aiming keep their ratio. |
| Camera distance | −0.5 to +3 m, live: moves the gameplay camera back (or closer) along its view direction. There is no wall collision for the extra distance, so the camera can pass through walls in tight spots. |
| Shoulder offset | −1 to +1 m, live: moves the gameplay camera sideways (positive is right). |
| Camera height | −0.5 to +1 m, live: moves the gameplay camera up or down, keeping its view direction. |
| Shoulder swap key | Off, middle mouse, mouse 4, mouse 5, F2 or F3. Moves the camera over to Amicia's other shoulder and back, smoothly, while you play. Works with or without a shoulder offset. |
| Shoulder swap button | Off, R3, L3 or View (Create on a DualSense). The same swap from an Xbox controller or DualSense: tap the button. The game no longer sees that button while this is set; L3 + R3 together still open the panel. |

## Settings file

`ResonanceTweaks.ini` next to the ASI. `[Settings]` holds your overrides; anything not listed is left to the game.
`[Game]` remembers the game's own value of each option (the game saves overridden values to its settings file too),
and the anti-aliasing mode to go back to when Ray Reconstruction is switched off.

Ray Reconstruction works by setting `AntiAliasing DLSSD` in
`%APPDATA%\Resonance A Plague Tale Legacy\ENGINESETTINGS` before the game reads it. Switching it off puts the previous
mode back.

## Diagnostics

`ResonanceTweaks.log` next to the game's exe.

## Building

`.\build.ps1` (Visual Studio 2022+ with the C++ x64 tools). `-Install` copies the ASI into the game folder (game
closed), `-Package` makes the release zip in `bin\release`. `tools\` has the Python scripts used to map the game's
settings.

## License

MIT, see `LICENSE`. Third-party parts (MinHook, NVIDIA Streamline and DLSS files) are listed in
`THIRD_PARTY_NOTICES.txt`.
