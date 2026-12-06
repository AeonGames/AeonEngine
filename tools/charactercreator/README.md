# Character Creator

A native Qt6 editor for modular SIDEKICK characters. The central `QWindow` is
rendered by AeonEngine, not Qt3D or a separate preview renderer. It uses the same
scene update, compute skinning, and `Renderer::RenderScene` protocol as the game.
The parts/preview/palette workflow is based on CharacterAssembler; Fuse-specific
Substance processing, cloth fitting, and morph controls are not part of this tool.

## Build

In addition to the engine and Qt6 development dependencies, the optional
`SideKick` plugin needs **Assimp, libarchive, yaml-cpp, SQLite3, and libpng**.
SQLite3 and libpng are already engine dependencies. Additional package names:

| Platform | Packages |
| --- | --- |
| Arch / MSYS2 | `assimp`, `libarchive`, `yaml-cpp` (use the matching MinGW prefix on MSYS2) |
| Ubuntu / Debian | `libassimp-dev`, `libarchive-dev`, `libyaml-cpp-dev` |
| Homebrew | `assimp`, `libarchive`, `yaml-cpp` |
| vcpkg | Enable the manifest feature `sidekick` through `VCPKG_MANIFEST_FEATURES` |

Build the `charactercreator` CMake target in the existing build tree. It depends
on the configured engine plugins and shared game/shader assets. No licensed
character package is required to compile or to run the synthetic importer tests.

`BUILD_SIDEKICK_PLUGIN` and `BUILD_CHARACTER_CREATOR` default to `ON`. If importer
dependencies are absent, configuration skips the plugin and creator with a status
message; other engine targets are unaffected. Either option can also be disabled
explicitly. Windows binaries have the usual `.exe` extension. Apple builds reuse
the world editor's development signing entitlements.

## Run

Run from the repository root:

```sh
./gcc64/bin/charactercreator --renderer Vulkan
./gcc64/bin/charactercreator --renderer OpenGL
```

On Apple Silicon use the corresponding build directory and `--renderer Metal`.
Linux uses Qt's **xcb** platform because the engine's native surfaces currently
use X11/GLX/Xlib; a Wayland Qt surface cannot be passed as an X11 window ID.

When present, `game/sidekick/characters.db` is opened automatically. Otherwise the
editor opens an empty workspace. Use **File > Open Character Database** for an
engine-native library or Synty's colour metadata, and **Import Unity Packages**
to add licensed packs. Multiple packs can be combined.

```sh
./gcc64/bin/charactercreator \
  --library /path/to/Synty_Sidekick.db \
  --package /path/to/Starter.unitypackage \
  --package /path/to/Knights.unitypackage
```

We use the **Unity `.unitypackage`**, a gzip-compressed tar containing original
FBX sources. The Unreal packages contain `.uasset` files and are not supported.
Neither Unity, Unreal, nor Blender is required for this import path.

## Editing And Saving

- The outfit list contains full-body presets whose named parts are available.
  Partial presets and presets requiring other packs are not offered as complete
  characters. Every available part remains selectable by slot.
- Select a slot, then a part or `None`. Part names and palette entries have
  tooltips when their labels are elided.
- Choose a palette or edit a colour through its swatch or a double-click.
  Palette coordinates come from the database. Without that metadata, package
  imports use an editable neutral palette rather than guessing property IDs.
  All parts share one atlas through their authored UVs. Named presets can cover
  only skin, clothing, or materials; applying one updates its slots and preserves
  the other colours. Complementary records with the same name/species are combined.
  Native libraries start with the complete atlas from their material template,
  and recipe colours are layered over that baseline.
- Left-drag orbits; middle/right-drag pans; the wheel zooms. With viewport focus,
  `F` frames the character and `Home` resets the camera.
- Undo/redo records character edits. Compatible native animations have a selector,
  pause/play control, and playback speed. Controls are disabled in bind-pose-only
  sessions. The warning icon explains skipped source assets.

**Save / Save As** writes a versioned JSON recipe with selected parts, palette
entries, animation name, and source package/database paths relative to the recipe.
It does not embed licensed meshes. Open a recipe with the File menu or `--recipe`.

**Export Native Assets** explicitly writes to an empty destination directory:

```text
character.mdl
meshes/*.msh
skeletons/character.skl
materials/character.mtl
textures/palette.png
animations/*.anm       (compatible native clips, when present)
```

Add that directory to the engine resource paths alongside the engine's shared
assets, then load `character.mdl`. The model keeps its shared engine shader
material shader selection. Existing nonempty export directories are refused.

## Plugin Contract

The engine loads `SideKick` through its normal plugin configuration. It registers
a resource constructor under the type name `SideKick`; no new renderer interface
or import subsystem is required. The public interface is in
[SideKick.hpp](../../include/aeongames/SideKick.hpp).

After engine initialization, construct an empty source using
`ConstructResource(ResourceId{"SideKick", uint32_t{0}})` and get its `SideKick`
interface from the returned `UniqueAnyPtr`. Alternatively,
`ResourceId{"SideKick", absolutePackagePath}.Get<SideKick>()` opens a package.

`ImportPackage` indexes archive members without extracting them. `OpenDatabase`
reads native character tables or Synty's named palettes and colour-slot mapping.
`GetParts`, `GetPresets`, and `GetPalettes` expose the available choices.
`Compose(Character)` converts selected FBX meshes on demand and caches native
`Mesh`, `Skeleton`, `Texture`, `Material`, and `Model` resources, returning the
model's `ResourceId` for a normal `Model Component`.

Bone indices are remapped by name. The skeleton grows to include extra joints
found in hair/accessory parts, preserving existing indices and cached models.
Reloaded sources get a new cache namespace. Per-vertex influences are reduced to
the strongest four and normalized to the engine's packed 64-byte source layout.
Archive sizes and traversal state are bounded; archive paths are never extracted.

## Current Limits

- Raw package parts preview in their original bind pose. Runtime FBX animation
  retargeting and Unity humanoid Avatar behavior are not implemented. Native
  `.anm` clips must use the exact skeleton joint order. Missing clips or clips
  whose frame/joint dimensions differ are skipped with a warning.
- The local cooked library may have a 90-joint skeleton with an 88-joint `Idle`
  clip. Re-cook a matching skeleton/clip pair to enable that animation; the creator
  does not silently change the installed assets.
- The shared SIDEKICK material uses the RGB palette, metallic 0 and roughness 0.5.
  Synty's unset PBR channels, masks, decals, and FBX blend shapes are not imported
  as additional engine material or morph features.
- Native library paths resolve through the engine's configured resource paths.
  This tool does not embed source packs or databases inside saved recipes.

## Verification

The existing `unit-tests` target includes `SideKickTest.*` when the plugin is
built. Synthetic FBX/Unity-package fixtures cover archive rejection, deferred
cooking, palette painting, shared meshes, extra joints, source reload isolation,
native export/reload, and animation compatibility without shipping any Synty art.
The opt-in real-pack test reads `AEON_SIDEKICK_TEST_PACKAGES` (semicolon-separated
paths) and optional `AEON_SIDEKICK_TEST_DATABASE`.

On a real desktop, run an opt-in native GUI smoke test into an empty directory:

```sh
./gcc64/bin/charactercreator --renderer Vulkan --smoke-test gcc64/creator-smoke-vulkan
./gcc64/bin/charactercreator --renderer OpenGL --size 800x600 --smoke-test gcc64/creator-smoke-gl
```

This changes real controls, checks undo/redo, saves and reloads a recipe, exports
native assets, and verifies nonblank changed preview pixels. It writes initial,
edited, and reloaded preview/UI screenshots. Windows open without activation;
the test sends no desktop mouse/keyboard input and does not attach to other apps.
It is not part of unattended CTest. Individual captures are also available with
`--screenshot preview.png` and `--ui-screenshot creator.png`.

For Python-driven Qt palette verification, install PySide6 and Pillow in the test
Python environment, then use an empty output directory:

```sh
python3 tests/creator_palette_smoke.py --renderer OpenGL --output gcc64/palette-check-gl
python3 tests/creator_palette_smoke.py --renderer Vulkan --output gcc64/palette-check-vulkan
```

The opt-in `--capture-requests` bridge applies requests to the actual palette
combo box on the Qt GUI thread and captures frames through the engine API.
The Python driver checks that no assigned slots disappear, colours outside each
preset remain unchanged, and the sequence changes rendered pixels. Presets for
materials absent from the selected character can legitimately leave an individual
frame unchanged. Reports and before/after screenshots stay in the output directory.
No desktop mouse/keyboard focus or browser automation is required. Repeat
`--package` on the Python command to verify direct Unity-package imports.

## Licensed Content

Synty packages, extracted content, cooked output, baked palettes, and screenshots
of licensed characters must not be committed to this public repository. Keep
inputs and derivatives outside the worktree or under ignored paths such as
`synty/` and the build tree. The creator rejects recipe/export destinations in
nonignored source-tree locations. Only importer/editor code and synthetic tests
belong in the repository.