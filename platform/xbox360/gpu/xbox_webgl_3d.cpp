#include "config.h"
#include "xbox_webgl_3d.h"
#include "xbox_d3d9_webgl.h"
#include "xbox_glsl_vm.h"

#include <JavaScriptCore/JSContextRef.h>
#include <JavaScriptCore/JSObjectRef.h>
#include <JavaScriptCore/JSStringRef.h>
#include <JavaScriptCore/JSTypedArray.h>
#include <JavaScriptCore/JSValueRef.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {

struct Vec4 {
    float x = 0, y = 0, z = 0, w = 1;
    float& operator[](int i) { return i == 0 ? x : (i == 1 ? y : (i == 2 ? z : w)); }
    float operator[](int i) const { return i == 0 ? x : (i == 1 ? y : (i == 2 ? z : w)); }
};

struct Mat4 {
    float m[16] = {
        1,0,0,0,
        0,1,0,0,
        0,0,1,0,
        0,0,0,1
    };
};

static Vec4 mulMat4Vec4(const Mat4& a, const Vec4& v)
{
    // Column-major OpenGL matrix multiplication
    Vec4 r;
    r.x = a.m[0]*v.x + a.m[4]*v.y + a.m[8]*v.z  + a.m[12]*v.w;
    r.y = a.m[1]*v.x + a.m[5]*v.y + a.m[9]*v.z  + a.m[13]*v.w;
    r.z = a.m[2]*v.x + a.m[6]*v.y + a.m[10]*v.z + a.m[14]*v.w;
    r.w = a.m[3]*v.x + a.m[7]*v.y + a.m[11]*v.z + a.m[15]*v.w;
    return r;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

struct GLBuffer {
    std::vector<uint8_t> data;
};

struct GLTexture {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba; // RGBA8
    int minFilter = 0x2600;    // GL_NEAREST
    int magFilter = 0x2600;
    int wrapS = 0x2901;        // GL_REPEAT
    int wrapT = 0x2901;
};

struct GLUniformVal {
    int type = 0; // 1=float, 2=vec2, 3=vec3, 4=vec4, 16=mat4, 100=int/sampler
    float f[16] = { 0 };
    int i[4] = { 0 };
};

struct GLShader {
    int type = 0; // 0x8B31=VERTEX, 0x8B30=FRAGMENT
    std::string source;
    bool compiled = false;
    std::string infoLog;
    // Parsed declarations
    std::vector<std::string> attributes;
    std::vector<std::string> uniforms;
    std::vector<std::string> varyings;
    // Detected standard shader roles from GLSL AST/expressions
    std::string posAttr;
    std::string colorAttr;
    std::string uvAttr;
    std::string normalAttr;
    std::string mvpUniform;
    std::string modelUniform;
    std::string colorUniform;
    std::string samplerUniform;
    std::string lightDirUniform;
    std::string colorVarying;
    std::string uvVarying;
    std::string normalVarying;
    bool usesTexture = false;
    bool usesLighting = false;
    bool usesGlslVm = false;
    bool sm3Compiled = false;
    Vec4 constFragColor = { 1, 1, 1, 1 };
    bool hasConstFragColor = false;
};

struct GLProgram {
    uint32_t vsId = 0;
    uint32_t fsId = 0;
    bool linked = false;
    std::map<std::string, int> attribLocations;
    std::map<std::string, int> uniformLocations;
    std::vector<std::string> uniformNames;
    std::map<int, GLUniformVal> uniformValues;
};

struct GLAttribState {
    bool enabled = false;
    uint32_t bufferId = 0;
    int size = 4;
    int type = 0x1406; // GL_FLOAT
    bool normalized = false;
    int stride = 0;
    int offset = 0;
};

struct GLContext3D {
    int width = 300;
    int height = 150;
    int vpX = 0, vpY = 0, vpW = 300, vpH = 150;
    std::vector<uint8_t> colorBuf; // RGBA8 (top-down for Canvas2D ImageData)
    std::vector<float> depthBuf;
    float clearR = 0, clearG = 0, clearB = 0, clearA = 0;
    float clearDepthVal = 1.0f;
    bool depthTest = false;
    bool depthMask = true;
    int depthFunc = 0x0201; // GL_LESS
    bool cullFace = false;
    int cullMode = 0x0405;  // GL_BACK
    int frontFace = 0x0901; // GL_CCW
    bool blend = false;
    int blendSrcRGB = 1, blendDstRGB = 0;
    bool scissorTest = false;
    int scX = 0, scY = 0, scW = 300, scH = 150;

    uint32_t nextId = 1;
    std::map<uint32_t, GLBuffer> buffers;
    std::map<uint32_t, GLTexture> textures;
    std::map<uint32_t, GLShader> shaders;
    std::map<uint32_t, GLProgram> programs;

    uint32_t boundArrayBuf = 0;
    uint32_t boundElemBuf = 0;
    int activeTexUnit = 0;
    uint32_t boundTex2D[8] = { 0 };
    uint32_t currentProgram = 0;
    GLAttribState attribs[16];

    void resize(int w, int h)
    {
        if (w < 1) w = 1;
        if (h < 1) h = 1;
        if (w > 2048) w = 2048;
        if (h > 2048) h = 2048;
        width = w; height = h;
        vpX = 0; vpY = 0; vpW = w; vpH = h;
        scX = 0; scY = 0; scW = w; scH = h;
        colorBuf.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 0);
        depthBuf.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 1.0f);
    }

    void clear(int mask)
    {
        if (mask & 0x4000) { // COLOR_BUFFER_BIT
            uint8_t r = static_cast<uint8_t>(clampf(clearR, 0, 1) * 255.0f + 0.5f);
            uint8_t g = static_cast<uint8_t>(clampf(clearG, 0, 1) * 255.0f + 0.5f);
            uint8_t b = static_cast<uint8_t>(clampf(clearB, 0, 1) * 255.0f + 0.5f);
            uint8_t a = static_cast<uint8_t>(clampf(clearA, 0, 1) * 255.0f + 0.5f);
            for (size_t i = 0; i + 3 < colorBuf.size(); i += 4) {
                colorBuf[i + 0] = r; colorBuf[i + 1] = g; colorBuf[i + 2] = b; colorBuf[i + 3] = a;
            }
        }
        if (mask & 0x0100) { // DEPTH_BUFFER_BIT
            std::fill(depthBuf.begin(), depthBuf.end(), clearDepthVal);
        }
    }
};

static uint32_t g_nextGlCtxId = 1;
static std::map<uint32_t, std::unique_ptr<GLContext3D>>* g_glContexts = nullptr;

static std::map<uint32_t, std::unique_ptr<GLContext3D>>& glContexts()
{
    if (!g_glContexts) g_glContexts = new std::map<uint32_t, std::unique_ptr<GLContext3D>>();
    return *g_glContexts;
}

static void parseGlslShader(GLShader& sh)
{
    sh.attributes.clear();
    sh.uniforms.clear();
    sh.varyings.clear();
    sh.posAttr.clear(); sh.colorAttr.clear(); sh.uvAttr.clear(); sh.normalAttr.clear();
    sh.mvpUniform.clear(); sh.modelUniform.clear(); sh.colorUniform.clear();
    sh.samplerUniform.clear(); sh.lightDirUniform.clear();
    sh.colorVarying.clear(); sh.uvVarying.clear(); sh.normalVarying.clear();
    sh.usesTexture = (sh.source.find("texture2D") != std::string::npos || sh.source.find("texture(") != std::string::npos);
    sh.usesLighting = (sh.source.find("dot(") != std::string::npos);
    sh.usesGlslVm = false;
    sh.sm3Compiled = false;
    sh.hasConstFragColor = false;

    // Parse attribute/in, uniform, varying/out declarations line by line
    size_t pos = 0;
    while (pos < sh.source.size()) {
        size_t end = sh.source.find(';', pos);
        if (end == std::string::npos) break;
        std::string stmt = sh.source.substr(pos, end - pos);
        pos = end + 1;
        // Strip comments & newlines
        for (char& c : stmt) if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        // Tokenize
        std::vector<std::string> toks;
        size_t i = 0;
        while (i < stmt.size()) {
            while (i < stmt.size() && stmt[i] == ' ') ++i;
            size_t st = i;
            while (i < stmt.size() && stmt[i] != ' ' && stmt[i] != ',' && stmt[i] != '(' && stmt[i] != ')' && stmt[i] != '=') ++i;
            if (i > st) toks.push_back(stmt.substr(st, i - st));
            else ++i;
        }
        if (toks.size() >= 3) {
            std::string qual, type, name;
            for (size_t t = 0; t + 2 < toks.size(); ++t) {
                if (toks[t] == "attribute" || toks[t] == "uniform" || toks[t] == "varying" ||
                    (toks[t] == "in" && sh.type == 0x8B31) || (toks[t] == "out" && sh.type == 0x8B31)) {
                    qual = toks[t];
                    // Skip precision qualifiers
                    size_t ti = t + 1;
                    while (ti < toks.size() && (toks[ti] == "highp" || toks[ti] == "mediump" || toks[ti] == "lowp")) ++ti;
                    if (ti + 1 < toks.size()) {
                        type = toks[ti];
                        name = toks[ti + 1];
                        // Strip array suffix
                        size_t br = name.find('[');
                        if (br != std::string::npos) name = name.substr(0, br);
                    }
                    break;
                }
            }
            if (!qual.empty() && !name.empty()) {
                std::string lname = name;
                for (char& c : lname) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
                if (qual == "attribute" || (qual == "in" && sh.type == 0x8B31)) {
                    sh.attributes.push_back(name);
                    if (sh.posAttr.empty() && (lname.find("pos") != std::string::npos || lname.find("vert") != std::string::npos || sh.attributes.size() == 1))
                        sh.posAttr = name;
                    else if (lname.find("col") != std::string::npos)
                        sh.colorAttr = name;
                    else if (lname.find("uv") != std::string::npos || lname.find("tex") != std::string::npos)
                        sh.uvAttr = name;
                    else if (lname.find("norm") != std::string::npos)
                        sh.normalAttr = name;
                } else if (qual == "uniform") {
                    sh.uniforms.push_back(name);
                    if (type == "mat4") {
                        if (sh.mvpUniform.empty() || lname.find("mvp") != std::string::npos || lname.find("proj") != std::string::npos)
                            sh.mvpUniform = name;
                        else if (sh.modelUniform.empty())
                            sh.modelUniform = name;
                    } else if (type == "sampler2D") {
                        sh.samplerUniform = name;
                    } else if (type == "vec4" || type == "vec3") {
                        if (lname.find("col") != std::string::npos) sh.colorUniform = name;
                        else if (lname.find("light") != std::string::npos || lname.find("dir") != std::string::npos) sh.lightDirUniform = name;
                        else if (sh.colorUniform.empty() && sh.type == 0x8B30) sh.colorUniform = name;
                    }
                } else if (qual == "varying" || qual == "out") {
                    sh.varyings.push_back(name);
                    if (lname.find("col") != std::string::npos) sh.colorVarying = name;
                    else if (lname.find("uv") != std::string::npos || lname.find("tex") != std::string::npos) sh.uvVarying = name;
                    else if (lname.find("norm") != std::string::npos) sh.normalVarying = name;
                }
            }
        }
    }

    // Parse literal gl_FragColor = vec4(r, g, b, a) if present
    size_t fc = sh.source.find("gl_FragColor");
    if (fc != std::string::npos) {
        size_t v4 = sh.source.find("vec4(", fc);
        if (v4 != std::string::npos && v4 - fc < 40) {
            float r = 1, g = 1, b = 1, a = 1;
            if (std::sscanf(sh.source.c_str() + v4 + 5, "%f , %f , %f , %f", &r, &g, &b, &a) == 4) {
                sh.constFragColor = { r, g, b, a };
                sh.hasConstFragColor = true;
            }
        }
    }
    // Detect custom GLSL fragment expressions requiring the real GLSL VM evaluator
    if (sh.type == 0x8B30 && !sh.hasConstFragColor && !sh.usesTexture) {
        size_t mainPos = sh.source.find("main");
        std::string body = (mainPos != std::string::npos) ? sh.source.substr(mainPos) : sh.source;
        if (body.find("mix(") != std::string::npos || body.find("dot(") != std::string::npos ||
            body.find("cross(") != std::string::npos || body.find("normalize(") != std::string::npos ||
            body.find("smoothstep(") != std::string::npos || body.find("clamp(") != std::string::npos ||
            body.find("sin(") != std::string::npos || body.find("cos(") != std::string::npos ||
            body.find("pow(") != std::string::npos || body.find("reflect(") != std::string::npos ||
            body.find("step(") != std::string::npos || body.find("fract(") != std::string::npos ||
            body.find("floor(") != std::string::npos || body.find("abs(") != std::string::npos ||
            body.find("sqrt(") != std::string::npos || body.find("vec3 ") != std::string::npos ||
            body.find("vec4 ") != std::string::npos || body.find("float ") != std::string::npos) {
            sh.usesGlslVm = true;
        }
    }
    sh.compiled = !sh.source.empty();
    if (sh.compiled)
        sh.sm3Compiled = (xc_gpu_d3d9_compile_glsl_sm3(sh.source.c_str(), sh.type == 0x8B31 ? 1 : 0) != 0);
}

static Vec4 fetchAttrib(const GLContext3D& ctx, int loc, uint32_t vtxIndex, Vec4 defVal)
{
    if (loc < 0 || loc >= 16) return defVal;
    const GLAttribState& a = ctx.attribs[loc];
    if (!a.enabled || !a.bufferId) return defVal;
    auto it = ctx.buffers.find(a.bufferId);
    if (it == ctx.buffers.end()) return defVal;
    const auto& buf = it->second.data;
    if (a.size < 1 || a.size > 4 || a.offset < 0 || a.stride < 0) return defVal;
    int elemSize = (a.type == 0x1406) ? 4 : (a.type == 0x1401 ? 1 : 2);
    int stride = a.stride > 0 ? a.stride : (a.size * elemSize);
    uint64_t base64 = static_cast<uint64_t>(a.offset) + static_cast<uint64_t>(vtxIndex) * static_cast<uint64_t>(stride);
    if (base64 >= buf.size()) return defVal;
    size_t base = static_cast<size_t>(base64);
    Vec4 out = defVal;
    for (int c = 0; c < a.size && c < 4; ++c) {
        size_t p = base + static_cast<size_t>(c * elemSize);
        if (p < base || p > buf.size() || static_cast<size_t>(elemSize) > buf.size() - p) break;
        if (a.type == 0x1406) {
            float f = 0;
            std::memcpy(&f, buf.data() + p, 4);
            out[c] = f;
        } else if (a.type == 0x1401) {
            out[c] = a.normalized ? (buf[p] / 255.0f) : static_cast<float>(buf[p]);
        }
    }
    return out;
}

static Vec4 sampleTexture2D(const GLTexture& tex, float u, float v)
{
    if (tex.width <= 0 || tex.height <= 0 || tex.rgba.empty())
        return { 1, 1, 1, 1 };
    auto wrap = [](float x, int mode) -> float {
        if (mode == 0x812F) return clampf(x, 0.0f, 1.0f); // CLAMP_TO_EDGE
        x = x - std::floor(x);
        return x < 0 ? x + 1.0f : x;
    };
    float wu = wrap(u, tex.wrapS);
    float wv = wrap(v, tex.wrapT);
    int x = static_cast<int>(wu * tex.width) % tex.width;
    int y = static_cast<int>(wv * tex.height) % tex.height;
    if (x < 0) x += tex.width;
    if (y < 0) y += tex.height;
    size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(tex.width) + static_cast<size_t>(x)) * 4u;
    if (idx + 3 >= tex.rgba.size()) return { 1, 1, 1, 1 };
    return { tex.rgba[idx] / 255.0f, tex.rgba[idx + 1] / 255.0f, tex.rgba[idx + 2] / 255.0f, tex.rgba[idx + 3] / 255.0f };
}

struct ShadeVertex {
    Vec4 clip;
    float sx = 0, sy = 0, sz = 0, invW = 1;
    Vec4 color = { 1, 1, 1, 1 };
    Vec4 uv = { 0, 0, 0, 1 };
    Vec4 normal = { 0, 0, 1, 0 };
};

static void rasterizeTriangle(GLContext3D& ctx, const GLShader* fs, const GLProgram& prog, const ShadeVertex& v0, const ShadeVertex& v1, const ShadeVertex& v2)
{
    // Backface culling in screen space
    float area = (v1.sx - v0.sx) * (v2.sy - v0.sy) - (v2.sx - v0.sx) * (v1.sy - v0.sy);
    if (std::fabs(area) < 1e-6f) return;
    if (ctx.cullFace) {
        bool ccw = (area > 0);
        bool isFront = (ctx.frontFace == 0x0901) ? ccw : !ccw;
        if (ctx.cullMode == 0x0405 && !isFront) return;
        if (ctx.cullMode == 0x0404 && isFront) return;
        if (ctx.cullMode == 0x0408) return;
    }

    int minX = std::max(ctx.vpX, static_cast<int>(std::floor(std::min({ v0.sx, v1.sx, v2.sx }))));
    int maxX = std::min(ctx.vpX + ctx.vpW - 1, static_cast<int>(std::ceil(std::max({ v0.sx, v1.sx, v2.sx }))));
    int minY = std::max(ctx.vpY, static_cast<int>(std::floor(std::min({ v0.sy, v1.sy, v2.sy }))));
    int maxY = std::min(ctx.vpY + ctx.vpH - 1, static_cast<int>(std::ceil(std::max({ v0.sy, v1.sy, v2.sy }))));
    if (ctx.scissorTest) {
        minX = std::max(minX, ctx.scX);
        maxX = std::min(maxX, ctx.scX + ctx.scW - 1);
        minY = std::max(minY, ctx.scY);
        maxY = std::min(maxY, ctx.scY + ctx.scH - 1);
    }
    minX = std::max(0, minX); maxX = std::min(ctx.width - 1, maxX);
    minY = std::max(0, minY); maxY = std::min(ctx.height - 1, maxY);

    // Fetch fragment uniforms once per triangle
    bool hasUniformColor = false;
    Vec4 uColor = { 1, 1, 1, 1 };
    const GLTexture* tex = nullptr;
    Vec4 lightDir = { 0.4f, 0.7f, 0.6f, 0.0f };
    if (fs) {
        if (!fs->colorUniform.empty()) {
            auto ul = prog.uniformLocations.find(fs->colorUniform);
            if (ul != prog.uniformLocations.end()) {
                auto uv = prog.uniformValues.find(ul->second);
                if (uv != prog.uniformValues.end()) {
                    uColor = { uv->second.f[0], uv->second.f[1], uv->second.f[2], uv->second.type >= 4 ? uv->second.f[3] : 1.0f };
                    hasUniformColor = true;
                }
            }
        }
        if (fs->usesTexture) {
            int unit = 0;
            if (!fs->samplerUniform.empty()) {
                auto ul = prog.uniformLocations.find(fs->samplerUniform);
                if (ul != prog.uniformLocations.end()) {
                    auto uv = prog.uniformValues.find(ul->second);
                    if (uv != prog.uniformValues.end()) unit = uv->second.i[0];
                }
            }
            if (unit >= 0 && unit < 8 && ctx.boundTex2D[unit]) {
                auto ti = ctx.textures.find(ctx.boundTex2D[unit]);
                if (ti != ctx.textures.end()) tex = &ti->second;
            }
        }
        if (!fs->lightDirUniform.empty()) {
            auto ul = prog.uniformLocations.find(fs->lightDirUniform);
            if (ul != prog.uniformLocations.end()) {
                auto uv = prog.uniformValues.find(ul->second);
                if (uv != prog.uniformValues.end())
                    lightDir = { uv->second.f[0], uv->second.f[1], uv->second.f[2], 0 };
            }
        }
    }
    float lLen = std::sqrt(lightDir.x*lightDir.x + lightDir.y*lightDir.y + lightDir.z*lightDir.z);
    if (lLen > 1e-5f) { lightDir.x /= lLen; lightDir.y /= lLen; lightDir.z /= lLen; }

    // Pre-collect uniform bindings for the GLSL expression VM
    std::vector<GlslVarBinding> vmUniforms;
    if (fs && fs->usesGlslVm) {
        for (const auto& kv : prog.uniformLocations) {
            auto uv = prog.uniformValues.find(kv.second);
            if (uv != prog.uniformValues.end() && uv->second.type >= 1 && uv->second.type <= 4) {
                GlslVarBinding b;
                b.name = kv.first;
                b.value = { uv->second.f[0], uv->second.f[1], uv->second.f[2],
                            uv->second.type >= 4 ? uv->second.f[3] : 1.0f, uv->second.type };
                vmUniforms.push_back(std::move(b));
            }
        }
    }

    float invArea = 1.0f / area;
    for (int py = minY; py <= maxY; ++py) {
        float y = py + 0.5f;
        int fbY = (ctx.height - 1) - py; // Flip GL bottom-up Y -> Canvas top-down Y
        for (int px = minX; px <= maxX; ++px) {
            float x = px + 0.5f;
            float w0 = ((v1.sx - x) * (v2.sy - y) - (v2.sx - x) * (v1.sy - y)) * invArea;
            float w1 = ((v2.sx - x) * (v0.sy - y) - (v0.sx - x) * (v2.sy - y)) * invArea;
            float w2 = 1.0f - w0 - w1;
            if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;

            float z = w0 * v0.sz + w1 * v1.sz + w2 * v2.sz;
            if (z < 0.0f || z > 1.0f) continue;

            size_t pidx = static_cast<size_t>(fbY) * static_cast<size_t>(ctx.width) + static_cast<size_t>(px);
            if (ctx.depthTest) {
                float dz = ctx.depthBuf[pidx];
                bool pass = (ctx.depthFunc == 0x0203) ? (z <= dz) : (z < dz);
                if (!pass) continue;
                if (ctx.depthMask) ctx.depthBuf[pidx] = z;
            }

            // Perspective-correct interpolation
            float pw0 = w0 * v0.invW, pw1 = w1 * v1.invW, pw2 = w2 * v2.invW;
            float psum = pw0 + pw1 + pw2;
            float invP = (psum > 1e-7f) ? (1.0f / psum) : 1.0f;
            pw0 *= invP; pw1 *= invP; pw2 *= invP;

            Vec4 frag;
            if (fs && fs->hasConstFragColor) {
                frag = fs->constFragColor;
            } else if (fs && fs->usesGlslVm) {
                std::vector<GlslVarBinding> vmInputs = vmUniforms;
                if (!fs->colorVarying.empty()) {
                    GlslVarBinding b;
                    b.name = fs->colorVarying;
                    b.value = {
                        pw0 * v0.color.x + pw1 * v1.color.x + pw2 * v2.color.x,
                        pw0 * v0.color.y + pw1 * v1.color.y + pw2 * v2.color.y,
                        pw0 * v0.color.z + pw1 * v1.color.z + pw2 * v2.color.z,
                        pw0 * v0.color.w + pw1 * v1.color.w + pw2 * v2.color.w, 4
                    };
                    vmInputs.push_back(std::move(b));
                }
                if (!fs->uvVarying.empty()) {
                    GlslVarBinding b;
                    b.name = fs->uvVarying;
                    b.value = {
                        pw0 * v0.uv.x + pw1 * v1.uv.x + pw2 * v2.uv.x,
                        pw0 * v0.uv.y + pw1 * v1.uv.y + pw2 * v2.uv.y, 0, 1, 2
                    };
                    vmInputs.push_back(std::move(b));
                }
                if (!fs->normalVarying.empty()) {
                    GlslVarBinding b;
                    b.name = fs->normalVarying;
                    b.value = {
                        pw0 * v0.normal.x + pw1 * v1.normal.x + pw2 * v2.normal.x,
                        pw0 * v0.normal.y + pw1 * v1.normal.y + pw2 * v2.normal.y,
                        pw0 * v0.normal.z + pw1 * v1.normal.z + pw2 * v2.normal.z, 0, 3
                    };
                    vmInputs.push_back(std::move(b));
                }
                GlslVec4 glslOut = { 1, 1, 1, 1, 4 };
                if (xc_glsl_eval_fragment(fs->source, vmInputs, glslOut)) {
                    frag = { glslOut.x, glslOut.y, glslOut.z, glslOut.w };
                } else {
                    frag = { 1, 1, 1, 1 };
                }
            } else {
                frag.x = pw0 * v0.color.x + pw1 * v1.color.x + pw2 * v2.color.x;
                frag.y = pw0 * v0.color.y + pw1 * v1.color.y + pw2 * v2.color.y;
                frag.z = pw0 * v0.color.z + pw1 * v1.color.z + pw2 * v2.color.z;
                frag.w = pw0 * v0.color.w + pw1 * v1.color.w + pw2 * v2.color.w;
                if (hasUniformColor) {
                    frag.x *= uColor.x; frag.y *= uColor.y; frag.z *= uColor.z; frag.w *= uColor.w;
                }
                if (tex) {
                    float u = pw0 * v0.uv.x + pw1 * v1.uv.x + pw2 * v2.uv.x;
                    float v = pw0 * v0.uv.y + pw1 * v1.uv.y + pw2 * v2.uv.y;
                    Vec4 tc = sampleTexture2D(*tex, u, v);
                    frag.x *= tc.x; frag.y *= tc.y; frag.z *= tc.z; frag.w *= tc.w;
                }
                if (fs && fs->usesLighting) {
                    float nx = pw0 * v0.normal.x + pw1 * v1.normal.x + pw2 * v2.normal.x;
                    float ny = pw0 * v0.normal.y + pw1 * v1.normal.y + pw2 * v2.normal.y;
                    float nz = pw0 * v0.normal.z + pw1 * v1.normal.z + pw2 * v2.normal.z;
                    float nl = std::sqrt(nx*nx + ny*ny + nz*nz);
                    if (nl > 1e-5f) { nx /= nl; ny /= nl; nz /= nl; }
                    float ndl = std::max(0.0f, nx*lightDir.x + ny*lightDir.y + nz*lightDir.z);
                    float shade = 0.25f + 0.75f * ndl;
                    frag.x *= shade; frag.y *= shade; frag.z *= shade;
                }
            }

            size_t cidx = pidx * 4u;
            if (ctx.blend) {
                float sa = clampf(frag.w, 0, 1);
                float da = 1.0f - sa;
                float dr = ctx.colorBuf[cidx + 0] / 255.0f;
                float dg = ctx.colorBuf[cidx + 1] / 255.0f;
                float db = ctx.colorBuf[cidx + 2] / 255.0f;
                frag.x = frag.x * sa + dr * da;
                frag.y = frag.y * sa + dg * da;
                frag.z = frag.z * sa + db * da;
                frag.w = sa + (ctx.colorBuf[cidx + 3] / 255.0f) * da;
            }
            ctx.colorBuf[cidx + 0] = static_cast<uint8_t>(clampf(frag.x, 0, 1) * 255.0f + 0.5f);
            ctx.colorBuf[cidx + 1] = static_cast<uint8_t>(clampf(frag.y, 0, 1) * 255.0f + 0.5f);
            ctx.colorBuf[cidx + 2] = static_cast<uint8_t>(clampf(frag.z, 0, 1) * 255.0f + 0.5f);
            ctx.colorBuf[cidx + 3] = static_cast<uint8_t>(clampf(frag.w, 0, 1) * 255.0f + 0.5f);
        }
    }
}

static void drawVertices(GLContext3D& ctx, int mode, const std::vector<uint32_t>& indices)
{
    auto pit = ctx.programs.find(ctx.currentProgram);
    if (pit == ctx.programs.end() || !pit->second.linked) return;
    const GLProgram& prog = pit->second;
    const GLShader* vs = ctx.shaders.count(prog.vsId) ? &ctx.shaders[prog.vsId] : nullptr;
    const GLShader* fs = ctx.shaders.count(prog.fsId) ? &ctx.shaders[prog.fsId] : nullptr;
    if (!vs) return;

    int posLoc = prog.attribLocations.count(vs->posAttr) ? prog.attribLocations.at(vs->posAttr) : 0;
    int colLoc = (!vs->colorAttr.empty() && prog.attribLocations.count(vs->colorAttr)) ? prog.attribLocations.at(vs->colorAttr) : -1;
    int uvLoc  = (!vs->uvAttr.empty() && prog.attribLocations.count(vs->uvAttr)) ? prog.attribLocations.at(vs->uvAttr) : -1;
    int nrmLoc = (!vs->normalAttr.empty() && prog.attribLocations.count(vs->normalAttr)) ? prog.attribLocations.at(vs->normalAttr) : -1;

    Mat4 mvp;
    if (!vs->mvpUniform.empty() && prog.uniformLocations.count(vs->mvpUniform)) {
        int loc = prog.uniformLocations.at(vs->mvpUniform);
        if (prog.uniformValues.count(loc) && prog.uniformValues.at(loc).type == 16)
            std::memcpy(mvp.m, prog.uniformValues.at(loc).f, sizeof(mvp.m));
    }

    auto evalVtx = [&](uint32_t idx) -> ShadeVertex {
        ShadeVertex sv;
        Vec4 pos = fetchAttrib(ctx, posLoc, idx, { 0, 0, 0, 1 });
        sv.clip = mulMat4Vec4(mvp, pos);
        float w = (std::fabs(sv.clip.w) > 1e-6f) ? sv.clip.w : 1.0f;
        sv.invW = 1.0f / w;
        float ndcX = sv.clip.x * sv.invW;
        float ndcY = sv.clip.y * sv.invW;
        float ndcZ = sv.clip.z * sv.invW;
        sv.sx = ctx.vpX + (ndcX * 0.5f + 0.5f) * ctx.vpW;
        sv.sy = ctx.vpY + (ndcY * 0.5f + 0.5f) * ctx.vpH;
        sv.sz = ndcZ * 0.5f + 0.5f;
        sv.color = fetchAttrib(ctx, colLoc, idx, { 1, 1, 1, 1 });
        sv.uv = fetchAttrib(ctx, uvLoc, idx, { 0, 0, 0, 1 });
        sv.normal = fetchAttrib(ctx, nrmLoc, idx, { 0, 0, 1, 0 });
        return sv;
    };

    if (mode == 4) { // GL_TRIANGLES
        for (size_t i = 0; i + 2 < indices.size(); i += 3)
            rasterizeTriangle(ctx, fs, prog, evalVtx(indices[i]), evalVtx(indices[i + 1]), evalVtx(indices[i + 2]));
    } else if (mode == 5) { // GL_TRIANGLE_STRIP
        for (size_t i = 0; i + 2 < indices.size(); ++i) {
            if (i & 1) rasterizeTriangle(ctx, fs, prog, evalVtx(indices[i + 1]), evalVtx(indices[i]), evalVtx(indices[i + 2]));
            else rasterizeTriangle(ctx, fs, prog, evalVtx(indices[i]), evalVtx(indices[i + 1]), evalVtx(indices[i + 2]));
        }
    } else if (mode == 6) { // GL_TRIANGLE_FAN
        for (size_t i = 1; i + 1 < indices.size(); ++i)
            rasterizeTriangle(ctx, fs, prog, evalVtx(indices[0]), evalVtx(indices[i]), evalVtx(indices[i + 1]));
    }
}

static std::string jsToStr(JSContextRef ctx, JSValueRef v)
{
    JSStringRef s = JSValueToStringCopy(ctx, v, nullptr);
    if (!s) return { };
    size_t cap = JSStringGetMaximumUTF8CStringSize(s);
    std::string out(cap, '\0');
    size_t n = JSStringGetUTF8CString(s, out.data(), cap);
    JSStringRelease(s);
    if (n > 0 && out[n - 1] == '\0') out.resize(n - 1);
    else out.resize(n);
    return out;
}

static GLContext3D* getCtx(JSContextRef ctx, JSValueRef v)
{
    uint32_t id = static_cast<uint32_t>(JSValueToNumber(ctx, v, nullptr));
    auto& m = glContexts();
    auto it = m.find(id);
    return it != m.end() ? it->second.get() : nullptr;
}

static JSValueRef cbGlCreate(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    int w = argc >= 1 ? static_cast<int>(JSValueToNumber(ctx, argv[0], nullptr)) : 300;
    int h = argc >= 2 ? static_cast<int>(JSValueToNumber(ctx, argv[1], nullptr)) : 150;
    auto c = std::make_unique<GLContext3D>();
    c->resize(w, h);
    uint32_t id = g_nextGlCtxId++;
    glContexts()[id] = std::move(c);
    return JSValueMakeNumber(ctx, id);
}

static JSValueRef cbGlCmd(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 2) return JSValueMakeUndefined(ctx);
    GLContext3D* gl = getCtx(ctx, argv[0]);
    if (!gl) return JSValueMakeUndefined(ctx);
    std::string op = jsToStr(ctx, argv[1]);

    if (op == "viewport" && argc >= 6) {
        gl->vpX = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        gl->vpY = static_cast<int>(JSValueToNumber(ctx, argv[3], nullptr));
        gl->vpW = static_cast<int>(JSValueToNumber(ctx, argv[4], nullptr));
        gl->vpH = static_cast<int>(JSValueToNumber(ctx, argv[5], nullptr));
    } else if (op == "scissor" && argc >= 6) {
        gl->scX = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        gl->scY = static_cast<int>(JSValueToNumber(ctx, argv[3], nullptr));
        gl->scW = static_cast<int>(JSValueToNumber(ctx, argv[4], nullptr));
        gl->scH = static_cast<int>(JSValueToNumber(ctx, argv[5], nullptr));
    } else if (op == "clearColor" && argc >= 6) {
        gl->clearR = static_cast<float>(JSValueToNumber(ctx, argv[2], nullptr));
        gl->clearG = static_cast<float>(JSValueToNumber(ctx, argv[3], nullptr));
        gl->clearB = static_cast<float>(JSValueToNumber(ctx, argv[4], nullptr));
        gl->clearA = static_cast<float>(JSValueToNumber(ctx, argv[5], nullptr));
    } else if (op == "clearDepth" && argc >= 3) {
        gl->clearDepthVal = static_cast<float>(JSValueToNumber(ctx, argv[2], nullptr));
    } else if (op == "clear" && argc >= 3) {
        gl->clear(static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr)));
    } else if (op == "enable" && argc >= 3) {
        int cap = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        if (cap == 0x0B71) gl->depthTest = true;
        else if (cap == 0x0B44) gl->cullFace = true;
        else if (cap == 0x0BE2) gl->blend = true;
        else if (cap == 0x0C11) gl->scissorTest = true;
    } else if (op == "disable" && argc >= 3) {
        int cap = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        if (cap == 0x0B71) gl->depthTest = false;
        else if (cap == 0x0B44) gl->cullFace = false;
        else if (cap == 0x0BE2) gl->blend = false;
        else if (cap == 0x0C11) gl->scissorTest = false;
    } else if (op == "depthFunc" && argc >= 3) {
        gl->depthFunc = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
    } else if (op == "depthMask" && argc >= 3) {
        gl->depthMask = JSValueToBoolean(ctx, argv[2]);
    } else if (op == "cullFace" && argc >= 3) {
        gl->cullMode = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
    } else if (op == "frontFace" && argc >= 3) {
        gl->frontFace = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
    } else if (op == "createBuffer") {
        uint32_t id = gl->nextId++;
        gl->buffers[id] = GLBuffer();
        return JSValueMakeNumber(ctx, id);
    } else if (op == "bindBuffer" && argc >= 4) {
        int target = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        uint32_t id = static_cast<uint32_t>(JSValueToNumber(ctx, argv[3], nullptr));
        if (target == 0x8892) gl->boundArrayBuf = id;
        else if (target == 0x8893) gl->boundElemBuf = id;
    } else if (op == "bufferData" && argc >= 4) {
        int target = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        uint32_t bid = (target == 0x8892) ? gl->boundArrayBuf : gl->boundElemBuf;
        if (bid && gl->buffers.count(bid) && JSValueIsObject(ctx, argv[3])) {
            JSObjectRef obj = JSValueToObject(ctx, argv[3], nullptr);
            JSTypedArrayType t = JSValueGetTypedArrayType(ctx, argv[3], nullptr);
            if (t == kJSTypedArrayTypeArrayBuffer) {
                size_t len = JSObjectGetArrayBufferByteLength(ctx, obj, nullptr);
                void* p = JSObjectGetArrayBufferBytesPtr(ctx, obj, nullptr);
                if (p && len) gl->buffers[bid].data.assign(static_cast<uint8_t*>(p), static_cast<uint8_t*>(p) + len);
            } else if (t != kJSTypedArrayTypeNone) {
                size_t len = JSObjectGetTypedArrayByteLength(ctx, obj, nullptr);
                size_t off = JSObjectGetTypedArrayByteOffset(ctx, obj, nullptr);
                void* p = JSObjectGetTypedArrayBytesPtr(ctx, obj, nullptr);
                if (p && len) gl->buffers[bid].data.assign(static_cast<uint8_t*>(p) + off, static_cast<uint8_t*>(p) + off + len);
            }
        }
    } else if (op == "createShader" && argc >= 3) {
        uint32_t id = gl->nextId++;
        GLShader sh;
        sh.type = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        gl->shaders[id] = std::move(sh);
        return JSValueMakeNumber(ctx, id);
    } else if (op == "shaderSource" && argc >= 4) {
        uint32_t id = static_cast<uint32_t>(JSValueToNumber(ctx, argv[2], nullptr));
        if (gl->shaders.count(id)) gl->shaders[id].source = jsToStr(ctx, argv[3]);
    } else if (op == "compileShader" && argc >= 3) {
        uint32_t id = static_cast<uint32_t>(JSValueToNumber(ctx, argv[2], nullptr));
        if (gl->shaders.count(id)) parseGlslShader(gl->shaders[id]);
    } else if (op == "createProgram") {
        uint32_t id = gl->nextId++;
        gl->programs[id] = GLProgram();
        return JSValueMakeNumber(ctx, id);
    } else if (op == "attachShader" && argc >= 4) {
        uint32_t pid = static_cast<uint32_t>(JSValueToNumber(ctx, argv[2], nullptr));
        uint32_t sid = static_cast<uint32_t>(JSValueToNumber(ctx, argv[3], nullptr));
        if (gl->programs.count(pid) && gl->shaders.count(sid)) {
            if (gl->shaders[sid].type == 0x8B31) gl->programs[pid].vsId = sid;
            else gl->programs[pid].fsId = sid;
        }
    } else if (op == "linkProgram" && argc >= 3) {
        uint32_t pid = static_cast<uint32_t>(JSValueToNumber(ctx, argv[2], nullptr));
        if (gl->programs.count(pid)) {
            GLProgram& p = gl->programs[pid];
            p.attribLocations.clear();
            p.uniformLocations.clear();
            p.uniformNames.clear();
            int aIdx = 0, uIdx = 0;
            if (gl->shaders.count(p.vsId)) {
                for (const auto& a : gl->shaders[p.vsId].attributes)
                    if (!p.attribLocations.count(a)) p.attribLocations[a] = aIdx++;
                for (const auto& u : gl->shaders[p.vsId].uniforms)
                    if (!p.uniformLocations.count(u)) { p.uniformLocations[u] = uIdx++; p.uniformNames.push_back(u); }
            }
            if (gl->shaders.count(p.fsId)) {
                for (const auto& u : gl->shaders[p.fsId].uniforms)
                    if (!p.uniformLocations.count(u)) { p.uniformLocations[u] = uIdx++; p.uniformNames.push_back(u); }
            }
            p.linked = true;
        }
    } else if (op == "useProgram" && argc >= 3) {
        gl->currentProgram = static_cast<uint32_t>(JSValueToNumber(ctx, argv[2], nullptr));
    } else if (op == "getAttribLocation" && argc >= 4) {
        uint32_t pid = static_cast<uint32_t>(JSValueToNumber(ctx, argv[2], nullptr));
        std::string name = jsToStr(ctx, argv[3]);
        if (gl->programs.count(pid) && gl->programs[pid].attribLocations.count(name))
            return JSValueMakeNumber(ctx, gl->programs[pid].attribLocations[name]);
        return JSValueMakeNumber(ctx, -1);
    } else if (op == "getUniformLocation" && argc >= 4) {
        uint32_t pid = static_cast<uint32_t>(JSValueToNumber(ctx, argv[2], nullptr));
        std::string name = jsToStr(ctx, argv[3]);
        if (gl->programs.count(pid) && gl->programs[pid].uniformLocations.count(name))
            return JSValueMakeNumber(ctx, gl->programs[pid].uniformLocations[name]);
        return JSValueMakeNumber(ctx, -1);
    } else if (op == "enableVertexAttribArray" && argc >= 3) {
        int idx = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        if (idx >= 0 && idx < 16) gl->attribs[idx].enabled = true;
    } else if (op == "vertexAttribPointer" && argc >= 8) {
        int idx = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        if (idx >= 0 && idx < 16) {
            gl->attribs[idx].bufferId = gl->boundArrayBuf;
            gl->attribs[idx].size = static_cast<int>(JSValueToNumber(ctx, argv[3], nullptr));
            gl->attribs[idx].type = static_cast<int>(JSValueToNumber(ctx, argv[4], nullptr));
            gl->attribs[idx].normalized = JSValueToBoolean(ctx, argv[5]);
            gl->attribs[idx].stride = static_cast<int>(JSValueToNumber(ctx, argv[6], nullptr));
            gl->attribs[idx].offset = static_cast<int>(JSValueToNumber(ctx, argv[7], nullptr));
        }
    } else if (op == "uniformMat4" && argc >= 4) {
        int loc = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        if (gl->programs.count(gl->currentProgram) && loc >= 0 && JSValueIsObject(ctx, argv[3])) {
            JSObjectRef arr = JSValueToObject(ctx, argv[3], nullptr);
            GLUniformVal uv; uv.type = 16;
            for (int i = 0; i < 16; ++i)
                uv.f[i] = static_cast<float>(JSValueToNumber(ctx, JSObjectGetPropertyAtIndex(ctx, arr, i, nullptr), nullptr));
            gl->programs[gl->currentProgram].uniformValues[loc] = uv;
        }
    } else if (op == "uniform4f" && argc >= 7) {
        int loc = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        if (gl->programs.count(gl->currentProgram) && loc >= 0) {
            GLUniformVal uv; uv.type = 4;
            for (int i = 0; i < 4; ++i) uv.f[i] = static_cast<float>(JSValueToNumber(ctx, argv[3 + i], nullptr));
            gl->programs[gl->currentProgram].uniformValues[loc] = uv;
        }
    } else if (op == "uniform3f" && argc >= 6) {
        int loc = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        if (gl->programs.count(gl->currentProgram) && loc >= 0) {
            GLUniformVal uv; uv.type = 3;
            for (int i = 0; i < 3; ++i) uv.f[i] = static_cast<float>(JSValueToNumber(ctx, argv[3 + i], nullptr));
            uv.f[3] = 1.0f;
            gl->programs[gl->currentProgram].uniformValues[loc] = uv;
        }
    } else if (op == "uniform1i" && argc >= 4) {
        int loc = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        if (gl->programs.count(gl->currentProgram) && loc >= 0) {
            GLUniformVal uv; uv.type = 100;
            uv.i[0] = static_cast<int>(JSValueToNumber(ctx, argv[3], nullptr));
            gl->programs[gl->currentProgram].uniformValues[loc] = uv;
        }
    } else if (op == "createTexture") {
        uint32_t id = gl->nextId++;
        gl->textures[id] = GLTexture();
        return JSValueMakeNumber(ctx, id);
    } else if (op == "activeTexture" && argc >= 3) {
        int unit = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr)) - 0x84C0;
        if (unit >= 0 && unit < 8) gl->activeTexUnit = unit;
    } else if (op == "bindTexture" && argc >= 4) {
        uint32_t id = static_cast<uint32_t>(JSValueToNumber(ctx, argv[3], nullptr));
        gl->boundTex2D[gl->activeTexUnit] = id;
    } else if (op == "texImage2D" && argc >= 6) {
        int w = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        int h = static_cast<int>(JSValueToNumber(ctx, argv[3], nullptr));
        uint32_t tid = gl->boundTex2D[gl->activeTexUnit];
        if (tid && gl->textures.count(tid) && w > 0 && h > 0 && w <= 2048 && h <= 2048 && JSValueIsObject(ctx, argv[4])) {
            GLTexture& tex = gl->textures[tid];
            tex.width = w; tex.height = h;
            tex.rgba.assign(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u, 255);
            JSObjectRef obj = JSValueToObject(ctx, argv[4], nullptr);
            JSTypedArrayType t = JSValueGetTypedArrayType(ctx, argv[4], nullptr);
            if (t != kJSTypedArrayTypeNone && t != kJSTypedArrayTypeArrayBuffer) {
                size_t len = JSObjectGetTypedArrayByteLength(ctx, obj, nullptr);
                size_t off = JSObjectGetTypedArrayByteOffset(ctx, obj, nullptr);
                void* p = JSObjectGetTypedArrayBytesPtr(ctx, obj, nullptr);
                if (p && len) {
                    size_t n = std::min(len, tex.rgba.size());
                    std::memcpy(tex.rgba.data(), static_cast<uint8_t*>(p) + off, n);
                }
            }
        }
    } else if (op == "drawArrays" && argc >= 5) {
        int mode = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        double firstD = JSValueToNumber(ctx, argv[3], nullptr);
        double countD = JSValueToNumber(ctx, argv[4], nullptr);
        if (firstD >= 0.0 && countD > 0.0 && countD <= 262144.0) {
            uint32_t first = static_cast<uint32_t>(firstD);
            uint32_t count = static_cast<uint32_t>(countD);
            std::vector<uint32_t> idxs(count);
            for (uint32_t i = 0; i < count; ++i) idxs[i] = first + i;
            drawVertices(*gl, mode, idxs);
        }
    } else if (op == "drawElements" && argc >= 6) {
        int mode = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        double countD = JSValueToNumber(ctx, argv[3], nullptr);
        int type = static_cast<int>(JSValueToNumber(ctx, argv[4], nullptr));
        double offsetD = JSValueToNumber(ctx, argv[5], nullptr);
        if (countD > 0.0 && countD <= 262144.0 && offsetD >= 0.0 && gl->boundElemBuf && gl->buffers.count(gl->boundElemBuf)) {
            uint32_t count = static_cast<uint32_t>(countD);
            uint64_t offset = static_cast<uint64_t>(offsetD);
            const auto& eb = gl->buffers[gl->boundElemBuf].data;
            std::vector<uint32_t> idxs;
            idxs.reserve(count);
            for (uint32_t i = 0; i < count; ++i) {
                if (type == 0x1403) { // UNSIGNED_SHORT
                    uint64_t p = offset + static_cast<uint64_t>(i) * 2ull;
                    if (p + 2ull <= eb.size()) { uint16_t v = 0; std::memcpy(&v, eb.data() + p, 2); idxs.push_back(v); }
                } else if (type == 0x1401) { // UNSIGNED_BYTE
                    uint64_t p = offset + static_cast<uint64_t>(i);
                    if (p + 1ull <= eb.size()) idxs.push_back(eb[static_cast<size_t>(p)]);
                } else if (type == 0x1405) { // UNSIGNED_INT
                    uint64_t p = offset + static_cast<uint64_t>(i) * 4ull;
                    if (p + 4ull <= eb.size()) { uint32_t v = 0; std::memcpy(&v, eb.data() + p, 4); idxs.push_back(v); }
                }
            }
            drawVertices(*gl, mode, idxs);
        }
    } else if (op == "copyToRgba" && argc >= 3 && JSValueIsObject(ctx, argv[2])) {
        JSObjectRef obj = JSValueToObject(ctx, argv[2], nullptr);
        JSTypedArrayType t = JSValueGetTypedArrayType(ctx, argv[2], nullptr);
        if (t != kJSTypedArrayTypeNone && t != kJSTypedArrayTypeArrayBuffer) {
            size_t len = JSObjectGetTypedArrayByteLength(ctx, obj, nullptr);
            size_t off = JSObjectGetTypedArrayByteOffset(ctx, obj, nullptr);
            void* p = JSObjectGetTypedArrayBytesPtr(ctx, obj, nullptr);
            if (p && len) {
                size_t n = std::min(len, gl->colorBuf.size());
                std::memcpy(static_cast<uint8_t*>(p) + off, gl->colorBuf.data(), n);
            }
        }
    } else if (op == "readPixels" && argc >= 7 && JSValueIsObject(ctx, argv[6])) {
        int rx = static_cast<int>(JSValueToNumber(ctx, argv[2], nullptr));
        int ry = static_cast<int>(JSValueToNumber(ctx, argv[3], nullptr));
        int rw = static_cast<int>(JSValueToNumber(ctx, argv[4], nullptr));
        int rh = static_cast<int>(JSValueToNumber(ctx, argv[5], nullptr));
        JSObjectRef obj = JSValueToObject(ctx, argv[6], nullptr);
        void* p = JSObjectGetTypedArrayBytesPtr(ctx, obj, nullptr);
        size_t off = JSObjectGetTypedArrayByteOffset(ctx, obj, nullptr);
        size_t len = JSObjectGetTypedArrayByteLength(ctx, obj, nullptr);
        if (p && rw > 0 && rh > 0) {
            uint8_t* dst = static_cast<uint8_t*>(p) + off;
            for (int y = 0; y < rh; ++y) {
                int srcY = (gl->height - 1) - (ry + y);
                for (int x = 0; x < rw; ++x) {
                    int srcX = rx + x;
                    size_t di = (static_cast<size_t>(y) * static_cast<size_t>(rw) + static_cast<size_t>(x)) * 4u;
                    if (di + 3 >= len) continue;
                    if (srcX >= 0 && srcX < gl->width && srcY >= 0 && srcY < gl->height) {
                        size_t si = (static_cast<size_t>(srcY) * static_cast<size_t>(gl->width) + static_cast<size_t>(srcX)) * 4u;
                        std::memcpy(dst + di, gl->colorBuf.data() + si, 4);
                    }
                }
            }
        }
    }
    return JSValueMakeUndefined(ctx);
}

static void bindFn(JSContextRef ctx, JSObjectRef global, const char* name, JSObjectCallAsFunctionCallback cb)
{
    JSStringRef nm = JSStringCreateWithUTF8CString(name);
    JSObjectRef fn = JSObjectMakeFunctionWithCallback(ctx, nm, cb);
    JSObjectSetProperty(ctx, global, nm, fn, kJSPropertyAttributeNone, nullptr);
    JSStringRelease(nm);
}

static const char kWebGL3DJs[] = R"JS(
(function(){
  if (window.__xcWebGL3DInstalled) return;
  window.__xcWebGL3DInstalled = true;

  var origGetCtx = HTMLCanvasElement.prototype.getContext;
  HTMLCanvasElement.prototype.getContext = function(type, opts) {
    if (type === 'webgl' || type === 'experimental-webgl' || type === 'webgl2') {
      if (this.__xcGlCtx) return this.__xcGlCtx;
      var cvs = this;
      var w = cvs.width || 300, h = cvs.height || 150;
      var c2d = origGetCtx.call(cvs, '2d');
      var imgData = c2d ? c2d.createImageData(w, h) : null;
      var id = __xcGlCreate(w, h);
      function present() {
        if (c2d && imgData) {
          __xcGlCmd(id, 'copyToRgba', imgData.data);
          c2d.putImageData(imgData, 0, 0);
        }
      }
      var nextVao = 1, nextFbo = 1, nextRbo = 1, nextSamp = 1, uboSeq = 0;
      var gl = {
        canvas: cvs,
        drawingBufferWidth: w,
        drawingBufferHeight: h,
        DEPTH_BUFFER_BIT: 0x0100, STENCIL_BUFFER_BIT: 0x0400, COLOR_BUFFER_BIT: 0x4000,
        POINTS: 0, LINES: 1, LINE_LOOP: 2, LINE_STRIP: 3, TRIANGLES: 4, TRIANGLE_STRIP: 5, TRIANGLE_FAN: 6,
        ZERO: 0, ONE: 1, SRC_COLOR: 0x0300, ONE_MINUS_SRC_COLOR: 0x0301, SRC_ALPHA: 0x0302, ONE_MINUS_SRC_ALPHA: 0x0303,
        DST_ALPHA: 0x0304, ONE_MINUS_DST_ALPHA: 0x0305, DST_COLOR: 0x0306, ONE_MINUS_DST_COLOR: 0x0307,
        FUNC_ADD: 0x8006, FUNC_SUBTRACT: 0x800A, FUNC_REVERSE_SUBTRACT: 0x800B, MIN: 0x8007, MAX: 0x8008,
        FRONT: 0x0404, BACK: 0x0405, FRONT_AND_BACK: 0x0408, CW: 0x0900, CCW: 0x0901,
        CULL_FACE: 0x0B44, DEPTH_TEST: 0x0B71, STENCIL_TEST: 0x0B90, BLEND: 0x0BE2, SCISSOR_TEST: 0x0C11,
        POLYGON_OFFSET_FILL: 0x8037, SAMPLE_ALPHA_TO_COVERAGE: 0x809E, RASTERIZER_DISCARD: 0x8C89,
        NEVER: 0x0200, LESS: 0x0201, EQUAL: 0x0202, LEQUAL: 0x0203, GREATER: 0x0204, NOTEQUAL: 0x0205, GEQUAL: 0x0206, ALWAYS: 0x0207,
        KEEP: 0x1E00, REPLACE: 0x1E01, INCR: 0x1E02, DECR: 0x1E03, INVERT: 0x150A,
        BYTE: 0x1400, UNSIGNED_BYTE: 0x1401, SHORT: 0x1402, UNSIGNED_SHORT: 0x1403, INT: 0x1404, UNSIGNED_INT: 0x1405, FLOAT: 0x1406, HALF_FLOAT: 0x140B,
        UNSIGNED_INT_24_8: 0x84FA, FLOAT_32_UNSIGNED_INT_24_8_REV: 0x8DAD,
        RED: 0x1903, RG: 0x8227, RGB: 0x1907, RGBA: 0x1908, ALPHA: 0x1906, LUMINANCE: 0x1909, LUMINANCE_ALPHA: 0x190A,
        RED_INTEGER: 0x8D94, RG_INTEGER: 0x8228, RGB_INTEGER: 0x8D98, RGBA_INTEGER: 0x8D99,
        DEPTH_COMPONENT: 0x1902, DEPTH_STENCIL: 0x84F9,
        R8: 0x8229, RG8: 0x822B, RGB8: 0x8051, RGBA8: 0x8058, SRGB8: 0x8C41, SRGB8_ALPHA8: 0x8C43,
        R16F: 0x822D, RG16F: 0x822F, RGB16F: 0x881B, RGBA16F: 0x881A, R32F: 0x822E, RG32F: 0x8230, RGB32F: 0x8815, RGBA32F: 0x8814,
        R32UI: 0x8236, RG32UI: 0x823C, RGBA32UI: 0x8D70, R16UI: 0x8234, R8UI: 0x8232,
        DEPTH_COMPONENT16: 0x81A5, DEPTH_COMPONENT24: 0x81A6, DEPTH_COMPONENT32F: 0x8CAC, DEPTH24_STENCIL8: 0x88F0,
        VENDOR: 0x1F00, RENDERER: 0x1F01, VERSION: 0x1F02, SHADING_LANGUAGE_VERSION: 0x8B8C,
        NEAREST: 0x2600, LINEAR: 0x2601, NEAREST_MIPMAP_NEAREST: 0x2700, LINEAR_MIPMAP_NEAREST: 0x2701,
        NEAREST_MIPMAP_LINEAR: 0x2702, LINEAR_MIPMAP_LINEAR: 0x2703,
        TEXTURE_2D: 0x0DE1, TEXTURE_3D: 0x806F, TEXTURE_2D_ARRAY: 0x8C1A, TEXTURE_CUBE_MAP: 0x8513,
        TEXTURE_CUBE_MAP_POSITIVE_X: 0x8515,
        TEXTURE_MAG_FILTER: 0x2800, TEXTURE_MIN_FILTER: 0x2801, TEXTURE_WRAP_S: 0x2802, TEXTURE_WRAP_T: 0x2803, TEXTURE_WRAP_R: 0x8072,
        TEXTURE_BASE_LEVEL: 0x813C, TEXTURE_MAX_LEVEL: 0x813D, TEXTURE_COMPARE_MODE: 0x884C, TEXTURE_COMPARE_FUNC: 0x884D,
        REPEAT: 0x2901, CLAMP_TO_EDGE: 0x812F, MIRRORED_REPEAT: 0x8370,
        TEXTURE0: 0x84C0, TEXTURE1: 0x84C1, TEXTURE2: 0x84C2, TEXTURE3: 0x84C3, TEXTURE4: 0x84C4, TEXTURE5: 0x84C5, TEXTURE6: 0x84C6, TEXTURE7: 0x84C7,
        UNPACK_ALIGNMENT: 0x0CF5, PACK_ALIGNMENT: 0x0D05, UNPACK_FLIP_Y_WEBGL: 0x9240, UNPACK_PREMULTIPLY_ALPHA_WEBGL: 0x9241,
        UNPACK_COLORSPACE_CONVERSION_WEBGL: 0x9243, NONE: 0,
        ARRAY_BUFFER: 0x8892, ELEMENT_ARRAY_BUFFER: 0x8893, UNIFORM_BUFFER: 0x8A11, COPY_READ_BUFFER: 0x8F36, COPY_WRITE_BUFFER: 0x8F37,
        PIXEL_PACK_BUFFER: 0x88EB, PIXEL_UNPACK_BUFFER: 0x88EC, TRANSFORM_FEEDBACK_BUFFER: 0x8C8E,
        STATIC_DRAW: 0x88E4, DYNAMIC_DRAW: 0x88E8, STREAM_DRAW: 0x88E0, STATIC_READ: 0x88E5, DYNAMIC_READ: 0x88E9,
        FRAMEBUFFER: 0x8D40, READ_FRAMEBUFFER: 0x8CA8, DRAW_FRAMEBUFFER: 0x8CA9, RENDERBUFFER: 0x8D41,
        COLOR_ATTACHMENT0: 0x8CE0, COLOR_ATTACHMENT1: 0x8CE1, COLOR_ATTACHMENT2: 0x8CE2, COLOR_ATTACHMENT3: 0x8CE3,
        DEPTH_ATTACHMENT: 0x8D00, STENCIL_ATTACHMENT: 0x8D20, DEPTH_STENCIL_ATTACHMENT: 0x821A,
        FRAMEBUFFER_COMPLETE: 0x8CD5,
        FRAGMENT_SHADER: 0x8B30, VERTEX_SHADER: 0x8B31, COMPILE_STATUS: 0x8B81, LINK_STATUS: 0x8B82, VALIDATE_STATUS: 0x8B83,
        ACTIVE_UNIFORMS: 0x8B86, ACTIVE_ATTRIBUTES: 0x8B89, INVALID_INDEX: 0xFFFFFFFF,
        MAX_TEXTURE_SIZE: 0x0D33, MAX_VERTEX_ATTRIBS: 0x8869, MAX_3D_TEXTURE_SIZE: 0x8073, MAX_ARRAY_TEXTURE_LAYERS: 0x88FF,
        MAX_UNIFORM_BUFFER_BINDINGS: 0x8A2F, MAX_UNIFORM_BLOCK_SIZE: 0x8A30, UNIFORM_BUFFER_OFFSET_ALIGNMENT: 0x8A34,
        MAX_COMBINED_TEXTURE_IMAGE_UNITS: 0x8B4D, MAX_TEXTURE_IMAGE_UNITS: 0x8872, MAX_VERTEX_TEXTURE_IMAGE_UNITS: 0x8B4C,
        MAX_RENDERBUFFER_SIZE: 0x84E8, MAX_VIEWPORT_DIMS: 0x0D3A, MAX_SAMPLES: 0x8D57, MAX_COLOR_ATTACHMENTS: 0x8CDF, MAX_DRAW_BUFFERS: 0x8824,
        LOW_FLOAT: 0x8DF0, MEDIUM_FLOAT: 0x8DF1, HIGH_FLOAT: 0x8DF2, LOW_INT: 0x8DF3, MEDIUM_INT: 0x8DF4, HIGH_INT: 0x8DF5,
        getError: function(){ return 0; },
        isContextLost: function(){ return false; },
        getContextAttributes: function(){ return { alpha: true, antialias: true, depth: true, stencil: false, preserveDrawingBuffer: false, premultipliedAlpha: true }; },
        getSupportedExtensions: function(){ return ['OES_element_index_uint', 'OES_texture_float', 'OES_standard_derivatives', 'WEBGL_debug_renderer_info', 'EXT_texture_filter_anisotropic', 'EXT_color_buffer_float', 'OES_texture_float_linear']; },
        getExtension: function(n){
          if (n === 'WEBGL_debug_renderer_info') return { UNMASKED_VENDOR_WEBGL: 0x9245, UNMASKED_RENDERER_WEBGL: 0x9246 };
          if (n === 'EXT_texture_filter_anisotropic' || n === 'WEBKIT_EXT_texture_filter_anisotropic') return { TEXTURE_MAX_ANISOTROPY_EXT: 0x84FE, MAX_TEXTURE_MAX_ANISOTROPY_EXT: 0x84FF };
          return {};
        },
        getShaderPrecisionFormat: function(){ return { rangeMin: 127, rangeMax: 127, precision: 23 }; },
        getParameter: function(p) {
          if (p === 0x9245 || p === 0x1F00) return 'XenoWebKit';
          if (p === 0x9246 || p === 0x1F01) return 'Xbox 360 Xenos D3D9 SM3.0';
          if (p === 0x1F02) return type === 'webgl2' ? 'WebGL 2.0 (Xenos 3D)' : 'WebGL 1.0 (Xenos 3D)';
          if (p === 0x8B8C) return type === 'webgl2' ? 'WebGL GLSL ES 3.00' : 'WebGL GLSL ES 1.00';
          if (p === 0x0D33 || p === 0x84E8) return 4096;
          if (p === 0x8073) return 512;
          if (p === 0x88FF) return 256;
          if (p === 0x8869 || p === 0x8A2F || p === 0x8B4D || p === 0x8872 || p === 0x8B4C) return 16;
          if (p === 0x8A30) return 65536;
          if (p === 0x8A34) return 256;
          if (p === 0x8D57 || p === 0x8CDF || p === 0x8824 || p === 0x84FF) return 4;
          if (p === 0x0D3A) return new Int32Array([4096, 4096]);
          return 0;
        },
        viewport: function(x,y,vw,vh){ __xcGlCmd(id, 'viewport', x, y, vw, vh); },
        scissor: function(x,y,sw,sh){ __xcGlCmd(id, 'scissor', x, y, sw, sh); },
        clearColor: function(r,g,b,a){ __xcGlCmd(id, 'clearColor', r, g, b, a); },
        clearDepth: function(d){ __xcGlCmd(id, 'clearDepth', d); },
        clearStencil: function(){},
        clear: function(m){ __xcGlCmd(id, 'clear', m); present(); },
        clearBufferfv: function(){}, clearBufferiv: function(){}, clearBufferuiv: function(){}, clearBufferfi: function(){},
        enable: function(c){ __xcGlCmd(id, 'enable', c); },
        disable: function(c){ __xcGlCmd(id, 'disable', c); },
        depthFunc: function(f){ __xcGlCmd(id, 'depthFunc', f); },
        depthMask: function(b){ __xcGlCmd(id, 'depthMask', !!b); },
        colorMask: function(){}, stencilFunc: function(){}, stencilOp: function(){}, stencilMask: function(){},
        polygonOffset: function(){}, lineWidth: function(){}, hint: function(){},
        cullFace: function(m){ __xcGlCmd(id, 'cullFace', m); },
        frontFace: function(m){ __xcGlCmd(id, 'frontFace', m); },
        blendFunc: function(){}, blendFuncSeparate: function(){}, blendEquation: function(){}, blendEquationSeparate: function(){}, blendColor: function(){},
        pixelStorei: function(){},
        createBuffer: function(){ return { __id: __xcGlCmd(id, 'createBuffer') }; },
        deleteBuffer: function(){},
        bindBuffer: function(t, b){ __xcGlCmd(id, 'bindBuffer', t, b ? b.__id : 0); },
        bindBufferBase: function(t, idx, b){ __xcGlCmd(id, 'bindBuffer', t, b ? b.__id : 0); },
        bindBufferRange: function(t, idx, b, off, sz){ __xcGlCmd(id, 'bindBuffer', t, b ? b.__id : 0); },
        bufferData: function(t, data){ if (data && typeof data !== 'number') __xcGlCmd(id, 'bufferData', t, data); },
        bufferSubData: function(t, off, data){ if (data && off === 0) __xcGlCmd(id, 'bufferData', t, data); },
        createVertexArray: function(){ return { __vao: nextVao++ }; },
        bindVertexArray: function(){},
        deleteVertexArray: function(){},
        isVertexArray: function(v){ return !!(v && v.__vao); },
        createShader: function(t){ return { __id: __xcGlCmd(id, 'createShader', t) }; },
        deleteShader: function(){},
        shaderSource: function(s, src){ if (s) __xcGlCmd(id, 'shaderSource', s.__id, String(src)); },
        compileShader: function(s){ if (s) __xcGlCmd(id, 'compileShader', s.__id); },
        getShaderParameter: function(){ return true; },
        getShaderInfoLog: function(){ return ''; },
        createProgram: function(){ return { __id: __xcGlCmd(id, 'createProgram'), __ubos: {} }; },
        deleteProgram: function(){},
        attachShader: function(p, s){ if (p && s) __xcGlCmd(id, 'attachShader', p.__id, s.__id); },
        detachShader: function(){},
        linkProgram: function(p){ if (p) __xcGlCmd(id, 'linkProgram', p.__id); },
        validateProgram: function(){},
        getProgramParameter: function(p, pname){ if (pname === 0x8B86 || pname === 0x8B89) return 0; return true; },
        getProgramInfoLog: function(){ return ''; },
        useProgram: function(p){ __xcGlCmd(id, 'useProgram', p ? p.__id : 0); },
        getAttribLocation: function(p, n){ return p ? __xcGlCmd(id, 'getAttribLocation', p.__id, String(n)) : -1; },
        bindAttribLocation: function(){},
        getUniformLocation: function(p, n){ var loc = p ? __xcGlCmd(id, 'getUniformLocation', p.__id, String(n)) : -1; return loc >= 0 ? { __loc: loc } : null; },
        getUniformBlockIndex: function(p, name){
          if (!p) return 0xFFFFFFFF;
          var k = String(name || '');
          if (p.__ubos[k] === undefined) p.__ubos[k] = (uboSeq++) & 15;
          return p.__ubos[k];
        },
        uniformBlockBinding: function(){},
        getActiveUniformBlockParameter: function(){ return 64; },
        getActiveAttrib: function(){ return { name: 'a', size: 1, type: 0x8B52 }; },
        getActiveUniform: function(){ return { name: 'u', size: 1, type: 0x8B52 }; },
        enableVertexAttribArray: function(i){ __xcGlCmd(id, 'enableVertexAttribArray', i); },
        disableVertexAttribArray: function(){},
        vertexAttribPointer: function(i,sz,tp,norm,st,off){ __xcGlCmd(id, 'vertexAttribPointer', i, sz, tp, !!norm, st||0, off||0); },
        vertexAttribIPointer: function(i,sz,tp,st,off){ __xcGlCmd(id, 'vertexAttribPointer', i, sz, tp, false, st||0, off||0); },
        vertexAttribDivisor: function(){},
        uniformMatrix4fv: function(u, tr, arr){ if (u) __xcGlCmd(id, 'uniformMat4', u.__loc, arr); },
        uniformMatrix3fv: function(){}, uniformMatrix2fv: function(){},
        uniform4f: function(u,a,b,c,d){ if (u) __xcGlCmd(id, 'uniform4f', u.__loc, a, b, c, d); },
        uniform4fv: function(u,v){ if (u && v) __xcGlCmd(id, 'uniform4f', u.__loc, v[0], v[1], v[2], v[3]); },
        uniform4i: function(){}, uniform4iv: function(){},
        uniform3f: function(u,a,b,c){ if (u) __xcGlCmd(id, 'uniform3f', u.__loc, a, b, c); },
        uniform3fv: function(u,v){ if (u && v) __xcGlCmd(id, 'uniform3f', u.__loc, v[0], v[1], v[2]); },
        uniform3i: function(){}, uniform3iv: function(){},
        uniform2f: function(u,a,b){ if (u) __xcGlCmd(id, 'uniform4f', u.__loc, a, b, 0, 1); },
        uniform2fv: function(u,v){ if (u && v) __xcGlCmd(id, 'uniform4f', u.__loc, v[0], v[1], 0, 1); },
        uniform2i: function(){}, uniform2iv: function(){},
        uniform1f: function(u,a){ if (u) __xcGlCmd(id, 'uniform4f', u.__loc, a, 0, 0, 1); },
        uniform1fv: function(u,v){ if (u && v && v.length) __xcGlCmd(id, 'uniform4f', u.__loc, v[0], 0, 0, 1); },
        uniform1i: function(u,a){ if (u) __xcGlCmd(id, 'uniform1i', u.__loc, a); },
        uniform1iv: function(u,v){ if (u && v && v.length) __xcGlCmd(id, 'uniform1i', u.__loc, v[0]); },
        uniform1ui: function(u,a){ if (u) __xcGlCmd(id, 'uniform1i', u.__loc, a); },
        createTexture: function(){ return { __id: __xcGlCmd(id, 'createTexture') }; },
        deleteTexture: function(){},
        activeTexture: function(u){ __xcGlCmd(id, 'activeTexture', u); },
        bindTexture: function(t, tex){ __xcGlCmd(id, 'bindTexture', t, tex ? tex.__id : 0); },
        texParameteri: function(){}, texParameterf: function(){},
        generateMipmap: function(){},
        texStorage2D: function(){},
        texStorage3D: function(){},
        texImage3D: function(){},
        texSubImage3D: function(target, level, xoff, yoff, zoff, tw, th, td, fmt, tp, data) {
          if (zoff === 0 && data && tw > 0 && th > 0) {
            if (data.data) __xcGlCmd(id, 'texImage2D', tw, th, data.data);
            else if (data.byteLength) __xcGlCmd(id, 'texImage2D', tw, th, data);
          }
        },
        texSubImage2D: function(target, level, xoff, yoff, a, b, c, d, e) {
          if (arguments.length >= 9 && e) __xcGlCmd(id, 'texImage2D', a, b, e);
        },
        texImage2D: function(target, level, intFmt, a, b, c, d, e, f) {
          if (arguments.length >= 9 && f) {
            __xcGlCmd(id, 'texImage2D', a, b, f);
          } else if (arguments.length === 6 && c) {
            var tw = c.width || 1, th = c.height || 1;
            if (c.data) { __xcGlCmd(id, 'texImage2D', tw, th, c.data); }
            else {
              var tc = document.createElement('canvas'); tc.width = tw; tc.height = th;
              var t2 = origGetCtx.call(tc, '2d'); t2.drawImage(c, 0, 0);
              __xcGlCmd(id, 'texImage2D', tw, th, t2.getImageData(0, 0, tw, th).data);
            }
          }
        },
        compressedTexImage2D: function(){}, compressedTexSubImage2D: function(){},
        createFramebuffer: function(){ return { __fbo: nextFbo++ }; },
        bindFramebuffer: function(){}, deleteFramebuffer: function(){},
        framebufferTexture2D: function(){}, framebufferTextureLayer: function(){}, framebufferRenderbuffer: function(){},
        checkFramebufferStatus: function(){ return 0x8CD5; },
        blitFramebuffer: function(){}, drawBuffers: function(){}, readBuffer: function(){},
        createRenderbuffer: function(){ return { __rbo: nextRbo++ }; },
        bindRenderbuffer: function(){}, deleteRenderbuffer: function(){},
        renderbufferStorage: function(){}, renderbufferStorageMultisample: function(){},
        createSampler: function(){ return { __s: nextSamp++ }; },
        bindSampler: function(){}, deleteSampler: function(){}, samplerParameteri: function(){}, samplerParameterf: function(){},
        createQuery: function(){ return {}; }, deleteQuery: function(){}, beginQuery: function(){}, endQuery: function(){}, getQueryParameter: function(){ return 0; },
        fenceSync: function(){ return {}; }, clientWaitSync: function(){ return 0x911C; }, deleteSync: function(){},
        drawArrays: function(m, first, count){ __xcGlCmd(id, 'drawArrays', m, first, count); present(); },
        drawArraysInstanced: function(m, first, count, inst){ __xcGlCmd(id, 'drawArrays', m, first, count); present(); },
        drawElements: function(m, count, tp, off){ __xcGlCmd(id, 'drawElements', m, count, tp, off||0); present(); },
        drawElementsInstanced: function(m, count, tp, off, inst){ __xcGlCmd(id, 'drawElements', m, count, tp, off||0); present(); },
        readPixels: function(x,y,rw,rh,fmt,tp,pixels){ if (pixels) __xcGlCmd(id, 'readPixels', x, y, rw, rh, pixels); },
        flush: function(){ present(); },
        finish: function(){ present(); }
      };
      this.__xcGlCtx = gl;
      return gl;
    }
    return origGetCtx.apply(this, arguments);
  };
})();
)JS";

static JSValueRef cbGlCompileSm3(JSContextRef ctx, JSObjectRef, JSObjectRef, size_t argc, const JSValueRef argv[], JSValueRef*)
{
    if (argc < 2) return JSValueMakeBoolean(ctx, false);
    std::string src = jsToStr(ctx, argv[0]);
    int isVertex = JSValueToBoolean(ctx, argv[1]) ? 1 : 0;
    return JSValueMakeBoolean(ctx, xc_gpu_d3d9_compile_glsl_sm3(src.c_str(), isVertex) != 0);
}

} // namespace

void xc_install_webgl_3d_bindings(JSGlobalContextRef ctx, JSObjectRef global)
{
    bindFn(ctx, global, "__xcGlCreate", cbGlCreate);
    bindFn(ctx, global, "__xcGlCmd", cbGlCmd);
    bindFn(ctx, global, "__xcGlCompileSm3", cbGlCompileSm3);
    JSStringRef s = JSStringCreateWithUTF8CString(kWebGL3DJs);
    JSEvaluateScript(ctx, s, nullptr, nullptr, 0, nullptr);
    JSStringRelease(s);
}
