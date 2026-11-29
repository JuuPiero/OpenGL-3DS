# Opengl3DS — notes for Claude

OpenGL (GL 1.x / ES 1.1 fixed function + an ES 2.0-shaped path with PICA shader binaries, FBOs,
stereo) for 3DS homebrew, on top of citro3d. C++17 inside, plain C API outside (`include/GL/gl.h`,
`include/GL/glext.h`, `include/gl3ds.h`), static library `lib/libopengl3ds.a` with no C++ runtime
dependency (objects are malloc + placement new; C programs link it with gcc). Meant to be usable
from C, C++ and Rust FFI (GoatEngine).

## Working rules
- README.md is in **Vietnamese** (user docs); this file, code comments and identifiers in English.
- Every "works" claim needs an emulator screenshot that was looked at, or a passing host test.
- Local commits only at verified milestones (no remote). LF endings (`.gitattributes`).

## Layout
```
include/GL/gl.h, glext.h, include/gl3ds.h   public C API (226 entry points; all defined: check with nm)
source/core/        pure, host-testable code (no 3DS headers):
  pica.h              PICA enum values (static_asserted against libctru in source/checks.cpp)
  mat4.*              GL column-major matrices, picaClipFix, projection analysis (near/far)
  glmap.*             GL enum -> PICA mapping, texture format choice, color packing
  texconv.*           client pixels -> tiled PICA formats (Morton, row flip), ETC1 relayout/flip
  tev.*               glTexEnv / lighting -> TEV stages
  luts.*              light LUTs (specular, spot, distance attenuation), fog table
  prims.*             quads -> triangles, index range / conversion
  viewport.h          GL window rect -> GPU rect (rotated screens, SSAA)
source/gl_internal.h  Context G (static storage: citro3d points into it), objects, dirty bits
source/context.cpp    init, frame management, mid-frame flush, deferred frees, glEnable/glGet
source/validate.cpp   dirty state -> citro3d (viewport, depth map, blend, TEV, textures...)
source/arrays.cpp     vertex arrays, buffers, the draw path (submitDraw), immediate batches
source/immediate.cpp  glBegin/glEnd into the ring, batching
source/texture.cpp texenv.cpp lighting.cpp fog.cpp matrix.cpp raster.cpp program.cpp framebuffer.cpp
source/shaders/       ff_unlit / ff_lit vertex shaders (one .shlist -> one shbin, shared DVLP)
examples/<name>/      one .3dsx each (common.mk); tests/ host unit tests; tools/ Citra helpers
```

## Build / verify
- `make` (lib), `make examples`, `make tests` (host g++: on the owner's PC `E:\App\msys64\ucrt64\bin\g++.exe`,
  link with `-static` or the exe cannot find its DLLs). The Bash tool is devkitPro's msys2 bash.
- Citra: **portable copy** only (never the owner's `E:\App\nightly`), Vulkan renderer
  (`graphics_api = 2`). Path in `tools/local.env` (gitignored, `CITRA=...`). `tools/shot.sh <example>`
  -> `screenshots/<example>.png` + `.png.err` (log; `svcOutputDebugString` lines from `logf`).
  The window capture is 520x649: top screen at (8,31) 400x240, bottom at (48,271) 320x240;
  `tools/crop.ps1 -In -Out -X -Y -W -H -Scale` zooms a region (screenshots are small).
- Stereo check: set `render_3d = 1`, `factor_3d = 100` in the portable `user/config/sdl2-config.ini`
  (side-by-side output; the slider then reads 1.0), restore afterwards.
- Bisecting rendering bugs worked well with a scratch copy of an example + temporary `logf` of the
  state at draw time (read the `.png.err` log).

## PICA / citro3d facts this code depends on (verified in Citra unless noted)
- **Texture orientation**: the PICA samples v = 0 from the LAST stored row. GL images (row 0 = t = 0)
  are stored flipped (`uploadTiled`, `decodeTiledToRGBA8`, `etc1ToPica` flip rows; ETC1 blocks are
  also flipped inside: pixel bits, and sub-blocks swapped when the flip bit is set). Rendering into
  an FBO already matches v = t (window y = 0 is sampled at t = 0): no flip for FBOs. Earlier code
  assumed no flip and a test card with a y-flipped projection hid it — use plain projections in tests.
- **Clip space**: after the GL projection the library applies `picaClipFix`: z' = 0.5 z - 0.5 w (GL
  [-w, w] -> PICA [-w, 0], near = -w) and, for the screens, x' = y, y' = -x (the framebuffers are
  portrait). User shaders must apply it themselves (`gl3dsFixProjection`).
- **Viewport on rotated screens**: gpu.x = y·s, gpu.y = (winW − (x + w))·s, gpu.w = h·s,
  gpu.h = w·s (`core/viewport.h`). `C3D_SetViewport` disables the scissor: set the scissor after.
  SSAA (`GL3DS_INIT_ANTIALIAS`, 480x800 target + `GX_TRANSFER_SCALE_XY`) applies to the top screen
  only: `G.fbScale` is per target (the bottom screen once got scale 2 -> wrong viewports).
- **Depth** is reversed (PICA depth = 1 − GL window depth): depth funcs swap LESS<->GREATER,
  LEQUAL<->GEQUAL; clear value 1 − d. Depth map: Z-buffer `C3D_DepthMap(true, -(f-n), 1-f-offset)`;
  perspective projections use the W-buffer `C3D_DepthMap(false, -(f-n)/zNear, 1-f-offset)` (linear
  depth, from GoatEngine's findings). With the depth test disabled no depth write (GL rule).
- **Fog** table input = 1 − PICA depth (zFlip) = GL window depth; `fogTable` maps window depth back
  to eye distance with the projection (W or Z mode) — exact GL equations. Fog color is 0x00BBGGRR.
- **Colors**: clear / memory fill 0xRRGGBBAA (RGBA8), texenv constants and blend color 0xAABBGGRR,
  fog 0x00BBGGRR. `C3D_Material` and light colors are stored B, G, R; per-light products are
  `(u32)(255 * mtl * light)` without clamping -> values above 1 wrap: clamp to [0, 1].
- **GX queue**: in a frame nothing runs until `C3D_FrameEnd` (the queue is stopped by
  `C3D_FrameBegin`); `C3D_FrameBegin(SYNCDRAW)` waits for the previous frame. A memory fill
  (`C3D_FrameBufClear`) is a queue entry: call `C3D_FrameSplit(0)` first so earlier draws are queued
  before it, then rebind the framebuffer. The queue holds 32 entries: keep count (`G.queueEntries`).
- **Command buffer overflow is silent** (`GPUCMD_Add` drops): `checkCommandSpace` flushes early.
- **Mid-frame flush** (`gpuFlushAndWait`): hide the screen targets (`target->used = false`), then
  `C3D_FrameEnd(0)` + `C3D_FrameBegin(0)` (waits), restore `used`, rebind the target. GPU registers
  persist, citro3d only re-emits dirty state. Used for ring / command buffer overflow, program
  deletion while bound. The ring is reset at every frame begin and flush.
- **Copy-on-write**: objects carry `useStamp`; `useStamp > G.completed` = the GPU may still read it.
  Writing then copies (buffers, textures); freeing is deferred (`deferFree`, processed when a stamp
  completes). Writes to the ring before `ensureFrame()` could corrupt the frame still on the GPU.
- **Fixed attributes**: every attribute register 0..n−1 gets a slot (loader or fixed) so the
  attribute index equals the input register (ambiguity of `C3D_FixedAttribSet` ids avoided).
  The PICA does not normalize attributes: the FF shader multiplies colors by `attrscale.x`
  (1/255 for ubyte arrays and immediate mode, 1 for fixed values).
- `C3D_TexBind(n, NULL)` is unsafe for n > 0: unused units get an 8x8 white dummy texture.
- `C3D_RenderTargetCreateFromTex` requires VRAM and `C3D_RenderTargetDelete` panics inside a
  frame: FBOs use a bare `C3D_FrameBuf` (`C3D_FrameBufTex` + `C3D_FrameBufDepth`) bound with
  `C3D_SetFrameBuf`, no render target objects. FBO textures move to VRAM (content not kept); the CPU
  cannot write VRAM (uploads go through a linear staging copy + `GX_TextureCopy` after a split).
- citro3d's `LightLut_FromFunc` with `negative = true` reads `data[-1]` at i = 0 and overwrites an
  entry: `lightLutTable` builds signed tables itself (values for i/128, entries 128..255 negative).
- Specular is clamped to the lit side with `C3D_LightEnvClampHighlights` (GL rule; it was missing
  before: highlights showed on the unlit side). Custom material tables (glMaterialLut3DS, toon ramps over
  L.N) turn the clamp off. GL_3DS_lighting_luts tables are copied into LightState / MaterialState with a
  version; uploadLighting rebuilds a PICA LUT only when the version changes (identical tables are
  rejected by memcmp in the entry point, so per-draw calls are cheap). Custom DA tables use
  scale = 1 / (end - start), bias = -start / (end - start); sampledTable() resamples the 256 user values.
- Native uncompressed uploads (GL_RGBA8_NATIVE_3DS...) go through glCompressedTexImage2D: data in the
  PICA tiled layout is copied as is (no row flip: t3x data is already stored for the PICA).
- The PICA needs at least one enabled light when lighting is on: a black light 0 is used then.
- TEV combiner buffer: per Citra's implementation, a write by stage n is seen by stage n+2 onward.
  The fixed-function path only reads it ≥ 2 stages after the write (lit color for the 2nd+ texture
  unit) — verified with lighting + 2 units in the test card. Raw extension users: check on hardware.
- picasso: several `.v.pica` in one shbin need distinct `.proc` names + `.entry`; `.in name vN`
  records input names in the DVLE uniform table (startReg < 0x10) -> `glGetAttribLocation`.
  Uniform registers: float `0x10..0x6F` (location = reg − 0x10), int `0x70..`, bool `0x78..`.
  7 output registers fit (pos, color, 3 texcoords, view, normalquat). GS: `.gsh point c0`,
  `name.v.pica` + `name.g.pica` -> one shbin (DVLE 0 VS, DVLE 1 GS) via devkitPro's rule.
- With `factor_3d = 100` Citra reported the 3D slider as 1.0; GPU time stats from
  Citra are not meaningful.

## Gotchas in this code base
- State setters must call `flushPending()` **before** modifying state: a pending immediate batch is
  drawn with the state current at flush time (bug: squares drawn with the next glViewport).
  `markDirty()` also flushes but runs after the change — not enough on its own.
- Any code that writes citro3d uniforms / TEV / attribute config directly (the clear quad) must
  keep the caches in sync (`G.lastColorScale`, `invalidateTevCache()`, `G.lastAttr`,
  `G.lastFixedSig`) and must not return early after a partial write (bug: empty scissor box).
- In draw paths, allocate from the ring **before** `validate()` and after `checkCommandSpace`:
  a flush resets the ring, so data written before a flush must not be referenced afterwards
  (immediate batches are moved to the ring start when that happens).
- 2D overlays in examples: disable the depth test (equal depths fail `GL_LESS`) — a test read
  "slider = 0" because of this.
- `glClear` honours scissor and masks: full-buffer + full masks -> fill, otherwise a quad with depth
  map scale 0 / offset = clear depth. A depth-only fill also writes stencil (D24S8 word): it is used
  only if stencil was never enabled (`G.everStencil`).
- Shell gotchas: heredocs with long C bodies sometimes fail in this Bash tool ("unexpected EOF") —
  write files with the Write tool; `sed` with `\r?` and multi-line edits is fragile, use perl -0pi or
  the Edit tool; PowerShell `-File` does not split array arguments given as `a,b`.
