#pragma once

#include <string>
#include <vector>

struct GlslVec4 {
    float x = 0, y = 0, z = 0, w = 1;
    int dims = 4; // 1=float, 2=vec2, 3=vec3, 4=vec4
    float& operator[](int i) { return i == 0 ? x : (i == 1 ? y : (i == 2 ? z : w)); }
    float operator[](int i) const { return i == 0 ? x : (i == 1 ? y : (i == 2 ? z : w)); }
};

struct GlslVarBinding {
    std::string name;
    GlslVec4 value;
};

// Real GLSL ES 1.00 / 3.00 expression evaluator for fragment shader bodies (supports +, -, *, /, vec2/3/4,
// swizzles .xyz/.rgb/.rg, dot, cross, normalize, length, mix, clamp, smoothstep, step, min, max, abs, pow,
// sin, cos, sqrt, fract, floor, reflect, local variable assignments, and gl_FragColor / out vec4).
bool xc_glsl_eval_fragment(
    const std::string& glslSource,
    const std::vector<GlslVarBinding>& inputs,
    GlslVec4& outFragColor);
