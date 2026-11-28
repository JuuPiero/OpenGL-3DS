// Compile-time checks: the host-testable constants in core/pica.h match libctru's GPU enums.
#pragma GCC diagnostic ignored "-Wenum-compare"
#include <3ds.h>
#include "core/pica.h"

using namespace gl3ds;

static_assert(pica::GREATER == GPU_GREATER && pica::GEQUAL == GPU_GEQUAL && pica::NOTEQUAL == GPU_NOTEQUAL, "test funcs");
static_assert(pica::BLEND_MAX == GPU_BLEND_MAX && pica::BLEND_REVERSE_SUBTRACT == GPU_BLEND_REVERSE_SUBTRACT, "blend eq");
static_assert(pica::BF_SRC_ALPHA_SATURATE == GPU_SRC_ALPHA_SATURATE && pica::BF_ONE_MINUS_CONSTANT_ALPHA == GPU_ONE_MINUS_CONSTANT_ALPHA, "blend factors");
static_assert(pica::ST_DECR_WRAP == GPU_STENCIL_DECR_WRAP && pica::ST_INVERT == GPU_STENCIL_INVERT, "stencil ops");
static_assert(pica::LO_OR_INVERTED == GPU_LOGICOP_OR_INVERTED && pica::LO_EQUIV == GPU_LOGICOP_EQUIV, "logic ops");
static_assert(pica::WRAP_MIRRORED_REPEAT == GPU_MIRRORED_REPEAT && pica::WRAP_CLAMP_TO_BORDER == GPU_CLAMP_TO_BORDER, "wrap");
static_assert(pica::TF_ETC1A4 == GPU_ETC1A4 && pica::TF_LA4 == GPU_LA4 && pica::TF_RGBA4 == GPU_RGBA4, "tex formats");
static_assert(pica::SRC_PREVIOUS_BUFFER == GPU_PREVIOUS_BUFFER && pica::SRC_FRAGMENT_SECONDARY == GPU_FRAGMENT_SECONDARY_COLOR, "tev sources");
static_assert(pica::OPC_ONE_MINUS_SRC_B == GPU_TEVOP_RGB_ONE_MINUS_SRC_B && pica::OPA_ONE_MINUS_SRC_B == GPU_TEVOP_A_ONE_MINUS_SRC_B, "tev operands");
static_assert(pica::FN_ADD_MULTIPLY == GPU_ADD_MULTIPLY && pica::FN_DOT3_RGBA == GPU_DOT3_RGBA, "tev funcs");
static_assert(pica::SCALE_4 == GPU_TEVSCALE_4, "tev scale");
static_assert(pica::ATTR_FLOAT == GPU_FLOAT && pica::ATTR_SHORT == GPU_SHORT, "attribute formats");
static_assert(pica::PRIM_TRIANGLE_FAN == GPU_TRIANGLE_FAN, "primitives");
