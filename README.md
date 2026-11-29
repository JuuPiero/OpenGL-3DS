# Opengl3DS — OpenGL cho Nintendo 3DS

Opengl3DS là một bản cài đặt OpenGL cho homebrew Nintendo 3DS, chạy trên GPU **PICA200** thông qua
**citro3d**. Thư viện viết bằng C++17 bên trong nhưng chỉ xuất ra **API C thuần** (`GL/gl.h`,
`GL/glext.h`, `gl3ds.h`, mọi hàm đều `extern "C"`), nên dùng được từ C, C++ và từ Rust qua FFI
(ví dụ GoatEngine). Ý tưởng giống vitaGL (PS Vita) hay picaGL: giữ đúng ngữ nghĩa GL trên phần
cứng PICA.

- Pipeline cố định kiểu **OpenGL 1.x / OpenGL ES 1.1** (ma trận, vertex array, VBO, immediate mode,
  texture, texture environment, chiếu sáng, sương mù).
- Đường **lập trình được** dạng GL ES 2.0 nhưng dùng **shader nhị phân PICA** (picasso `.shbin`)
  thay cho GLSL, kèm geometry shader và extension điều khiển trực tiếp 6 tầng combiner (TEV).
- **Framebuffer object** (render vào texture), màn hình trên + dưới, **3D lập thể** (stereo),
  khử răng cưa SSAA cho màn hình trên.
- Thư viện tĩnh `libopengl3ds.a` không cần C++ runtime (chương trình C link bằng `gcc` được).

![test card](screenshots/testcard.png)

## Mục lục
1. [Cài đặt và build](#cài-đặt-và-build)
2. [Dùng trong dự án của bạn](#dùng-trong-dự-án-của-bạn)
3. [Những gì đã có (theo từng mảng GL)](#những-gì-đã-có)
4. [Extension](#extension)
5. [Giới hạn của PICA so với GL](#giới-hạn-của-pica-so-với-gl)
6. [Ví dụ](#ví-dụ)
7. [Kiểm thử](#kiểm-thử)
8. [Hiệu năng](#hiệu-năng)
9. [Việc còn lại](#việc-còn-lại)

## Cài đặt và build

Yêu cầu: devkitPro với devkitARM, libctru, citro3d và các công cụ `picasso`, `3dsxtool`
(gói `3ds-dev`). Biến môi trường `DEVKITPRO` / `DEVKITARM` phải được đặt (shell msys2 của devkitPro
đã đặt sẵn).

```sh
make             # build lib/libopengl3ds.a (shader cố định được nhúng sẵn)
make examples    # build mọi examples/*/ thành .3dsx
make tests       # build + chạy unit test trên máy tính (cần g++ hoặc clang++ cho máy host)
make clean
```

Unit test dùng `HOSTCXX` (mặc định `g++`; trên máy có MSYS2 ở `E:\App\msys64` thì tự dùng g++ của
ucrt64). Xem `tests/Makefile`.

## Dùng trong dự án của bạn

Thêm vào Makefile (mẫu ứng dụng 3DS của devkitPro):

```make
LIBS    := -lopengl3ds -lcitro3d -lctru -lm
LIBDIRS := /đường/dẫn/Opengl3DS $(CTRULIB)      # chứa include/ và lib/
```

Hoặc dùng `examples/common.mk` (chỉ cần một dòng `include .../examples/common.mk` và thư mục
`source/` chứa `.c`, `.cpp`, `.v.pica`).

Vòng lặp tối thiểu:

```c
#include <3ds.h>
#include <gl3ds.h>

int main(void) {
    gl3dsInit();                       /* gfxInitDefault + C3D_Init + các render target */
    while (aptMainLoop()) {
        hidScanInput();
        gl3dsSelectScreen(GL3DS_SCREEN_TOP);
        glViewport(0, 0, 400, 240);    /* tọa độ cửa sổ GL: gốc ở góc dưới-trái màn hình */
        glClearColor(0.1f, 0.1f, 0.2f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        /* ... vẽ bằng GL ... */
        gl3dsSwapBuffers();            /* gửi lệnh GPU, chuyển ảnh ra màn hình, chờ VBlank */
    }
    gl3dsExit();
    return 0;
}
```

- Màn hình trên 400×240, màn hình dưới 320×240 (theo hướng người chơi nhìn; thư viện tự xử lý
  framebuffer xoay ngang của 3DS). Đổi màn hình **không** đổi `glViewport`: hãy đặt lại viewport.
- `gl3dsInitEx(&cfg)`: `GL3DS_INIT_STEREO` (target mắt phải), `GL3DS_INIT_ANTIALIAS` (SSAA 2×2
  màn trên), `GL3DS_INIT_NO_GFX` (ứng dụng tự gọi `gfxInit*`), `GL3DS_INIT_NO_BOTTOM` (dùng màn
  dưới cho console libctru), `GL3DS_INIT_VSYNC_OFF`; kích thước command buffer (mặc định 512 KB) và
  ring đỉnh (mặc định 1 MB).
- Frame bắt đầu "lười" ở lệnh vẽ/xóa đầu tiên sau `gl3dsSwapBuffers()`, nên phần logic game chạy
  song song với GPU đang vẽ frame trước.

### Dùng từ Rust (FFI)

Các header là C thuần: chạy `bindgen` trên `include/gl3ds.h` (đã include `GL/gl.h` + `GL/glext.h`),
link tĩnh `opengl3ds`, `citro3d`, `ctru`. Lưu ý: Opengl3DS **sở hữu** context citro3d (gọi
`C3D_Init`, tạo render target màn hình); không dùng song song một backend citro3d khác trong cùng
chương trình. Nếu ứng dụng đã tự gọi `gfxInit*`, truyền `GL3DS_INIT_NO_GFX`.

## Những gì đã có

Mọi mục dưới đây đều được kiểm tra trên giả lập Citra (ảnh trong `screenshots/`) và/hoặc bằng unit
test; xem phần [Ví dụ](#ví-dụ).

**Context, framebuffer, trạng thái raster**
- `glViewport`, `glScissor`, `glDepthRange`, `glClear` (color/depth/stencil, tôn trọng scissor và
  write mask: dùng GX memory fill khi có thể, nếu không thì vẽ một quad), `glClearColor/Depth/Stencil`.
- Depth test / func / mask, cull face + front face, blending (mọi blend factor GL, `glBlendFuncSeparate`,
  `glBlendEquation(Separate)` với ADD / SUBTRACT / REVERSE_SUBTRACT / MIN / MAX, `glBlendColor`),
  logic op (`GL_COLOR_LOGIC_OP`, 16 phép), alpha test, color mask, stencil (func, mask, 8 phép
  gồm INCR_WRAP/DECR_WRAP), polygon offset, `glGetError`, `glGetString`, `glEnable/Disable/IsEnabled`,
  `glGetIntegerv/Floatv/Booleanv/Pointerv` cho các trạng thái đã cài đặt, `glHint`, `glPixelStorei`,
  `glFlush`, `glFinish`.

**Ma trận**: `glMatrixMode`, stack modelview 32 / projection 4 / texture 4 (mỗi unit), `glLoadIdentity`,
`glLoad/MultMatrix(f/d)`, `glLoad/MultTransposeMatrixf`, `glPush/PopMatrix`, `glTranslate/Rotate/Scale`,
`glOrtho(f)`, `glFrustum(f)`. Texture matrix được áp dụng trong vertex shader.

**Vertex array và buffer object**
- `glVertexPointer` / `glColorPointer` / `glNormalPointer` / `glTexCoordPointer`,
  `glClientActiveTexture`, `glEnable/DisableClientState`, `glDrawArrays`, `glDrawElements` (chỉ số
  u8 / u16, và u32 theo `GL_OES_element_index_uint`), `glDrawRangeElements`.
- Primitive: `GL_TRIANGLES`, `GL_TRIANGLE_STRIP`, `GL_TRIANGLE_FAN`, `GL_QUADS` (chuyển thành tam
  giác), `GL_QUAD_STRIP`, `GL_POLYGON`. Kiểu dữ liệu: byte, ubyte, short, float trực tiếp; ushort,
  int, uint, fixed, double được chuyển sang float khi copy.
- VBO/IBO: `glGenBuffers`, `glBindBuffer`, `glBufferData` (luôn cấp vùng nhớ mới — orphaning),
  `glBufferSubData` (copy-on-write nếu GPU còn đọc), `glMapBuffer/glUnmapBuffer`,
  `glGetBufferParameteriv`. Dữ liệu nằm trong linear memory, GPU đọc trực tiếp không cần copy.
- Mảng phía client được copy (chỉ khoảng đỉnh cần dùng) vào một ring trong linear memory.

**Immediate mode**: `glBegin/glEnd`, `glVertex*`, `glColor*`, `glNormal*`, `glTexCoord*`,
`glMultiTexCoord*`, `glRectf`. Các khối `glBegin(GL_TRIANGLES/GL_QUADS)` liên tiếp không đổi trạng
thái được **gộp thành một lệnh vẽ**.

**Texture**
- `glGenTextures`, `glBindTexture`, `glDeleteTextures`, `glActiveTexture` (3 unit),
  `glTexImage2D`, `glTexSubImage2D`, `glTexParameter*` (filter, wrap REPEAT / MIRRORED_REPEAT /
  CLAMP_TO_EDGE / CLAMP_TO_BORDER + border color, LOD bias, max level, `GL_GENERATE_MIPMAP`),
  `glGenerateMipmap`, mipmap tải từng level.
- Định dạng: RGBA / RGB / LUMINANCE_ALPHA / LUMINANCE / ALPHA với `GL_UNSIGNED_BYTE`,
  `GL_UNSIGNED_SHORT_5_6_5`, `_4_4_4_4`, `_5_5_5_1`; internal format có kích thước (RGBA8, RGBA4,
  RGB5_A1, RGB8, RGB565, LUMINANCE8/4, ALPHA8/4, LUMINANCE8_ALPHA8, LUMINANCE4_ALPHA4) được chuyển
  đổi khi tải. Dữ liệu được tile theo Morton 8×8 trên CPU.
- `glCompressedTexImage2D`: ETC1 chuẩn (`GL_ETC1_RGB8_OES`, được sắp xếp lại cho PICA) và ETC1 /
  ETC1A4 dạng gốc của PICA.
- Kích thước phải là lũy thừa của 2 (8..1024); ảnh nhỏ hơn 8 (1×1, 2×2, 4×4...) được nhân bản lên
  8×8. Kích thước không phải lũy thừa 2 bị từ chối với `GL_INVALID_VALUE`.

**Texture environment**: `glTexEnv` với REPLACE / MODULATE / DECAL / BLEND / ADD (đúng bảng theo
định dạng gốc của texture) và `GL_COMBINE` đầy đủ (REPLACE, MODULATE, ADD, ADD_SIGNED, INTERPOLATE,
SUBTRACT, DOT3_RGB, DOT3_RGBA; nguồn TEXTURE / TEXTUREn / CONSTANT / PRIMARY_COLOR / PREVIOUS;
operand; RGB_SCALE / ALPHA_SCALE), đa texture tới 3 unit. Mỗi unit là một tầng TEV của PICA.

**Chiếu sáng** — dùng **fragment lighting của PICA** (chiếu sáng theo từng pixel): `glLight*`
(tối đa 8 đèn: directional / point / spot, ambient / diffuse / specular, suy giảm hằng / tuyến
tính / bậc hai qua LUT khoảng cách, spot cutoff + exponent qua LUT spot), `glMaterial*` (ambient,
diffuse, specular, emission, shininess qua LUT D0), `glLightModel` (ambient toàn cục, two-side),
`GL_COLOR_MATERIAL` (AMBIENT_AND_DIFFUSE, DIFFUSE, AMBIENT, EMISSION, SPECULAR). Vertex shader tính
normal matrix (nghịch đảo chuyển vị) và quaternion pháp tuyến cho PICA.

**Sương mù**: `glFog` LINEAR / EXP / EXP2 với màu tùy ý → bảng fog LUT của PICA, được tính lại từ ma
trận chiếu và depth range nên khớp phương trình GL theo khoảng cách mắt (cả phép chiếu phối cảnh và
trực giao).

**Đường lập trình được** (dạng GL ES 2.0): `glCreateShader(GL_VERTEX_SHADER / GL_GEOMETRY_SHADER)`,
`glShaderBinary(GL_SHADER_BINARY_PICA_3DS, .shbin)`, `glCreateProgram`, `glAttachShader`,
`glLinkProgram`, `glUseProgram`, `glGetProgramiv/InfoLog`, `glGetUniformLocation` (thanh ghi uniform
PICA, hỗ trợ `ten[i]`), `glUniform{1,2,3,4}{f,i}(v)`, `glUniformMatrix{2,3,4}fv`,
`glGetAttribLocation` (tên khai báo bằng `.in` trong picasso), `glVertexAttribPointer`,
`glEnable/DisableVertexAttribArray`, `glVertexAttrib*`. Uniform được lưu riêng cho từng program.
Với geometry shader, mọi kiểu primitive (kể cả `GL_POINTS`, `GL_LINES`) được vẽ dạng
`GPU_GEOMETRY_PRIM` — ví dụ point sprite.

**Framebuffer object**: `glGenFramebuffers`, `glBindFramebuffer`, `glFramebufferTexture2D`
(color attachment, texture RGBA8 / RGB8 / RGB565 / RGBA5551 / RGBA4), renderbuffer depth
(`GL_DEPTH_COMPONENT16`, `GL_DEPTH_COMPONENT24`, `GL_DEPTH24_STENCIL8`), `glCheckFramebufferStatus`.
Texture gắn vào FBO được chuyển sang VRAM.

**Nền tảng (`gl3ds.h`)**: `gl3dsInit/InitEx/Exit`, `gl3dsSwapBuffers`, `gl3dsSelectScreen`,
`gl3dsSelectEye` (stereo), `gl3dsGet3DSlider`, `gl3dsStereoFrustumf` (frustum lệch trục cho từng
mắt), `gl3dsDepthMode` (Z / W-buffer), `gl3dsClipFixMatrix` / `gl3dsFixProjection` (cho shader
người dùng), `gl3dsShaderEntry`, `gl3dsProgramGeometryStride`, `gl3dsGetStats` (số lệnh vẽ, đỉnh,
lần flush giữa frame, dung lượng ring / command buffer, thời gian CPU/GPU).

## Extension

| Extension | Nội dung |
|---|---|
| `GL_3DS_shader_binary` | `GL_SHADER_BINARY_PICA_3DS`: shader picasso cho `glShaderBinary`; `gl3dsShaderEntry` chọn entry (DVLE) trong file có nhiều shader; `GL_GEOMETRY_SHADER`. |
| `GL_3DS_texture_combiners` | `glCombinerStages3DS`, `glCombinerSrc3DS`, `glCombinerOp3DS`, `glCombinerFunc3DS`, `glCombinerScale3DS`, `glCombinerColor3DS`, `glCombinerBufferWrite3DS`, `glCombinerBufferColor3DS`: điều khiển trực tiếp 6 tầng TEV (dùng khi có program, hoặc với `glEnable(GL_TEXTURE_COMBINERS_3DS)` cho pipeline cố định). Nguồn thêm: `GL_FRAGMENT_PRIMARY_COLOR_3DS`, `GL_FRAGMENT_SECONDARY_COLOR_3DS` (kết quả fragment lighting), `GL_PREVIOUS_BUFFER_3DS`; hàm thêm `GL_MULTIPLY_ADD_3DS`, `GL_ADD_MULTIPLY_3DS`; operand theo kênh `GL_SRC_R/G/B_3DS`. |
| `GL_3DS_compressed_texture_native` | `GL_ETC1_RGB8_NATIVE_3DS`, `GL_ETC1_ALPHA4_NATIVE_3DS` và các định dạng không nén `GL_RGBA8_NATIVE_3DS`, `GL_RGB8_NATIVE_3DS`, `GL_RGB5_A1_NATIVE_3DS`, `GL_RGB565_NATIVE_3DS`, `GL_RGBA4_NATIVE_3DS`, `GL_LUMINANCE8_ALPHA8_NATIVE_3DS`, `GL_LUMINANCE8_NATIVE_3DS`, `GL_ALPHA8_NATIVE_3DS`, `GL_LUMINANCE4_ALPHA4_NATIVE_3DS`, `GL_LUMINANCE4_NATIVE_3DS`, `GL_ALPHA4_NATIVE_3DS` (qua `glCompressedTexImage2D`): dữ liệu đã ở bố cục tile của PICA (ví dụ file t3x của tex3ds), tải nguyên vẹn. |
| `GL_3DS_lighting_luts` | `glLightLut3DS(light, lut, values[256], start, end)` (`lut` = `GL_SPOT_LUT_3DS` hoặc `GL_DISTANCE_ATTENUATION_LUT_3DS`): bảng tra tùy ý cho nón spot (theo cos góc, -1..1) và suy giảm theo khoảng cách (start..end) của từng đèn, thay cho tham số GL. `glMaterialLut3DS(input, values[256])` (`input` = `GL_LUT_INPUT_NH_3DS`, `_VH_`, `_NV_` hoặc `_LN_3DS`): thay bảng specular (N.H)^shininess của vật liệu; với bảng tùy ý specular không bị kẹp ở mặt khuất sáng (dùng cho toon shading theo L.N). `NULL` = quay về tham số GL. Bảng giống hệt lần trước thì không tốn gì (chỉ so sánh). |
| `GL_OES_compressed_ETC1_RGB8_texture` | ETC1 chuẩn, được sắp xếp lại khi tải. |
| `GL_OES_element_index_uint` | chỉ số u32 (được chuyển thành u16; khoảng chỉ số phải < 65536). |
| `GL_OES_mapbuffer` | `glMapBuffer` / `glUnmapBuffer`. |
| `GL_ARB_framebuffer_object` (một phần) | FBO như trên. |
| Khác | ARB_multitexture, ARB_vertex_buffer_object, ARB_texture_env_combine / add / dot3 / crossbar, texture_mirrored_repeat, texture_border_clamp, EXT_blend_color / minmax / subtract / func_separate, EXT_stencil_wrap, SGIS_generate_mipmap. |

### Shader người dùng: lưu ý quan trọng
- Shader PICA ghi trực tiếp **không gian clip của PICA**: z từ −w (gần) tới 0 (xa) và màn hình mặc
  định xoay 1/4 vòng. Hãy dựng ma trận chiếu GL bình thường rồi gọi `gl3dsFixProjection(m)` (theo
  framebuffer đang bind lúc gọi) trước khi `glUniformMatrix4fv`. Pipeline cố định tự làm việc này.
- PICA **không chuẩn hóa** thuộc tính: tham số `normalized` của `glVertexAttribPointer` bị bỏ qua
  với byte/short (màu ubyte đến shader dạng 0..255 — nhân 1/255 trong shader). Kiểu ushort / int /
  fixed / double được chuyển sang float (khi đó `normalized` có tác dụng).
- Không có fragment shader: tầng fragment là các combiner (extension ở trên).
- Toạ độ texture theo quy ước GL (t = 0 là hàng ảnh đầu tiên khi tải).

## Giới hạn của PICA so với GL

- **Không có điểm và đường thẳng** trong phần cứng: `GL_POINTS`, `GL_LINES*` chỉ vẽ được khi program
  có geometry shader (ví dụ `examples/shader`); với pipeline cố định chúng bị bỏ qua (ghi log một lần).
- **Không có flat shading** (`GL_FLAT` được chấp nhận nhưng vẫn nội suy), không có clip plane người
  dùng, không có texgen, display list, accumulation buffer, `glPolygonMode`, line stipple,
  `glReadPixels`, `glCopyTexImage2D`, cube map (chưa làm), texture 1D/3D.
- **Depth đảo ngược**: PICA lưu 1 = gần, 0 = xa; thư viện tự đổi phép so sánh (`GL_LESS` → GREATER...)
  và giá trị clear, nên với ứng dụng mọi thứ vẫn như GL.
- **W-buffer**: mặc định (`GL3DS_DEPTH_AUTO`) phép chiếu phối cảnh dùng W-buffer (độ sâu tuyến tính
  theo khoảng cách mắt, độ chính xác đều và bảng sương mù chính xác); phép chiếu trực giao và shader
  người dùng dùng Z-buffer. So sánh độ sâu giữa hai loại phép chiếu khác nhau trong cùng frame có thể
  không khớp — dùng `gl3dsDepthMode(GL3DS_DEPTH_Z)` nếu cần.
- **Polygon offset**: PICA không có thành phần theo độ dốc; `units` chính xác (đơn vị của buffer 24
  bit), `factor` được xấp xỉ bằng 4 đơn vị cho mỗi đơn vị factor.
- **Specular** bằng 0 ở phía khuất sáng (N.L <= 0) như GL (PICA "clamp highlights"), trừ khi dùng bảng `glMaterialLut3DS`.
- **Chiếu sáng**: màu đèn / vật liệu bị kẹp vào [0, 1] (thanh ghi 8 bit); chỉ có một vật liệu (thiết
  lập cho `GL_BACK` riêng bị bỏ qua); luôn là "local viewer"; không có `GL_SEPARATE_SPECULAR_COLOR`
  (specular cộng trước khi texture, như mô hình màu đơn của GL ES 1.1); với `GL_COLOR_MATERIAL`
  chế độ DIFFUSE hoặc AMBIENT riêng lẻ là xấp xỉ (cả ambient và diffuse cùng nhân màu đỉnh); LUT suy
  giảm khoảng cách phủ tới nơi cường độ còn 1/256 (tối đa 1024 đơn vị). Khi bật lighting mà không bật
  đèn nào, một đèn đen được dùng (PICA cần ít nhất một đèn).
- **Texture**: chỉ kích thước lũy thừa 2 (8..1024); tối đa 3 unit; texture của FBO nằm trong VRAM: nội
  dung cũ không được giữ khi gắn vào FBO, không cập nhật một phần bằng CPU (`glTexSubImage2D` trả
  `GL_INVALID_OPERATION`) và không `glGenerateMipmap`. Tham số `GL_TEXTURE_MIN/MAX_LOD` được chấp
  nhận nhưng không có tác dụng; nếu bộ lọc mipmap được chọn mà thiếu level, chỉ level 0 được dùng.
- **FBO**: chỉ một color attachment là texture; không có depth texture / color renderbuffer.
- **Stencil**: một bộ thiết lập cho cả hai mặt (không có `glStencilFuncSeparate`).
- Trạng thái GPU chỉ thực thi khi frame được gửi: sửa buffer/texture giữa các lệnh vẽ vẫn đúng ngữ
  nghĩa GL nhờ copy-on-write (tốn bộ nhớ tạm cho tới khi GPU xong frame).

## Ví dụ

Mỗi thư mục trong `examples/` build ra một `.3dsx`; ảnh chụp từ Citra nằm trong `screenshots/`.

| Ví dụ | Nội dung | Ảnh |
|---|---|---|
| `cube` | Khối lập phương có texture quay (vertex array, `glDrawArrays`, mipmap, depth, culling); màn dưới kiểm tra toạ độ cửa sổ, viewport một phần, clear có scissor. | `screenshots/cube.png` |
| `lit_fog` | Fragment lighting: đèn hướng, đèn điểm có suy giảm, đèn spot, specular, color material; sương mù LINEAR (trên) và EXP2 (dưới); khối có texture được chiếu sáng. | `screenshots/lit_fog.png` |
| `immediate` | `glBegin/glEnd` (gộp batch), blending, cộng màu, quad strip, alpha test, stencil; màn dưới: các blend equation, blend color, logic op XOR. | `screenshots/immediate.png` |
| `vbo` | VBO xen kẽ + IBO 16 bit, `glBufferSubData` / `glMapBuffer` mỗi frame, IBO 8 bit, console libctru in thống kê. | `screenshots/vbo.png` |
| `rtt` | Render vào texture (FBO + depth renderbuffer), dấu định hướng đúng quy ước GL. | `screenshots/rtt.png` |
| `shader` | Vertex shader picasso (sóng), uniform, `glVertexAttribPointer`, combiner; point sprite bằng geometry shader từ `GL_POINTS`. | `screenshots/shader.png` |
| `stereo` | 3D lập thể: vẽ hai mắt với `gl3dsSelectEye` + `gl3dsStereoFrustumf`, độ lệch theo thanh trượt 3D. | `screenshots/stereo.png` (Citra chế độ side-by-side) |
| `testcard` | Mỗi ô một tính năng: mọi định dạng texture, ETC1, các chế độ texenv / combine, đa texture, texture matrix, wrap / filter / mipmap, depth func, polygon offset, clear có color mask, depth mask, stencil, alpha test, SSAA. | `screenshots/testcard.png` |
| `stress` | Ring 16 KB + command buffer 32 KB để buộc flush GPU giữa frame (1200 lệnh vẽ / frame); texture bị ghi đè giữa hai lệnh vẽ (copy-on-write). | `screenshots/stress.png` |

## Kiểm thử

- `make tests`: unit test chạy trên máy tính cho phần logic thuần (toán ma trận, tile Morton và
  chuyển định dạng texture, lật ETC1, ánh xạ `glTexEnv` → TEV, ánh xạ enum GL → PICA, LUT chiếu sáng
  / sương mù, chuyển quad → tam giác, ánh xạ viewport).
- Giả lập: `tools/shot.sh <ví-dụ> [giây]` chạy `examples/<ví-dụ>/<ví-dụ>.3dsx` trong một bản Citra
  **portable** (đường dẫn `citra.exe` đặt trong biến `CITRA` hoặc file `tools/local.env`, renderer
  Vulkan) rồi lưu `screenshots/<ví-dụ>.png` và log `screenshots/<ví-dụ>.png.err`.
  `tools/crop.ps1` cắt và phóng to một vùng ảnh để soi.
- Những gì Citra không mô phỏng được (thời gian GPU thật, chế độ gas của fog...) chưa được kiểm tra.

## Hiệu năng

- Không cấp phát bộ nhớ trong lệnh vẽ: mảng phía client đi vào ring linear memory (mặc định 1 MB),
  thiết lập đỉnh dựng trên stack.
- Trạng thái GL chỉ được đẩy xuống citro3d khi thay đổi (dirty flags), citro3d lại chỉ ghi thanh ghi
  GPU bị đổi; cấu hình thuộc tính / giá trị cố định / hằng combiner được cache.
- VBO được GPU đọc trực tiếp; `glBufferData` dùng orphaning để không chặn GPU.
- Khi ring hoặc command buffer đầy, thư viện gửi phần đã ghi, chờ GPU rồi tiếp tục trong cùng frame
  (không mất lệnh vẽ); `gl3dsGetStats().midFrameFlushes` cho biết nên tăng kích thước nào.
- Hai biến thể vertex shader cố định (có / không chiếu sáng) nằm chung một khối code, đổi qua lại
  không phải tải lại code shader.

## Việc còn lại

- **Trình biên dịch GLSL → PICA** (hiện chỉ nhận shader nhị phân picasso).
- Điểm / đường thẳng cho pipeline cố định (geometry shader nội bộ), `glPointSize` / `glLineWidth`.
- Cube map, depth texture (shadow map của PICA), texture thủ tục (unit 3).
- `glReadPixels`, `glCopyTexImage2D`, `glTexSubImage2D` cho texture VRAM (qua GX TextureCopy).
- Specular tách riêng (`GL_SEPARATE_SPECULAR_COLOR`), vật liệu mặt sau.
- Kiểm tra trên máy 3DS thật (mọi kết quả hiện tại là trên Citra).
