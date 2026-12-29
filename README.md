# model-tools

LEGO Universe 3D model viewers for NIF meshes, HKX collision data, and LXFML brick models.

> **Note:** This project was developed with significant AI assistance (Claude by Anthropic). All code has been reviewed and validated by the project maintainer, but AI-generated code may contain subtle issues. Contributions and reviews are welcome.

Part of the [LU-Rebuilt](https://github.com/LU-Rebuilt) project.

## Tools

### nif_viewer

![A Stromling in the NIF viewer, playing its own animation](docs/images/nif-viewer.png)

3D viewer for Gamebryo NIF mesh files.

```
nif_viewer [file.nif | file.kfm] [animation.kf] [--screenshot out.png [seconds]]
```

**Features:**
- Textures (files beside the model or elsewhere in the client's `res`, and pictures inside the NIF), vertex colors,
  material colors, transparency, texture transforms and the maelstrom pattern
- Animations: what a file does by itself, and `.kf` files. Models from a client's `res` folder get the
  animations of their `.kfm` files in a list. Moving parts, skins on bones, visibility, colors, transparency and moving textures
- Colors follow the game's default LEGO shader. Its reflections and highlights, and the game's other shaders, are not
  reproduced: those parts get texture times color. So do blended parts without vertex colors and without a shader tag
  in their name, such as the icons over characters' heads
- HKX collision overlay (togglable): orange for what the game collides with, with its convex radius; grey for scene
  meshes, which never collide
- Generate HKX collision shapes from NIF geometry (File > Generate HKX)
- Save generated HKX files (File > Save HKX)
- NIF structure tree (blocks, meshes, nodes, materials, textures, animations)
- Click-to-select mesh highlighting with tree sync
- Wireframe toggle
- `--screenshot` saves the picture at that time and ends

**Keyboard shortcuts:**
- `Ctrl+O` — Open file
- `Ctrl+Shift+O` — Open an animation for the model
- `Space` — Play or stop
- `Ctrl+G` — Generate HKX from loaded NIF
- `Ctrl+Shift+S` — Save HKX
- `Esc` — Deselect

### hkx_viewer

![Collision shapes in the HKX viewer](docs/images/hkx-viewer.png)

Viewer for Havok HKX physics/collision files (binary packfile and XML formats).

```
hkx_viewer [file.hkx]
```

**Features:**
- Renders all shape types: box, sphere, capsule, convex hull, triangle mesh, compressed mesh, extended mesh
- Scene data rendering (hkxScene node hierarchy with meshes)
- Transparent solid + wireframe two-pass rendering
- HKX structure tree with shape hierarchy, rigid bodies, physics systems
- Checkbox visibility toggles per shape in tree
- Click mesh in viewport to jump to tree node and vice versa
- Supports both binary packfile (.hkx) and XML format

**Keyboard shortcuts:**
- `Ctrl+O` — Open file
- `Esc` — Deselect

### lxfml_viewer

![A ship of bricks in the LXFML viewer](docs/images/lxfml-viewer.png)

Viewer for LEGO brick models in LXFML and LXF formats.

```
lxfml_viewer [file.lxfml or file.lxf]
```

**Features:**
- Loads .lxfml (XML) and .lxf (ZIP archive containing IMAGE100.LXFML)
- Supports the LXFML versions 2 (Models), 4 (Scene/LDD) and 5 (Bricks/LU). Files of other versions can open too, but the viewer was not checked with them
- Brick geometry loaded from .g primitive files via configurable client root
- Per-brick material colors from LEGO color database (80+ colors)
- Model structure tree (bricks, parts, cameras, rigid systems)

**Keyboard shortcuts:**
- `Ctrl+O` — Open file
- `Ctrl+R` — Set client root directory
- `Esc` — Deselect

**Setup:** Set the client root to the game's `res/` directory so the viewer can find brick geometry files in `brickprimitives/lod0/`.

## USD tools (⚠️ work in progress)

The `nif2usd` / `usd2nif` / `kf2usd` / `hkx2usd` / `object2usd` tools below are
under active development (beta). Static geometry, materials, textures and
collision export work and validate under `usdchecker`; composed rigs import into
Blender and the skinned mesh **deforms correctly on playback**. A stray oversized
display bone and a few per-clip decompose warnings remain. See
[`lu-assets/src/usd/README.md`](https://github.com/LU-Rebuilt/lu-assets/tree/main/src/usd)
for details.

### nif2usd

Console tool (no Qt) that exports a NIF model to a [Universal Scene
Description](https://openusd.org) stage, so LU meshes can be opened in
Blender, Houdini, Maya or `usdview`.

```
nif2usd <input.nif> [output.usd|.usda|.usdc] [--z-up]
```

**Exports:**
- One `UsdGeomMesh` per render mesh, in world space, triangulated, with
  per-vertex normals, the first UV set (`st`), and authored vertex colors
  (`displayColor`/`displayOpacity`) when present
- A `UsdPreviewSurface` material per mesh, driven by the NIF's
  `NiMaterialProperty` colors, with the diffuse texture wired through a
  `UsdUVTexture` (texture paths preserved verbatim as asset references)
- Stage metadata: Y-up (as LU's NIF geometry; `--z-up` bakes a +90° X
  rotation and marks the stage Z-up instead), meters, and source provenance
- LU-specific data USD has no native slot for (LOD bands, skin bone
  bindings) as `lu:*` custom attributes; `usd2nif` does not read them yet

**Output format:** `.usda` (text, default) or `.usdc` (binary crate),
inferred from the output extension. Output defaults to `<input>.usda`.

See
[`lu-assets/src/usd/`](https://github.com/LU-Rebuilt/lu-assets/tree/main/src/usd)
for the translation library.

### usd2nif

The inverse of `nif2usd`: import a USD stage back into a NIF the client loads.

```
usd2nif <input.usd|.usda|.usdc> [output.nif] [--z-up]
```

**Imports:** every `UsdGeomMesh` becomes a `NiTriShape`/`NiTriShapeData`
(positions, normals, `st` UVs, vertex colors); the bound `UsdPreviewSurface`
becomes a `NiMaterialProperty`, and a connected texture becomes a
`NiSourceTexture`. A flat root-node scene is emitted (per-mesh transforms baked
into vertices). Normals and UVs per face corner, as Blender writes them, split
the vertices they differ on. Meshes that are invisible on the stage, such as the
LOD levels not selected, come back with their hidden flag set. A Z-up stage is
turned to NIF's Y-up; `--z-up` treats the stage as Z-up whatever it says.

Not byte-identical to any original NIF — USD doesn't carry Gamebryo's exact
block layout — but produces a valid, loadable model. Round-trip verified on the
client corpus: geometry, diffuse and emissive colors, alpha and texture paths
survive NIF → USD → NIF. Ambient becomes 0.25, glossiness 10, and specular a
grey. Skeletons/animation/collision import lands in later phases.

### kf2usd

Export a KF animation to a UsdSkel animation stage.

```
kf2usd <input.kf> [output.usda|.usdc] [--fps N] [--clip N]
```

Each `NiControllerSequence` clip in the KF becomes a `UsdSkelAnimation` (per-joint
translate/rotate/scale time samples) under one skeleton, so a model's whole
animation set exports to a single stage. `--fps` sets time codes per second
(default 30); `--clip N` exports only clip index N. Opens as skeletal animation
in Blender/Houdini/Maya or plays in `usdview`.

### hkx2usd

Export an HKX collision file to USD.

```
hkx2usd <input.hkx> [output.usda|.usdc]
```

Collision shapes become `UsdGeomMesh` prims (`purpose = "guide"`) under a
`/collision` scope, so a model's physics can be inspected alongside its mesh in
Blender/Houdini/Maya or usdview. Convex-hull, box and mesh shapes are all
tessellated; the original Havok shape class is kept as a `lu:hkxShapeType`
attribute.

### object2usd

Compose a *whole object* — model + its complete animation set + collision —
into one USD stage.

```
object2usd --kfm <res-path.kfm> --client-root <dir> [out.usda|.usdc]
object2usd --lot <id> --cdclient <db.sqlite> --client-root <dir> [out.usda|.usdc]
```

Drive it either from a KFM animation manifest or from a CDClient LOT.
`--client-root` is the packed or unpacked client directory (the VFS root used to
resolve the referenced NIF/KF/ETK/HKX files). The composed stage is a single
`SkelRoot` holding the model geometry, one `UsdSkelAnimation` per clip (with ETK
event keys and KFM transition metadata), and a `Collision` scope per physics
component. When the render asset is a KFM it pulls in both the model NIF and the
whole set of KFs it references. See
[`lu-assets/src/usd/object_to_usd.h`](https://github.com/LU-Rebuilt/lu-assets/tree/main/src/usd).

`--max-anims N` caps the number of animation clips. Some objects (the player
minifig has ~1100) carry so many clips that the resulting 80+ MB stage can crash
an interactive Blender session, even though the file is valid — cap it (e.g.
`--max-anims 20`) for a light, openable file. `--no-anims` skips animation
entirely (model + collision only).

**Building:** `nif2usd`, `usd2nif`, `kf2usd`, `hkx2usd` and `object2usd` require
OpenUSD (see Requirements) and are built by default; pass
`-DMODEL_TOOLS_BUILD_USD=OFF` to skip them (and the OpenUSD dependency) if you
only want the Qt viewers.

## Requirements

- Qt6 (Widgets, OpenGLWidgets)
- OpenGL
- zlib (for LXFML ZIP extraction)
- OpenUSD 24.x+ — for `nif2usd` only. A system install is used when
  present; otherwise it is built from source (slow). Skippable via
  `-DMODEL_TOOLS_BUILD_USD=OFF`.

## Building

```bash
cmake -B build
cmake --build build -j$(nproc)
```

For local development:

```bash
cmake -B build -DFETCHCONTENT_SOURCE_DIR_LU_ASSETS=/path/to/local/lu-assets \
               -DFETCHCONTENT_SOURCE_DIR_TOOL_COMMON=/path/to/local/tool-common
```

## Acknowledgments

Format parsers built from:
- **[nif.xml](https://github.com/niftools/nifxml)** / **[NifSkope](https://github.com/niftools/nifskope)** — Authoritative Gamebryo NIF/KF format definitions
- **[HKXDocs](https://github.com/SimonNitzsche/HKXDocs)** — HKX binary format documentation
- **[lu-toolbox](https://github.com/Squareville/lu-toolbox)** — Blender LXFML reference for brick geometry assembly and material colors
- **[NexusDashboard](https://github.com/DarkflameUniverse/NexusDashboard)** — LXFML rendering pipeline reference
- **[lcdr/lu_formats](https://github.com/lcdr/lu_formats)** — Kaitai Struct format definitions
- **Ghidra reverse engineering** of the original LEGO Universe client binary

## License and credit

Copyright (C) 2026 [the LU-Rebuilt contributors](https://github.com/LU-Rebuilt). Free software under the [GNU Affero General Public License, version 3](LICENSE): use it, change it and pass it on, but keep the copyright line and the license, say what you changed, and offer the source code, also to people who only use it over a network. What you make with it is yours; the license is about the program, not about your mods.

You do not have to name us anywhere else. If you would like to:

> Made with [LU Model Tools](https://github.com/LU-Rebuilt/model-tools) by the LU-Rebuilt contributors

The libraries in it have licenses of their own: [THIRD_PARTY_NOTICES](THIRD_PARTY_NOTICES).

LEGO and LEGO Universe are trademarks of the LEGO Group. This project is not affiliated with or endorsed by the LEGO Group, NetDevil or Gazillion Entertainment. The game's own files are not covered by this license.
