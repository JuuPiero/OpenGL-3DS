# Opengl3DS — OpenGL cho Nintendo 3DS

Opengl3DS là một bản cài đặt OpenGL cho homebrew Nintendo 3DS, chạy trên GPU **PICA200** thông qua
**citro3d**. Thư viện viết bằng C++17 bên trong nhưng chỉ xuất ra **API C thuần** (`GL/gl.h`,
`GL/glext.h`, `gl3ds.h`, mọi hàm đều `extern "C"`), nên dùng được từ C, C++ và từ Rust qua FFI
(ví dụ GoatEngine). Ý tưởng giống vitaGL (PS Vita) hay picaGL: giữ đúng ngữ nghĩa GL trên phần
cứng PICA.

- Pipeline cố định kiểu **OpenGL 1.x / OpenGL ES 1.1** đầy đủ: ma trận, vertex array, VBO, immediate
  mode, **display list**, texture (2D, **1D**, **cube map**, **NPOT**, **depth / shadow map**,
  **texture thủ tục**), **texgen**, texture environment, chiếu sáng (cả **specular tách riêng**,
  **vật liệu mặt sau**, màu > 1), sương mù, **điểm / đường thẳng**, `glPolygonMode`, **flat shading**,
  **clip plane**, **accumulation buffer**, `glReadPixels` / `glCopyTexImage2D`.
- **GLSL ES 1.00 / 3.00**: vertex shader được biên dịch thành mã máy PICA, fragment shader được hạ
  xuống 6 tầng texture combiner (TEV). Biên dịch **lúc build** (`tools/glsl2pica`, đường chính) hoặc
  lúc chạy (`glShaderSource` / `glCompileShader`, tùy chọn).
- Vẫn nhận **shader nhị phân PICA** (picasso `.shbin`) + geometry shader, và extension điều khiển trực
  tiếp 6 tầng combiner.
- **Framebuffer object** (render vào texture / renderbuffer màu / shadow map), màn hình trên + dưới,
  **3D lập thể** (stereo), khử răng cưa SSAA cho màn hình trên.
- Thư viện tĩnh `libopengl3ds.a` không cần C++ runtime (chương trình C link bằng `gcc` được);
  `libopengl3ds_noglsl.a` là bản không có trình biên dịch GLSL (cho bản phát hành).

![test card](screenshots/testcard.png) ![glsl](screenshots/glsl.png)

## Mục lục
1. [Cài đặt và build](#cài-đặt-và-build)
2. [Dùng trong dự án của bạn](#dùng-trong-dự-án-của-bạn)
3. [GLSL](#glsl)
4. [Những gì đã có (theo từng mảng GL)](#những-gì-đã-có)
5. [Extension](#extension)
6. [Giới hạn còn lại](#giới-hạn-còn-lại)
7. [Ví dụ](#ví-dụ)
8. [Kiểm thử](#kiểm-thử)
9. [Hiệu năng và chi phí của các phần mô phỏng](#hiệu-năng-và-chi-phí-của-các-phần-mô-phỏng)
10. [Việc còn lại](#việc-còn-lại)

## Cài đặt và build

Yêu cầu: devkitPro với devkitARM, libctru, citro3d và các công cụ `picasso`, `3dsxtool`
(gói `3ds-dev`); một trình biên dịch C++17 cho máy host (g++ hoặc clang++) để build công cụ
`glsl2pica` và chạy unit test. Biến môi trường `DEVKITPRO` / `DEVKITARM` phải được đặt (shell msys2
của devkitPro đã đặt sẵn).

```sh
make             # build tools/bin/glsl2pica (host) rồi lib/libopengl3ds.a
make noglsl      # lib/libopengl3ds_noglsl.a: không có trình biên dịch GLSL lúc chạy
make examples    # build mọi examples/*/ thành .3dsx
make tests       # build + chạy unit test trên máy tính
make tools       # chỉ build tools/bin/glsl2pica
make clean
```

Unit test và `glsl2pica` dùng `HOSTCXX` (mặc định `g++`; trên máy có MSYS2 ở `E:\App\msys64` thì tự
dùng g++ của ucrt64). Xem `tests/Makefile`, `tools/glsl2pica/Makefile`.

## Dùng trong dự án của bạn

Thêm vào Makefile (mẫu ứng dụng 3DS của devkitPro):

```make
LIBS    := -lopengl3ds -lcitro3d -lctru -lm          # hoặc -lopengl3ds_noglsl
LIBDIRS := /đường/dẫn/Opengl3DS $(CTRULIB)            # chứa include/ và lib/
```

Hoặc dùng `examples/common.mk` (chỉ cần một dòng `include .../examples/common.mk` và thư mục
`source/` chứa `.c`, `.cpp`, `.v.pica`, `.vert` / `.frag` / `.glsl`). `GL3DS_LIB=opengl3ds_noglsl`
chọn bản không có trình biên dịch.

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

## GLSL

PICA200 có bộ xử lý vertex lập trình được nhưng **không có fragment shader**: tầng pixel là 6 tầng
texture combiner (TEV). Opengl3DS biên dịch:

- **vertex shader** GLSL → mã máy PICA (`.shbin` tương thích picasso), có tối ưu (gộp hằng, loại mã
  chết, CSE, cấp phát 16 thanh ghi tạm theo từng thành phần);
- **fragment shader** GLSL → một chương trình combiner (tối đa 6 tầng) nếu nó nằm trong tập con mô
  tả bên dưới; nếu không, báo lỗi kèm số dòng và lý do.

Một cặp vertex + fragment được biên dịch thành một **program container** (`.g3ps`): shbin + kế hoạch
TEV + bảng tên uniform / attribute (nên `glGetUniformLocation` / `glGetAttribLocation` vẫn làm việc
theo tên).

### Đường chính: biên dịch lúc build

```sh
tools/bin/glsl2pica -o wave.g3ps wave.vert wave.frag      # hoặc một file wave.glsl (#ifdef VERTEX / FRAGMENT)
tools/bin/glsl2pica --dump wave.vert wave.frag             # in mã PICA, hằng số, các tầng combiner
tools/bin/glsl2pica -b a_position=0 ...                    # gán vị trí attribute (như glBindAttribLocation)
```

Lỗi được báo dạng `file:dòng: error: ...` (đọc được bởi make / IDE). Với `examples/common.mk`, chỉ cần
đặt `wave.vert` + `wave.frag` (hoặc `wave.glsl`) trong `source/`: container được build và nhúng thành
`wave_g3ps.h`. Nạp lúc chạy, **không biên dịch gì trên máy**:

```c
GLuint sh[2] = {glCreateShader(GL_VERTEX_SHADER), glCreateShader(GL_FRAGMENT_SHADER)};
glShaderBinary(2, sh, GL_SHADER_BINARY_GLSL_PICA_3DS, wave_g3ps, wave_g3ps_size);
GLuint prog = glCreateProgram();
glAttachShader(prog, sh[0]); glAttachShader(prog, sh[1]);
glLinkProgram(prog);                                   /* hoặc: glProgramBinary(prog, GL_PROGRAM_BINARY_GLSL_PICA_3DS, ...) */
glUniform1i(glGetUniformLocation(prog, "u_tex0"), 0);  /* sampler -> texture unit GL */
```

**Shader dạng chuỗi nhưng đã nướng sẵn** (kiểu three.js, ví dụ ThreeDS): `glsl2pica --bake out.c
a.vert a.frag b.vert b.frag ...` sinh một file C chứa các container, chuỗi nguồn (`a_vert`, `a_frag`
trong `out.h`) và một constructor gọi `gl3dsRegisterBakedPrograms`. Sau đó `glShaderSource` +
`glCompileShader` + `glLinkProgram` với **đúng** các chuỗi đó sẽ nạp container (tra theo hash FNV-1a
của mã nguồn, `gl3dsGlslHash`) mà không chạy trình biên dịch — chạy được cả với
`libopengl3ds_noglsl.a`. Chuỗi chưa được nướng thì dùng trình biên dịch lúc chạy (nếu có link).
`gl3dsStats::glslBaked` / `glslCompiled` đếm hai đường.

### Biên dịch lúc chạy (tùy chọn)

`glShaderSource` / `glCompileShader` (`GL_COMPILE_STATUS`, `glGetShaderInfoLog`) / `glLinkProgram`
(`glGetProgramInfoLog`) hoạt động như GL ES 2.0, `glBindAttribLocation` được áp dụng khi link,
`glGetProgramBinary` trả container để lưu cache. Trình biên dịch chiếm khoảng **150 KB** mã ARM
(-Os, gồm cả phần thư viện C nó kéo theo); biên dịch + link một cặp shader nhỏ mất **~4,4 ms** trong
Citra. Bản `make noglsl` bỏ hẳn nó; `glCompileShader` khi đó chỉ chấp nhận mã nguồn đã nướng.

### Vertex shader: những gì được hỗ trợ

- Tiền xử lý: `#define` (cả macro có tham số), `#undef`, `#if/#ifdef/#ifndef/#elif/#else/#endif`,
  `defined`, `#version 100 / 300 es`, `#extension`, `#line`, `#error`, `#pragma`; macro `GL_ES`, `GL_3DS`.
- Kiểu: `float`, `vec2-4`, `int`/`ivec` (là float trên PICA), `bool`/`bvec`, `mat2-4`, mảng, struct
  (cả uniform struct và mảng struct: tên `light.color`, `lights[1].pos`), hằng `const`.
- `attribute` / `uniform` / `varying` (và `in` / `out` / `layout(location = n)` của ES 3.00);
  chuyển ngầm int → float như GLSL desktop.
- Toán tử, swizzle, constructor, `?:`, `&&`/`||`/`^^`, ma trận × vector / vector × ma trận / ma trận ×
  ma trận, `transpose`, `matrixCompMult`.
- Hàm dựng sẵn: `radians degrees sin cos tan asin acos atan pow exp exp2 log log2 sqrt inversesqrt
  abs sign floor ceil fract trunc round mod min max clamp mix step smoothstep length distance dot
  cross normalize faceforward reflect refract lessThan... equal notEqual any all not`
  (sin/cos bằng đa thức, sai số < 4e-6; asin/acos/atan xấp xỉ ~1e-4).
- Hàm người dùng (được inline, có `in` / `out` / `inout`), `return` sớm, `if/else`, vòng lặp `for /
  while / do` với biên hằng (được unroll; `break` / `continue` có điều kiện được xử lý bằng predication).
- Đánh chỉ số động vào **mảng uniform** (`bones[int(a_index.x)]`, bằng `mova` + địa chỉ tương đối).
- `gl_Position` viết trong **không gian clip của GL**: trình biên dịch tự thêm phép sửa clip PICA (một
  uniform ẩn `gl3ds_ClipFix` cập nhật theo framebuffer đang vẽ). **Không** dùng `gl3dsFixProjection`
  với GLSL (vẫn cần cho shader picasso).
- Varying được ánh xạ sang thanh ghi ra của PICA theo cách fragment shader dùng chúng (xem dưới).
  Không có fragment shader thì varying có tên chứa `color`/`col` → màu, các varying còn lại →
  texcoord0..2 theo thứ tự khai báo.
- Giới hạn PICA được báo lỗi rõ: 512 lệnh, 16 thanh ghi tạm, 96 thanh ghi uniform (gồm hằng số),
  16 attribute, 7 thanh ghi ra. Thuộc tính ubyte đến shader dạng 0..255 (PICA không chuẩn hóa).
- Không hỗ trợ: texture trong vertex shader, vòng lặp có biên chỉ biết lúc chạy, mảng cục bộ đánh
  chỉ số động lớn (được làm bằng chuỗi select — chậm), đệ quy (GLSL cấm sẵn).

### Fragment shader: tập con hạ xuống combiner

Shader được thực thi tượng trưng: mỗi thành phần thành một biểu thức trên các **nguồn** của
combiner — `texture2D` trên tối đa 3 sampler (unit PICA 0..2; `textureCube` / `shadow2D` trên unit 0),
màu varying (màu đỉnh nội suy), màu fragment lighting (extension `GL_3DS_fragment_lighting`), hằng số
và uniform. Các phép được phép: `+ - *`, `mix`, `dot` (DOT3, kể cả `dot(t*2.0-1.0, ...)` cho normal
map và `dot(c.rgb, vec3(...))`), nhân với hằng 2 / 4 (scale của tầng), `1.0 - x`, `clamp(x, 0.0, 1.0)`,
`min(x, 1.0)` / `max(x, 0.0)`, `abs`. Mọi biểu thức **chỉ phụ thuộc uniform** (kể cả `pow`, `sin`,
chia...) được tính trên CPU mỗi khi uniform đổi và nạp vào hằng của tầng. `if` theo uniform (bool) →
nội suy với hệ số 0/1. `if (x < k) discard;` (mọi phép so sánh, k là hằng hoặc uniform) → **alpha
test** (x phải là alpha của kết quả, hoặc alpha kết quả là 1.0). Kết quả: `gl_FragColor`,
`gl_FragData[0]` hoặc một biến `out vec4` (ES 3.00). Mọi giá trị trung gian bị kẹp về 0..1 (8 bit)
như phần cứng.

Ví dụ được chấp nhận:

```glsl
uniform sampler2D a, b; uniform float t; varying vec2 v_uv, v_uv2; varying vec4 v_color;
void main() { gl_FragColor = mix(texture2D(a, v_uv), texture2D(b, v_uv2), t) * v_color; }

void main() { vec4 c = texture2D(tex, v_uv); if (c.a < u_cut) discard; gl_FragColor = c; }

void main() { vec3 n = texture2D(nmap, v_uv).rgb * 2.0 - 1.0;          // normal map: DOT3
              float d = dot(n, v_light.rgb * 2.0 - 1.0); gl_FragColor = vec4(vec3(d), 1.0); }
```

Bị từ chối (kèm thông báo):

```glsl
gl_FragColor = vec4(v.x / v.y);            // chia cho giá trị theo từng pixel
if (c.r > 0.5) gl_FragColor = a; else ...; // rẽ nhánh theo từng pixel
gl_FragColor = c.bgra;                     // swizzle tùy ý các kênh màu
texture2D(t, v_uv * v_uv);                 // tính toán toạ độ theo từng pixel
gl_FragCoord, floor(c.r), pow(c.r, 2.0)    // không có trên combiner
```

Varying dùng làm **giá trị** được dồn vào 4 kênh của màu đỉnh (một vec4, hoặc vec3 + float...); dùng
làm **toạ độ texture** thì đi vào texcoord của unit tương ứng. Tối đa 6 tầng; mỗi tầng một hằng số
(hằng thứ hai dùng màu ban đầu của combiner buffer).

## Những gì đã có

Mọi mục dưới đây đều được kiểm tra trên giả lập Citra (ảnh trong `screenshots/`) và/hoặc bằng unit
test; xem phần [Ví dụ](#ví-dụ). Shadow map chỉ kiểm tra được bằng renderer phần mềm của Citra bản Qt (`citra-qt.exe`, `graphics_api = 0` trong `user/config/qt-config.ini` của bản portable có đủ DLL Qt).

**Context, framebuffer, trạng thái raster**
- `glViewport`, `glScissor`, `glDepthRange`, `glClear` (color/depth/stencil/accum, tôn trọng scissor và
  write mask: dùng GX memory fill khi có thể, nếu không thì vẽ một quad), `glClearColor/Depth/Stencil/Accum`.
- Depth test / func / mask, cull face + front face, blending (mọi blend factor GL, `glBlendFuncSeparate`,
  `glBlendEquation(Separate)` với ADD / SUBTRACT / REVERSE_SUBTRACT / MIN / MAX, `glBlendColor`),
  logic op, alpha test, color mask, stencil (func, mask, 8 phép gồm INCR_WRAP/DECR_WRAP, và
  `glStencilFuncSeparate` / `OpSeparate` / `MaskSeparate`), polygon offset (cả hệ số độ dốc), `glGetError`,
  `glGetString`, `glEnable/Disable/IsEnabled`, `glGet*`, `glHint`, `glPixelStorei`, `glFlush`, `glFinish`.
- **Điểm và đường thẳng**: `GL_POINTS` (`glPointSize`, `glPointParameter`, `GL_POINT_SPRITE` +
  `GL_COORD_REPLACE`), `GL_LINES / LINE_STRIP / LINE_LOOP` (`glLineWidth`, `glLineStipple`),
  `glPolygonMode(GL_LINE / GL_POINT)` cho mặt trước / sau, **flat shading** (`GL_FLAT`, màu + pháp tuyến
  của đỉnh quyết định), polygon offset có thành phần độ dốc.
- **Clip plane**: `glClipPlane(f)` + `GL_CLIP_PLANE0..5` (mặt phẳng bật đầu tiên dùng clip plane
  phần cứng của PICA).
- `glReadPixels` (RGBA / RGB / 16 bit / luminance / alpha, `GL_DEPTH_COMPONENT`), `glCopyTexImage2D`,
  `glCopyTexSubImage2D`.
- **Accumulation buffer**: `glAccum` (ACCUM / LOAD / RETURN / MULT / ADD), 16 bit mỗi kênh.
- **Display list**: `glGenLists`, `glNewList` (COMPILE / COMPILE_AND_EXECUTE), `glEndList`,
  `glCallList(s)`, `glListBase`, `glDeleteLists`, `glIsList`; `glDrawArrays/Elements` trong list ghi lại
  dữ liệu đỉnh lúc biên dịch (như GL).
- **W-buffer tự động**: phép chiếu phối cảnh dùng W-buffer; nếu một frame trộn W-buffer và Z-buffer
  (trực giao, shader) có depth test thì các frame sau dùng Z-buffer cho mọi lệnh vẽ.

**Ma trận**: `glMatrixMode`, stack modelview 32 / projection 4 / texture 4 (mỗi unit), `glLoadIdentity`,
`glLoad/MultMatrix(f/d)`, `glLoad/MultTransposeMatrixf`, `glPush/PopMatrix`, `glTranslate/Rotate/Scale`,
`glOrtho(f)`, `glFrustum(f)`. Texture matrix 4×4 được áp dụng trong vertex shader.

**Vertex array và buffer object**
- `glVertexPointer` / `glColorPointer` / `glNormalPointer` / `glTexCoordPointer`,
  `glClientActiveTexture`, `glEnable/DisableClientState`, `glDrawArrays`, `glDrawElements` (chỉ số
  u8 / u16, và u32 theo `GL_OES_element_index_uint`), `glDrawRangeElements`.
- Primitive: mọi kiểu GL (điểm / đường được mở rộng thành tam giác, `GL_QUADS` / `QUAD_STRIP` /
  `POLYGON` thành tam giác).
- VBO/IBO: `glGenBuffers`, `glBindBuffer`, `glBufferData` (orphaning), `glBufferSubData`
  (copy-on-write nếu GPU còn đọc), `glMapBuffer/glUnmapBuffer`, `glMapBufferRange` /
  `glFlushMappedBufferRange` (GL ES 3.0, xem `GL_EXT_map_buffer_range`), `glGetBufferParameteriv`.
- Mảng phía client được copy (chỉ khoảng đỉnh cần dùng) vào một ring trong linear memory.

**Immediate mode**: `glBegin/glEnd` (mọi primitive), `glVertex*`, `glColor*`, `glNormal*`,
`glTexCoord*` (r giữ lại cho cube map), `glMultiTexCoord*`, `glRectf`. Các khối liên tiếp không đổi trạng
thái được **gộp thành một lệnh vẽ**.

**Texture**
- `glGenTextures`, `glBindTexture` (`GL_TEXTURE_2D`, `GL_TEXTURE_1D`, `GL_TEXTURE_CUBE_MAP`),
  `glDeleteTextures`, `glActiveTexture` (3 unit), `glTexImage1D/2D`, `glTexSubImage1D/2D` (kể cả texture
  đang là render target), `glTexParameter*` (filter, wrap, border color, LOD bias, max level,
  `GL_TEXTURE_MIN_LOD/MAX_LOD`, `GL_GENERATE_MIPMAP`, compare mode), `glGenerateMipmap` (kể cả
  texture của FBO).
- **Cube map** (unit 0, đúng hướng các mặt của GL), **texture 1D** (lưu N×8), **kích thước không phải
  lũy thừa 2** (được resample bilinear lên lũy thừa 2; > 1024 thu xuống 1024), ảnh nhỏ hơn 8×8 được
  nhân bản lên 8×8.
- Định dạng: RGBA / RGB / LUMINANCE_ALPHA / LUMINANCE / ALPHA với `GL_UNSIGNED_BYTE`,
  `_5_6_5`, `_4_4_4_4`, `_5_5_5_1`; internal format có kích thước được chuyển đổi khi tải. Dữ liệu được
  tile theo Morton 8×8 trên CPU. `glCompressedTexImage2D`: ETC1 chuẩn và các định dạng gốc của PICA.
- **Depth texture / shadow map**: `GL_DEPTH_COMPONENT` gắn vào `GL_DEPTH_ATTACHMENT` của một FBO không
  có color attachment → pass shadow của PICA; lấy mẫu bằng `GL_TEXTURE_COMPARE_MODE` (pipeline cố định)
  hoặc `sampler2DShadow` / `shadow2D` (GLSL). Đèn spot: `GL_TEXTURE_SHADOW_PERSPECTIVE_3DS` (PICA chia s, t
  cho texcoord0w theo từng pixel) — pass shadow của một phép chiếu phối cảnh tự lưu độ sâu tuyến tính
  w / zFar; `GL_TEXTURE_SHADOW_BIAS_3DS` trừ vào độ sâu so sánh.
- **Bump / normal map và bóng trong fragment lighting** (`GL_3DS_lighting_maps`): `glLightingBumpMap3DS`
  (normal map hoặc tangent map trên unit 0..2; khung tiếp tuyến lấy từ quaternion pháp tuyến của vertex
  shader — shader cố định chỉ quay +Z theo pháp tuyến, nên normal map tiếp tuyến cần shader riêng xuất
  quaternion đầy đủ, xem ThreeDS), `glLightingShadow3DS` + `glLightShadow3DS` (đèn được làm tối theo
  shadow map của unit 0, ambient giữ nguyên). Đã kiểm tra bump mapping qua ví dụ `normal_map` của
  ThreeDS; phần bóng đã kiểm tra bằng renderer phần mềm của Citra (ví dụ `shadow`).
- Với `GL_TEXTURE_COMBINERS_3DS` / program, unit 0 lấy cube map khi `GL_TEXTURE_CUBE_MAP` đang bật.
- **Texgen**: `glTexGen*` (`GL_OBJECT_LINEAR`, `GL_EYE_LINEAR`, `GL_SPHERE_MAP`, `GL_REFLECTION_MAP`,
  `GL_NORMAL_MAP`), `GL_TEXTURE_GEN_S/T/R/Q`, `glTexGeniOES` + `GL_TEXTURE_GEN_STR_OES`.

**Texture environment**: `glTexEnv` với REPLACE / MODULATE / DECAL / BLEND / ADD (theo định dạng gốc)
và `GL_COMBINE` đầy đủ, đa texture tới 3 unit (+ texture thủ tục).

**Chiếu sáng** — **fragment lighting của PICA** (theo từng pixel): `glLight*` (8 đèn: directional /
point / spot, suy giảm qua LUT khoảng cách tới 65536 đơn vị, spot qua LUT), `glMaterial*` (cả
`GL_BACK` riêng với chiếu sáng hai mặt — vẽ hai lượt), `glLightModel` (ambient, two-side,
**`GL_LIGHT_MODEL_LOCAL_VIEWER`** — mặc định người nhìn ở vô cực như GL, **`GL_SEPARATE_SPECULAR_COLOR`**),
`GL_COLOR_MATERIAL` mọi chế độ (DIFFUSE / AMBIENT chính xác: phần ambient qua hằng của combiner),
**màu đèn / vật liệu > 1** (chia cho 2 / 4 rồi nhân lại ở tầng combiner).

**Sương mù**: `glFog` LINEAR / EXP / EXP2 → bảng fog của PICA, khớp phương trình GL theo khoảng cách mắt.

**Đường lập trình được** (GL ES 2.0): shader GLSL (xem [GLSL](#glsl)) hoặc nhị phân picasso
(`glShaderBinary(GL_SHADER_BINARY_PICA_3DS)`, cả geometry shader), `glCreateProgram`, `glLinkProgram`,
`glProgramBinary` / `glGetProgramBinary`, `glUseProgram`, `glGetProgramiv/InfoLog`, `glGetUniformLocation`,
`glUniform*`, `glUniformMatrix*`, `glGetAttribLocation`, `glBindAttribLocation`, `glVertexAttrib*`.

**Framebuffer object**: color attachment là texture (RGBA8 / RGB8 / RGB565 / RGBA5551 / RGBA4, nội dung
cũ được giữ khi gắn) hoặc **renderbuffer màu**; renderbuffer depth / depth-stencil; depth texture
(shadow map); `glCheckFramebufferStatus`.

**Nền tảng (`gl3ds.h`)**: `gl3dsInit/InitEx/Exit`, `gl3dsSwapBuffers`, `gl3dsSelectScreen`,
`gl3dsSelectEye`, `gl3dsGet3DSlider`, `gl3dsStereoFrustumf`, `gl3dsDepthMode`,
`gl3dsClipFixMatrix` / `gl3dsFixProjection` (shader picasso), `gl3dsShaderEntry`,
`gl3dsProgramGeometryStride`, `gl3dsRegisterBakedPrograms` / `gl3dsGlslHash`, `gl3dsGetStats` (`waitMs` = thời gian CPU
phải chờ trong frame trước: lúc bắt đầu frame — frame trước + VBlank — và các lần flush giữa frame;
thời gian CPU thật của một frame = thời gian giữa hai lần swap − `waitMs`).

**Đo thời gian GPU trên máy thật** (`gl3dsGpuProfile`, `gl3dsGpuMarker`, `gl3dsGetGpuFrame`,
`gl3dsGpuEventCounts`): khi bật, mỗi mục trong hàng đợi GX của citro3d (command list, memory fill, texture copy,
display transfer ra màn hình) được tính giờ bằng ngắt báo xong của nó (callback GSP cho PSC0 / PSC1 / P3D / PPF / DMA —
đừng dùng các callback đó cùng lúc). `gl3dsGpuMarker("shadow maps")` đặt tên cho phần việc GPU gửi từ đó trở đi (trả
về tên trước để thư viện khôi phục lại); `gl3dsGetGpuFrame` trả về bản ghi của frame mới nhất đã chạy xong trên GPU
(tổng GPU ms, phần display transfer, số lần chạy hàng đợi, ms theo từng tên). Command list được đo bằng một lệnh fill
256 byte VRAM xếp ngay sau nó (một buffer, PSC0): không đếm được ngắt P3D theo list (Citra phát 5 ngắt cho 3 list).
Chi phí khi bật: thêm một command list + một fill nhỏ cho mỗi marker, và chờ ngắn trên CPU cho ngắt cuối của mỗi lần
chạy (tính vào `waitMs`). Tắt (mặc định) thì marker trả về ngay. Citra hoàn thành việc GPU tức thì: chỉ số trên máy
thật mới có ý nghĩa. ThreeDS đặt sẵn marker "shadow maps" và "planar shadows".

## Extension

| Extension | Nội dung |
|---|---|
| `GL_3DS_glsl` | `GL_SHADER_BINARY_GLSL_PICA_3DS` (glShaderBinary), `GL_PROGRAM_BINARY_GLSL_PICA_3DS` (glProgramBinary / glGetProgramBinary): program container của `glsl2pica`; `gl3dsRegisterBakedPrograms`. |
| `GL_3DS_fragment_lighting` (GLSL) | `#extension GL_3DS_fragment_lighting : enable`: vertex shader ghi `gl3ds_EyeNormal` / `gl3ds_EyePosition` (vec3 không gian mắt), fragment shader đọc `gl3ds_FragmentPrimaryColor` / `gl3ds_FragmentSecondaryColor` (kết quả fragment lighting theo trạng thái `glLight*` / `glMaterial*`). Normal map: vertex shader ghi `gl3ds_EyeQuaternion` (vec4: quaternion của khung tiếp tuyến trong không gian mắt, thay cho quaternion chỉ từ pháp tuyến), fragment shader ghi `gl3ds_Normal` (vec3) = các kênh r, g (b tùy ý) của MỘT lần đọc texture 2D, dạng `t.xyz * 2.0 - 1.0` (scale x / y cho phép, bị bỏ qua) → program bật bump mode `GL_NORMAL_MAP` của fragment lighting với unit đó (b không đọc từ map = reconstructZ); hằng (0, 0, 1) bị bỏ qua; `normalize` / swizzle khác / giá trị không đến từ texture = lỗi. |
| `GL_3DS_shader_binary` | `GL_SHADER_BINARY_PICA_3DS`: shader picasso; `gl3dsShaderEntry`; `GL_GEOMETRY_SHADER`. |
| `GL_3DS_texture_combiners` | `glCombiner*3DS`: điều khiển trực tiếp 6 tầng TEV (khi có program picasso, hoặc `glEnable(GL_TEXTURE_COMBINERS_3DS)`). Nguồn thêm: `GL_FRAGMENT_PRIMARY_COLOR_3DS`, `GL_FRAGMENT_SECONDARY_COLOR_3DS`, `GL_PREVIOUS_BUFFER_3DS`, `GL_TEXTURE3` (texture thủ tục); hàm `GL_MULTIPLY_ADD_3DS`, `GL_ADD_MULTIPLY_3DS`; operand `GL_SRC_R/G/B_3DS`. |
| `GL_3DS_procedural_texture` | Unit 3 (texture thủ tục, không tốn bộ nhớ): `glEnable(GL_PROCEDURAL_TEXTURE_3DS)`, `glProcTexParameteri3DS` (bộ toạ độ, clamp / pulse / mirrored repeat, hàm U, V, U+V, √(U²+V²), min, max..., shift, filter), `glProcTexNoise3DS`, `glProcTexLut3DS` (bảng noise / RGB / alpha, 129 giá trị), `glProcTexColorTable3DS` (tối đa 256 màu). |
| `GL_3DS_compressed_texture_native` | ETC1 / ETC1A4 và các định dạng không nén ở bố cục tile của PICA (`glCompressedTexImage2D`). |
| `GL_3DS_lighting_luts` | `glLightLut3DS` (bảng spot / suy giảm tùy ý), `glMaterialLut3DS` (bảng specular tùy ý, toon). |
| `GL_3DS_lighting_maps` | `glLightingBumpMap3DS(GL_NORMAL_MAP / GL_TANGENT_MAP_3DS / GL_NONE, unit, reconstructZ)`: bump mapping của fragment lighting; `glLightingShadow3DS(flags, unit)` + `glLightShadow3DS(light, on)`: bóng làm tối đèn (primary / secondary / alpha / invert); tham số texture `GL_TEXTURE_SHADOW_PERSPECTIVE_3DS`, `GL_TEXTURE_SHADOW_BIAS_3DS`. Unit bump / bóng được lấy mẫu kể cả khi không tầng combiner nào nêu tên (chỉ với combiner / program). |
| `GL_EXT_map_buffer_range` (+ bit `GL_MAP_PERSISTENT_BIT_EXT`) | `glMapBufferRange` như GL ES 3.0: `GL_MAP_INVALIDATE_BUFFER_BIT` = cấp vùng nhớ mới nếu GPU còn đọc (orphaning, không copy), `GL_MAP_UNSYNCHRONIZED_BIT` = không copy-on-write (ứng dụng tự bảo đảm không ghi đè dữ liệu lệnh vẽ còn dùng — buffer streaming), mặc định = copy-on-write như `glBufferSubData`; `GL_MAP_PERSISTENT_BIT_EXT` cho phép vẽ khi buffer còn đang map. `glFlushMappedBufferRange` không cần làm gì (data cache được flush khi gửi frame). Dùng bởi TwoDS để ghi đỉnh thẳng vào VBO. |
| `GL_OES_compressed_ETC1_RGB8_texture`, `GL_OES_element_index_uint`, `GL_OES_mapbuffer`, `GL_OES_texture_cube_map`, `GL_ARB_framebuffer_object` (một phần), `GL_ARB_depth_texture` / `GL_ARB_shadow` (unit 0) | như tên. |
| Khác | ARB_multitexture, ARB_vertex_buffer_object, ARB_texture_env_combine / add / dot3 / crossbar, texture_mirrored_repeat, texture_border_clamp, EXT_blend_color / minmax / subtract / func_separate, EXT_stencil_wrap, EXT_stencil_two_side (dạng GL 2.0), SGIS_generate_mipmap, ARB_point_sprite. |

### Shader picasso: lưu ý
- Shader PICA viết tay ghi trực tiếp **không gian clip của PICA**: dựng ma trận chiếu GL rồi gọi
  `gl3dsFixProjection(m)` trước khi `glUniformMatrix4fv` (GLSL tự làm việc này).
- PICA **không chuẩn hóa** thuộc tính byte/short: màu ubyte đến shader dạng 0..255.
- Toạ độ texture theo quy ước GL (t = 0 là hàng ảnh đầu tiên khi tải).

## Ghi chú: khởi tạo lại, pháp tuyến GLSL

- `gl3dsExit` rồi `gl3dsInitEx` trong cùng ứng dụng (đổi giữa TwoDS và ThreeDS) bắt đầu từ một context mới hoàn toàn;
  object GL của context cũ bị bỏ (hãy xóa chúng trước khi `gl3dsExit`).
- `gl3ds_EyeNormal` trong GLSL được xuất đúng dạng quaternion pháp tuyến của PICA (trước đây bị xuất như vector nhìn:
  mặt hướng lên bị tối trong shader GLSL có fragment lighting và material có env map). Test `glsl_eye_normal_quaternion`.
- Normal map trong GLSL (`gl3ds_EyeQuaternion` + `gl3ds_Normal`, test `glsl_normal_map`): trình biên dịch tự nhận ra unit
  của normal map và ghi vào program (`CtrFs::bump`, cờ `FS_BUMP`); runtime dùng nó thay cho trạng thái `glLightingBumpMap3DS`
  khi vẽ với program đó.
- Sửa 2026-12: khi một fragment shader đọc nhiều texture, việc đổi số unit sampler → bảng uniform có thể dời một unit hai lần
  (hai unit cùng đọc một texture).

## Giới hạn còn lại

Những thứ phần cứng không có và không mô phỏng được:
- **Fragment shader tùy ý**: chỉ tập con hạ xuống được 6 tầng combiner (không chia, không rẽ nhánh,
  không tính toạ độ texture theo pixel, không `gl_FragCoord`...).
- **Texture 3D thật**; tối đa 3 unit texture lấy mẫu + 1 unit thủ tục (`GL_MAX_TEXTURE_UNITS` = 3; không
  có mô phỏng nhiều lượt cho unit thứ 4 trở đi — dùng combiner hoặc tự vẽ nhiều lượt).
- **Độ chính xác**: vertex shader float24, combiner 8 bit (mọi giá trị trung gian kẹp 0..1), depth 24 bit.
- **Cube map, shadow map, chiếu phối cảnh của texture** chỉ trên unit 0. Shadow map: toạ độ (s, t) không
  chia cho q trừ khi bật `GL_TEXTURE_SHADOW_PERSPECTIVE_3DS` (khi đó chia cho texcoord0w = độ sâu tham
  chiếu, dùng độ sâu tuyến tính), chỉ phép so sánh `GL_LEQUAL`. Shadow map kiểm tra bằng renderer phần mềm của Citra bản Qt (`citra-qt.exe`, `graphics_api = 0` trong `user/config/qt-config.ini` của bản portable có đủ DLL Qt); renderer
  Vulkan của Citra chỉ mô phỏng chế độ shadow của PICA khi có `VK_EXT_fragment_shader_interlock` (máy thử không có:
  mọi thứ bị coi là trong bóng). Trước bản sửa 2026-12, lệnh clear của lượt shadow tính độ sâu 1.0 bằng float
  (`1.0f * 16777215.0f + 0.5f` = 16777216) nên shadow map luôn bị clear về độ sâu 0 — mọi thứ trong bóng, ở mọi nơi.
  Lượt shadow tắt depth test (FBO shadow không có depth buffer). Chưa chạy trên máy thật.
- **Một clip plane** phần cứng (các plane khác bị bỏ qua).
- Texture NPOT được resample (hơi mờ), `glTexSubImage` trên texture NPOT là gần đúng.
- `GL_COLOR_MATERIAL` DIFFUSE / AMBIENT: ambient của đèn điểm có suy giảm được tính không suy giảm.
- Màu đèn > 4 bị kẹp; specular tách riêng với màu > 1 không được nhân lại.
- Texgen + điểm / đường / flat shading / polygon offset độ dốc (đường mở rộng trên CPU, modelview =
  đơn vị): `GL_OBJECT_LINEAR` cho toạ độ không gian mắt.
- Kích thước renderbuffer được làm tròn lên bội số của 8.
- **Depth đảo ngược** và **W-buffer**: thư viện tự xử lý (`GL_LESS` → GREATER..., giá trị clear); khi
  cần độ sâu giống hệt Z-buffer GL, dùng `gl3dsDepthMode(GL3DS_DEPTH_Z)`.
- Trạng thái GPU chỉ thực thi khi frame được gửi: sửa buffer/texture giữa các lệnh vẽ vẫn đúng ngữ
  nghĩa nhờ copy-on-write (tốn bộ nhớ tạm tới khi GPU xong frame).
- Mọi kết quả là trên Citra; chưa kiểm tra trên máy 3DS thật.

## Ví dụ

Mỗi thư mục trong `examples/` build ra một `.3dsx`; ảnh chụp từ Citra nằm trong `screenshots/`.

| Ví dụ | Nội dung |
|---|---|
| `cube` | Khối lập phương có texture quay; toạ độ cửa sổ, viewport một phần, clear có scissor. |
| `lit_fog` | Fragment lighting: đèn hướng / điểm / spot, specular, color material; sương mù LINEAR và EXP2. |
| `immediate` | `glBegin/glEnd` gộp batch, blending, quad strip, alpha test, stencil, blend equation, logic op. |
| `vbo` | VBO xen kẽ + IBO 16 bit, `glBufferSubData` / `glMapBufferRange` (orphaning) mỗi frame, IBO 8 bit, 8 khối lập phương ghi vào một buffer streaming map persistent + unsynchronized (hai buffer luân phiên theo frame). |
| `rtt` | Render vào texture (FBO + depth renderbuffer). |
| `shader` | Vertex shader picasso, combiner; point sprite bằng geometry shader. |
| `stereo` | 3D lập thể với `gl3dsSelectEye` + `gl3dsStereoFrustumf`. |
| `testcard` | Mỗi ô một tính năng (định dạng, ETC1, texenv, đa texture, NPOT, depth, stencil...). |
| `stress` | Ring / command buffer nhỏ để buộc flush giữa frame; copy-on-write texture. |
| `glsl` | **GLSL**: vertex wave + chiếu sáng theo đỉnh, fragment mix 2 texture × màu (nướng lúc build); màn dưới: shader biên dịch lúc chạy với `discard` (alpha test), có đo thời gian. |
| `lines` | Điểm (kích thước, point sprite), đường (độ rộng, stipple, loop), `glPolygonMode`, flat shading, polygon offset độ dốc (decal không z-fighting). |
| `cubemap` | Cube map: 6 mặt nhìn thẳng (đúng hướng GL), env map bằng GLSL `textureCube`, toạ độ 3D trong pipeline cố định. |
| `texgen` | Sphere map, reflection map + cube map, object-linear / eye-linear, normal map. |
| `proctex` | Texture thủ tục: vân gỗ, đá hoa (noise), ô vuông đồng tâm, noise động qua combiner. |
| `fbcopy` | `glReadPixels` (kiểm tra 4 góc, kết quả trong log), `glCopyTexSubImage2D`, FBO giữ nội dung + `glTexSubImage2D` + `glGenerateMipmap`, renderbuffer màu + `glCopyTexImage2D`. |
| `lighting2` | Specular tách riêng, color material DIFFUSE chính xác, đèn cường độ 2.5, clip plane, vật liệu mặt sau, stencil hai mặt. |
| `legacy` | Display list (lồng nhau, `glDrawArrays` trong list), motion blur bằng accumulation buffer. |
| `shadow` | Shadow map bằng pipeline cố định (texgen + texture matrix) và GLSL `shadow2D` (đúng trên renderer phần mềm của Citra; Vulkan: mọi thứ trong bóng). |

## Kiểm thử

- `make tests`: unit test trên máy tính cho phần logic thuần — ma trận, tile Morton, định dạng texture,
  ETC1, `glTexEnv` → TEV, enum, LUT, quad → tam giác, viewport — và **trình biên dịch GLSL**: mã hóa lệnh
  so với output của picasso; 17 vertex shader chạy trên **trình thông dịch mã PICA** (giải mã từ file
  .shbin) và so với việc đánh giá trực tiếp GLSL trên số thực (20 bộ đầu vào ngẫu nhiên mỗi shader);
  14 cặp vertex + fragment chạy trọn đường (interpreter → mô phỏng các tầng combiner + alpha test) so với
  GLSL thuần (40 bộ đầu vào); các shader phải bị từ chối.
- Giả lập: `tools/shot.sh <ví-dụ> [giây]` chạy ví dụ trong một bản Citra **portable** (Vulkan) và lưu
  `screenshots/<ví-dụ>.png` + log `.png.err`. `tools/crop.ps1` phóng to một vùng ảnh.
- Những gì Citra không cho kiểm tra: thời gian GPU thật, chế độ gas của fog, shadow map (xem trên).

## Hiệu năng và chi phí của các phần mô phỏng

- Không cấp phát bộ nhớ trong lệnh vẽ thông thường; trạng thái chỉ được đẩy xuống khi thay đổi (dirty
  flags); VBO được GPU đọc trực tiếp; ring / command buffer đầy → flush giữa frame, không mất lệnh vẽ.
- GLSL: biên dịch một lần (lúc build, hoặc lúc `glCompileShader`/`glLinkProgram`); khi vẽ chỉ còn nạp
  uniform. Hằng số combiner phụ thuộc uniform được tính lại trên CPU chỉ khi uniform fragment thay đổi.
- **Điểm, đường, polygon mode, flat shading, polygon offset độ dốc**: mở rộng trên CPU (một phép biến đổi
  modelview mỗi đỉnh, đỉnh mở rộng đi qua ring). Chọn CPU thay cho geometry shader nội bộ vì đây là các
  tính năng ít đỉnh (debug, HUD, wireframe, decal), giữ nguyên một vertex shader cố định (không phải tải
  lại mã shader mỗi lần đổi) và cho kích thước pixel / stipple / offset theo tam giác chính xác.
- **Vật liệu mặt sau khác mặt trước** (chiếu sáng hai mặt) và **stencil hai mặt khác nhau**: vẽ **hai
  lượt** (mặt trước rồi mặt sau) — gấp đôi chi phí GPU của lệnh vẽ đó; không xảy ra khi đã bật cull face.
- **`glReadPixels`, `glCopyTex*`, `glAccum`, `glTexSubImage2D` trên texture render target,
  `glGenerateMipmap` của FBO**: đồng bộ với GPU (kết thúc phần đã ghi của frame, copy GX đồng bộ) —
  vài ms mỗi lần; không nên gọi mỗi lệnh vẽ.
- Display list: phát lại chuỗi lệnh đã ghi (chi phí tương đương immediate mode).
- Texgen: biến thể vertex shader thứ ba (khoảng 180 lệnh, viết bằng GLSL và nướng sẵn vào thư viện), chỉ
  dùng khi có `GL_TEXTURE_GEN_*` bật. (Trước bản sửa 2026-11: trình biên dịch GLSL xuất `gl3ds_EyeNormal`
  như một vị trí — quaternion pháp tuyến = −pháp tuyến — nên mọi lệnh vẽ có chiếu sáng + texgen, ví dụ
  env map / shadow lookup, và mọi shader GLSL dùng fragment lighting bị chiếu sáng sai phía.)
- Mỗi lệnh vẽ chỉ gọi lại `C3D_SetBufInfo` khi cấu hình vertex buffer khác lần trước (citro3d gửi lại cả
  bảng 12 buffer mỗi lần được set). Chi phí CPU của một lệnh vẽ trong Citra: khoảng 55–60 µs khi chỉ
  uniform thay đổi (khoảng 15 µs trong đó là `C3D_DrawElements` của citro3d), 85 µs với một vật liệu
  chiếu sáng đầy đủ — gộp lệnh vẽ (ThreeDS `InstancedMesh`) là cách giảm chính.

## Việc còn lại

- Kiểm tra trên máy 3DS thật (mọi kết quả hiện tại là trên Citra), đặc biệt shadow map (cả đèn spot với
  `GL_TEXTURE_SHADOW_PERSPECTIVE_3DS` và bóng trong fragment lighting).
- Ví dụ riêng cho `GL_3DS_lighting_maps` trong Opengl3DS (hiện được kiểm tra qua ThreeDS).
- Mô phỏng nhiều lượt cho hơn 3 unit texture; nhiều clip plane (cắt trên CPU).
- GLSL: vòng lặp phần cứng (`loop` của PICA) cho vòng lặp lớn, `if` bằng lệnh nhảy cho nhánh dài,
  hướng dẫn hiệu năng chi tiết; fragment lighting đầy đủ trong GLSL đã có nhưng chưa có ví dụ.
