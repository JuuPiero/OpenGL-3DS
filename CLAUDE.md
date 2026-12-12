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
include/GL/gl.h, glext.h, include/gl3ds.h   public C API (every declaration defined: check with nm)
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
source/expand.cpp     CPU expansion: points, lines, polygon modes, flat shading, slope polygon offset
source/dlist.cpp      display lists (op stream, DL_RECORD hooks in the listable entry points)
source/accum.cpp      accumulation buffer (16-bit fixed point in CPU memory)
source/proctex.cpp    GL_3DS_procedural_texture (citro3d C3D_ProcTex)
source/shaders/       ff_unlit / ff_lit vertex shaders (one .shlist -> one shbin, shared DVLP) and
                      ff_texgen.vert (GLSL, baked by tools/bin/glsl2pica at library build time)
source/glsl/          GLSL compiler (pure, host-testable; compiled out by GLSL_COMPILER=0 except
                      container.*): common (arena, diag), ast.h, front.cpp (preprocessor, parser,
                      types), eval.h (generic symbolic evaluator), vs.cpp (vertex codegen, RA),
                      fs.cpp (fragment lowering + TEV planner), pica_asm.* (encoder, .shbin),
                      build.cpp (checkShader / buildProgram -> container), container.h (format)
tools/glsl2pica/      host tool: GLSL -> program container / .shbin / --bake C tables / --dump
examples/<name>/      one .3dsx each (common.mk); tests/ host unit tests; tools/ Citra helpers
```

## Build / verify
- `make` (builds tools/bin/glsl2pica first, then the lib), `make noglsl` (lib without the
  runtime compiler), `make examples`, `make tests` (host g++: on the owner's PC `E:\App\msys64\ucrt64\bin\g++.exe`,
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

## Real-hardware rules (found 2026-12-01 on an Old 3DS; Citra accepts every one of these violations)
Each of these hung the PICA on hardware (first command list never completes: P3D IRQ missing, frame 2
blocks in C3D_FrameBegin) while Citra drew normally. Checked with bring-up apps in the scratchpad.
- **Vertex shader outputs**: every output register except o0 must be written by **exactly one
  instruction with the full xyzw mask** — compute into temporaries, then `mov oN, rN`. Several partial
  writes (`dp4 o2.x` / `dp4 o2.y` / `dp4 o2.w`) or unwritten components hang. ff_unlit / ff_lit and
  ThreeDS lit_inst / lit_tbn follow it; the GLSL compiler (vs.cpp output stage) gathers each varying
  group into one full move (missing components = 0). tests/test_glsl.cpp `checkOutputWrites` enforces it
  on every compiled test shader. o0 written by 4 partial dp4 is fine (devkitPro examples do it).
- **texcoord0.w** mapped in the output map (o2.w → texcoord0w, outattr clock bit 16) hangs unless unit 0
  samples a cube / shadow map: validate.cpp `applyTexcoord0W` edits the DVLE outmap (libctru's
  outmapData / outmapClock) per draw and writes SH_OUTMAP_* itself when the bound program is unchanged
  (C3D_BindProgram of the same program does not re-configure); FF programs start with it unmapped.
- **Vertex loaders**: each loader's components, padding codes included, must cover the whole stride
  (core/vertex_loader.h); one loader per attribute without padding hangs.
- (precaution, not isolated on its own) **Texture units** the draw does not sample are disabled right before every draw
  (`enableOnlyUsedTextureUnits`: C3Di_UpdateContext, then byte 0 of TEXUNIT_CONFIG): citro3d 1.7 cannot
  unbind units 1 / 2 (`C3D_TexBind(1, NULL)` dereferences NULL → data abort at 0xC).
- (precaution) **Memory fills**: one buffer per fill (color, then depth) — libctru's GX queue completes a
  color + depth fill on PSC0 alone; the hardware boot log never showed the second unit's PSC1.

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

## GLSL compiler (source/glsl) — how it works and what to keep in mind
- No C++ runtime: everything is POD in an `Arena` freed after each compilation; errors `longjmp` out
  of `Diag::error` (no destructors may be pending: keep it that way). Variables modified after `setjmp`
  and read after the jump must be `volatile` (build.cpp).
- One evaluator (`eval.h`, `Eval<D>`) runs the checked AST abstractly over a domain: `VsGen`
  (instructions), `FsGen` (combiner expression nodes), `FloatDomain` (constant folding, the tests'
  reference). Functions inline, loops unroll (conditions must fold; a counter changed after a
  run-time break is not a constant — use the for-step), branches become predication (`select`).
  `discard` sets no predicate flag (values after it are irrelevant).
- VS IR: SSA-like vregs (only gathers / dots / scalar ops write a vreg in several masked
  instructions), memoized CSE, then DCE, output retargeting (never across relative addressing), linear
  scan per component slot, operand legalization (one uniform/constant register per instruction; SGE/SLT
  /DPH inverted forms; MAD/MADI chosen by which operand is a uniform; MAD descriptors must be < 32).
- VS limits: 512 instructions (vertex unit code memory; picasso says the same), 128 operand
  descriptors, 96 float uniform registers (user uniforms from c0 up, constants from c95 down, the
  hidden `gl3ds_ClipFix` after the uniforms). Matrices are one register per ROW (GL column-major data is
  transposed by glUniformMatrix, as for picasso), arrays one register per element.
- Clip fix: `gl_Position` is GL clip space; codegen emits x' = sx x + rx y, y' = sy y + ry x
  (uniform `gl3ds_ClipFix` = (1,1,0,0) for FBOs, (0,0,1,-1) for the rotated screens, written by
  validate.cpp when the orientation changes) and z' = 0.5 z - 0.5 w.
- Output map: one register per semantic group; texcoord0w shares texcoord0's register (out-table masks
  use bit 0 = x, unlike opdesc masks where bit 3 = x). 7 output registers max.
- FS: nodes are hash-consed scalars per component; RGB is re-vectorized lane by lane (a lane simplified
  by a neutral constant is re-expanded), alpha planned separately, then merged stage by stage. Avoid
  lane-dependent simplification in `FsGen::prim` (it breaks vectorization); `mix` must stay a LERP (a
  SUB would clamp); `(x*k1)*k2` with literal constants is reassociated.
- Combiner buffer (Citra model, matches the reference rasterizer): stage n's write is visible from
  stage n+2; the buffer starts at 0 for stage 0 and shows the buffer COLOR from stage 1 on. The planner
  keeps reads >= 2 stages after the write with no write in between, and uses the buffer color as a
  second constant only from stage 1 (a first stage needing it is moved).
- Varyings: values packed into the 4 color lanes (vec3/vec4 at lane 0, scalars anywhere), texture
  coordinates must be components of one varying (no per-pixel math) and go to the texcoord set of the
  PICA unit the lookup gets (cube / shadow / projective: unit 0). Unit 2 always uses texcoord2 (citro3d
  has no API for the "unit 2 reads texcoord1" bit).
- Program container (`container.h`, version 1): header (CtrHeader with the CtrFs plan inline) + shbin +
  CtrNode[] (uniform expressions) + CtrUniform[] + CtrAttrib[] + strings. Changing a struct changes
  the format: bump CTR_VERSION once containers are in the wild (baked tables in apps are rebuilt by
  their Makefiles). Locations of GLSL uniforms = entry * 256 + element.
- Baked programs: `glsl2pica --bake` hashes the exact file bytes (FNV-1a); `gl3dsRegisterBakedPrograms`
  tables are searched by glCompileShader (skip compiling) and glLinkProgram (load the container).
- Tests: `tests/test_glsl.cpp` has a PICA VS interpreter (decodes the shbin itself) and a TEV simulator;
  add a case for every planner / codegen change. `tools/bin/glsl2pica --dump` is the fastest way to look
  at generated code. The compiler is ~150 KB of ARM code (-Os, see Makefile per-file flags).

## Other PICA / citro3d facts found while doing v2
- picasso syntax: `.out name texcoord0.xy`, `.out name texcoord0w oN.w`; loops are `for iN`, `ifu bN`
  / `.else`, `callu`, `breakc`. Only src1 (7 bits) may be a uniform in format-1 instructions.
- Cube maps: face images uploaded like 2D images (row flip) come out in GL's orientation for all six
  faces (verified head-on in examples/cubemap). C3D_Tex's `data` / `cube` are a union: free the six
  faces of a cube, never `tex.data`.
- Procedural texture color LUT entries are 0xAABBGGRR. The proctex coordinate set must be fed by the
  vertex shader even when that unit has no texture (`texcoordUnits()`).
- PICA user clip plane: GPUREG_FRAGOP_CLIP (enable) + CLIP_DATA0..3 (float24, PICA clip space);
  citro3d never touches them, so writing them with GPUCMD is safe.
- Synchronous VRAM read-back mid-frame: `gpuBeginSync()` (C3D_FrameEnd with the screen targets hidden)
  → `C3D_SyncTextureCopy` (outside a frame it waits for the GPU and runs at once) → `gpuEndSync()`.
  Framebuffer pixel (GL window x, y) on the rotated screens: gx = y*s, gy = (winW-1-x)*s, stored row
  fbH-1-gy, tiled like textures (verified with glReadPixels in examples/fbcopy).
- Shadow mode (from the reference software rasterizer): depth = z/w*scale + offset after the depth
  map (24-bit, big-endian in bytes 0..2, intensity byte 3 = combiner GREEN, nearest kept); lookup
  (Shadow2D, unit 0): s, t (divided by w unless orthographic), reference = min(|texcoord0w|, 1) - 2*bias,
  lit = stored >= ref ? intensity : 0. The library uses orthographic mode, a non-reversed depth map in
  the shadow pass and green = 0. VERIFIED 2026-12 in Citra Qt's software renderer (portable copy + Qt DLLs, qt-config.ini
  graphics_api=0): the "map at depth ~0" seen before was OUR bug — the shadow clear computed (u32)(1.0f * 16777215.0f
  + 0.5f) = 0x1000000 in float (depthBits() now, in double); the shadow pass also disables the depth test (no depth
  buffer). Older note: the portable Citra Vulkan build here leaves the map at depth ~0; its
  software renderer is unavailable (SDL without rendering) — unverified, flag it in any report.
  Root cause found later: this Citra emulates PICA shadow rendering in Vulkan only with
  VK_EXT_fragment_shader_interlock (blacklisted on the NVIDIA driver, absent on the AMD iGPU); a
  depth texture written by a shadow pass reads back as one uniform value. `physical_device = 1` in the
  portable config's `[Renderer]` selects the AMD device (useful when the NVIDIA one fails with
  vk::OutOfDeviceMemoryError); OpenGL / software renderers do not start with this SDL build.
- `GL_LIGHT_MODEL_LOCAL_VIEWER` default is now GL's (infinite viewer); ThreeDS requests the local
  viewer. Light / material colors above 1 divide the env colors by 2 / 4 and scale the last lighting
  stage (TevInput::lightScale).
- GL_3DS_lighting_maps (lighting.cpp): bump mode / unit / z reconstruction and shadow mode / unit are
  LightEnv state uploaded with keys (`pl.bumpKey`, `pl.shadowKey`), per-light shadow enable in the
  light loop. In combiner / program mode `usedTextureUnits()` adds the bump and shadow units while
  lighting is active (they feed the lighting unit, no combiner names them); FF mode does not (the
  texenv stages would modulate by them). citro3d `C3D_LightEnvBumpNormalZ(true)` = z from the map.
  Bump mapping verified through ThreeDS (picasso shader with full tangent-frame quaternions); the FF
  shaders' quaternion (180 degrees about the +Z / normal bisector) has no uv-aligned tangent.
- Perspective shadow pass: in W-buffer mode the PICA computes depth = z * scale + **w * offset** (the
  offset is multiplied by w per pixel, see Citra's rasterizer): scale 0, offset 1 / zFar stores linear
  w / zFar, matching `GL_TEXTURE_SHADOW_PERSPECTIVE_3DS` lookups with r = w / zFar. The same rule means
  the W-buffer is wrong for modelviews whose w is not 1 (projective matrices) and the polygon offset
  in W mode scales with w.
- Combiner mode unit 0: `unitTexture(0)` returns the cube map while `GL_TEXTURE_CUBE_MAP` is enabled
  (then, as before, when no complete 2D texture is bound).

## Gotchas found in v2
- Local function declarations inside `extern "C"` blocks get C linkage: declare internal helpers in
  gl_internal.h (two link errors came from `void accumClear();` written inside glClear).
- textureMakeVram can be re-entered through ensureFrame -> framebufferBind -> fboUpdate: switch the
  storage first, then queue copies.
- Long heredocs in the Bash tool fail; perl `-0pi` replacements with `\n` inside C string literals are
  easy to get wrong (they were written as real newlines) — use the Edit / Write tools for code.
- Citra may die with `vk::OutOfDeviceMemoryError` when the host is low on memory: retry later and
  restore any screenshot that run overwrote.

## GL_EXT_map_buffer_range (added for TwoDS)
- `glMapBufferRange` (arrays.cpp): INVALIDATE_BUFFER swaps in new storage only when the buffer is in
  use (no copy, old storage deferred-freed); UNSYNCHRONIZED skips copy-on-write; anything else that
  writes goes through `bufferPrepareWrite` (copy-on-write). `GL_MAP_PERSISTENT_BIT_EXT` is accepted:
  draws never check `mapped` (they read `b->data` at draw time), so persistent streaming works.
- Data written into mapped buffers needs no cache maintenance: citro3d's `C3D_FrameEnd(0)` flushes
  the whole linear heap from the data cache (verified: renderqueue.o references
  `__ctru_linear_heap` + `GSPGPU_FlushDataCache`); mid-frame flushes use the same FrameEnd(0).
- Streaming pattern (TwoDS GLDevice, examples/vbo): one buffer per frame (two alternating), mapped
  WRITE | UNSYNCHRONIZED | PERSISTENT at frame start, written at increasing offsets; when it fills
  up mid-frame, map again with INVALIDATE_BUFFER (orphan). Frames are synchronized at their first
  draw (SYNCDRAW), so frame N+2 may rewrite frame N's buffer; with GL3DS_INIT_VSYNC_OFF it may not.
- `gl3dsStats::waitMs`: ticks spent in `C3D_FrameBegin` (lazy frame start = wait for the previous
  frame and, with vsync, the vblank pacing of citro3d's FrameSync) + mid-frame flushes / sync
  read-backs, reported at swap. A frame's CPU cost = wall time between swaps - waitMs (TwoDS's
  `Application::frameCpuMs`); measuring around the draw calls alone includes the vsync wait.

## GLSL normal maps (2026-12, PiaEngine surface shaders)
- VS builtin `gl3ds_EyeQuaternion` (vec4) goes straight to the normal-quaternion output (vs.cpp NQ route) instead of
  the quaternion derived from `gl3ds_EyeNormal`; FS output `gl3ds_Normal` (vec3) is analysed in compileFragment
  (`normalLeaves`): x / y must be the red / green lanes of ONE 2D lookup (`t * 2 - 1`, scales allowed and dropped:
  the lighting unit unpacks the texel itself), z the blue lane (else reconstructZ, bit 8 of `CtrFs::bump`). Sets
  `FS_BUMP` + `CtrFs::bump` (the former padding: unit in bits 0-1) — the container layout is unchanged (no
  CTR_VERSION bump; old containers read 0 = no bump). A constant (0, 0, 1) is ignored; anything else is an error
  (per-pixel `normalize` = N_ERR). uploadLighting (lighting.cpp) takes bump mode / unit / reconstructZ from the
  program when it has FS_BUMP, overriding `glLightingBumpMap3DS`. Test `glsl_normal_map` (also runs PiaEngine's
  fallback: tangent frame 0 → the same quaternion as gl3ds_EyeNormal alone).
- build.cpp sampler → uniform-table remap was done in place: a unit already moved to table index j could be
  moved again by sampler j (two units sampling one texture). Fixed with `unitDone[4]`; it hit programs with
  several samplers whose table index (other uniforms first) equalled a later sampler's index (few other uniforms).

## Found while adding ThreeDS instancing (2026-11)
- GLSL `gl3ds_EyeNormal` / `gl3ds_EyePosition` routing (vs.cpp): both names share the prefix
  "gl3ds_Eye" — the check used `name[6]` ('E' for both), so the normal was routed as a position and
  the normal quaternion became `-normal` (w = 0). Everything lit through ff_texgen (env maps, eye-linear
  shadow lookups) and every GLSL program with fragment lighting was lit from the wrong side; it looked
  plausible on the texgen example only because that example's sphere was wound inside out (both fixed;
  `glsl_vs_eye_normal_quaternion` checks the routing with the VS interpreter: shbin output types 1 =
  normalquat, 8 = view). Compare lit draws through different shader paths (FF vs GLSL vs picasso) in
  screenshots when touching any of them.
- Baked FF variants (`ff_texgen.shbin`) depend on `tools/bin/glsl2pica` in the Makefile: a compiler fix
  rebuilds them (they were silently kept before).
- `submitDrawOnce` skips `C3D_SetBufInfo` when the buffer config equals `G.lastBuf` (`lastBufValid`;
  code that sets citro3d buffer info itself, like the clear quad, must clear the flag).
- Measured per-draw CPU cost in Citra (instruction counts): ~57 µs for a draw where only uniforms change
  (validate ~12, attribute setup ~5, drawInternal bookkeeping ~13, `C3D_DrawElements` ~27 of which
  ~15 is citro3d's floor with nothing dirty), ~85 µs for ThreeDS's full lit-material path.

## Found with PiaEngine's 3DS render work (2026-11)
- `gl3dsInitEx` after `gl3dsExit` rebuilds `G` (placement new): an app switching libraries (TwoDS <-> ThreeDS) otherwise
  kept caches (light LUT versions, TEV / attribute / uniform caches) that skipped uploads the new GPU state needed.
  GL objects of the old context are dropped (gl3dsExit never freed them): delete them before exiting.

## Per-draw CPU cost (2026-12-10, PiaEngine 1000 lit cubes without instancing: 103 -> 73 ms in Citra)
Measured with temporary `svcGetSystemTick` scopes (Citra counts instructions; each scope costs ~1 us of its own,
so trust only totals without them). What a draw no longer pays, and the invariant each saving relies on:
- **FF uniforms** (`uploadFFMatrices`): only what changed since the last upload to the bound FF program —
  usually the modelview (mv / normal matrix; mvp for the unlit / texgen programs). `G.matrixVersion[5]`
  (modelview, projection, texture 0..2) is bumped by `matrixChanged()`; **code writing a stack top directly
  must bump it** (expand.cpp does). `G.ffUniformsValid` is cleared by every program bind and by any other
  writer of FF uniform registers (the clear quad): registers are shared by all programs, citro3d keeps
  the last values in `C3D_FVUnif` and re-uploads them after a bind. Texgen planes are compared by value.
- **One `C3Di_UpdateContext` per draw**: `enableOnlyUsedTextureUnits` runs it before its TEXUNIT_CONFIG
  override only when citro3d may write that register in its next update (`g_texUnitsPending`: set by
  `applyTextures`, `applyProcTex` binds and each frame start — an APT restore re-dirties citro3d's texture
  state between frames) or an output map is pending; otherwise `C3D_DrawElements`' own update writes
  nothing there. **A new citro3d call that sets C3DiF_TexAll / TexStatus (C3D_TexBind, C3D_TexShadowParams,
  C3D_ProcTexBind...) must set `g_texUnitsPending`**, or unused units get enabled (real-hardware rule).
- **`source/c3d_uniforms.c` replaces citro3d's uniforms.o** (same symbols, zlib notice): C3D_UpdateUniforms
  skips clean groups of 4 dirty flags with one word load (the original scanned 2 x 96 bytes per draw); the
  GPU commands are identical. It defines every symbol of citro3d 1.7's uniforms.o, so the archive member is
  never pulled (libopengl3ds before libcitro3d on the link line); a citro3d whose uniforms.o gains symbols
  fails to link — then update the copy from citro3d's source/uniforms.c.
- `FRAGOP_CLIP` off is written once per frame (`g_clipOffWritten`, reset at frame start like the above).
- Attribute setup: `SrcArray` has no default member initializers (only the registers a draw uses are filled);
  alignment checks use masks (`%` by a variable = a library division call on the ARM11); BufInfo compares
  only the used entries.
