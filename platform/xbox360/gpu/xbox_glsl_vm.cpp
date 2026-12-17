#include "config.h"
#include "xbox_glsl_vm.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace {

static float clamp01(float x) { return x < 0.0f ? 0.0f : (x > 1.0f ? 1.0f : x); }

struct GlslParser {
    const std::string& src;
    size_t pos = 0;
    std::vector<GlslVarBinding>& vars;

    void skipWs()
    {
        while (pos < src.size()) {
            if (std::isspace(static_cast<unsigned char>(src[pos]))) { ++pos; continue; }
            if (pos + 1 < src.size() && src[pos] == '/' && src[pos + 1] == '/') {
                while (pos < src.size() && src[pos] != '\n') ++pos;
                continue;
            }
            if (pos + 1 < src.size() && src[pos] == '/' && src[pos + 1] == '*') {
                pos += 2;
                while (pos + 1 < src.size() && !(src[pos] == '*' && src[pos + 1] == '/')) ++pos;
                if (pos + 1 < src.size()) pos += 2;
                continue;
            }
            break;
        }
    }

    bool match(char c)
    {
        skipWs();
        if (pos < src.size() && src[pos] == c) { ++pos; return true; }
        return false;
    }

    std::string parseIdent()
    {
        skipWs();
        size_t st = pos;
        if (pos < src.size() && (std::isalpha(static_cast<unsigned char>(src[pos])) || src[pos] == '_')) {
            ++pos;
            while (pos < src.size() && (std::isalnum(static_cast<unsigned char>(src[pos])) || src[pos] == '_')) ++pos;
        }
        return src.substr(st, pos - st);
    }

    GlslVec4 lookupVar(const std::string& name) const
    {
        for (size_t i = vars.size(); i > 0; --i) {
            if (vars[i - 1].name == name) return vars[i - 1].value;
        }
        return { 0, 0, 0, 1, 1 };
    }

    void setVar(const std::string& name, const GlslVec4& v)
    {
        for (size_t i = vars.size(); i > 0; --i) {
            if (vars[i - 1].name == name) { vars[i - 1].value = v; return; }
        }
        vars.push_back({ name, v });
    }

    static GlslVec4 broadcast(const GlslVec4& v, int targetDims)
    {
        if (v.dims == 1) return { v.x, v.x, v.x, v.x, targetDims };
        GlslVec4 r = v;
        r.dims = targetDims;
        return r;
    }

    static GlslVec4 binOp(const GlslVec4& a, const GlslVec4& b, char op)
    {
        int d = std::max(a.dims, b.dims);
        GlslVec4 la = broadcast(a, d), lb = broadcast(b, d);
        GlslVec4 r = { 0, 0, 0, 1, d };
        for (int i = 0; i < d; ++i) {
            if (op == '+') r[i] = la[i] + lb[i];
            else if (op == '-') r[i] = la[i] - lb[i];
            else if (op == '*') r[i] = la[i] * lb[i];
            else if (op == '/') r[i] = (std::fabs(lb[i]) > 1e-7f) ? (la[i] / lb[i]) : 0.0f;
        }
        return r;
    }

    GlslVec4 applySwizzle(const GlslVec4& v, const std::string& sw)
    {
        if (sw.empty()) return v;
        GlslVec4 r = { 0, 0, 0, 1, static_cast<int>(std::min<size_t>(4, sw.size())) };
        for (int i = 0; i < r.dims; ++i) {
            char c = sw[static_cast<size_t>(i)];
            int idx = (c == 'x' || c == 'r' || c == 's') ? 0
                    : (c == 'y' || c == 'g' || c == 't') ? 1
                    : (c == 'z' || c == 'b' || c == 'p') ? 2 : 3;
            r[i] = v[idx];
        }
        return r;
    }

    GlslVec4 callBuiltin(const std::string& fn, const std::vector<GlslVec4>& a)
    {
        auto flatten = [&](int target) -> GlslVec4 {
            GlslVec4 r = { 0, 0, 0, 1, target };
            if (a.size() == 1 && a[0].dims == 1) return broadcast(a[0], target);
            int out = 0;
            for (const auto& arg : a) {
                for (int k = 0; k < arg.dims && out < target; ++k)
                    r[out++] = arg[k];
            }
            return r;
        };
        if (fn == "float") return a.empty() ? GlslVec4{0,0,0,1,1} : GlslVec4{a[0].x,0,0,1,1};
        if (fn == "vec2") return flatten(2);
        if (fn == "vec3") return flatten(3);
        if (fn == "vec4") return flatten(4);
        if (a.empty()) return { 0, 0, 0, 1, 1 };

        if (fn == "dot" && a.size() >= 2) {
            int d = std::min(a[0].dims, a[1].dims);
            float sum = 0;
            for (int i = 0; i < d; ++i) sum += a[0][i] * a[1][i];
            return { sum, sum, sum, sum, 1 };
        }
        if (fn == "cross" && a.size() >= 2) {
            return {
                a[0].y * a[1].z - a[0].z * a[1].y,
                a[0].z * a[1].x - a[0].x * a[1].z,
                a[0].x * a[1].y - a[0].y * a[1].x,
                0, 3
            };
        }
        if (fn == "length") {
            float sum = 0;
            for (int i = 0; i < a[0].dims; ++i) sum += a[0][i] * a[0][i];
            float l = std::sqrt(sum);
            return { l, l, l, l, 1 };
        }
        if (fn == "normalize") {
            float sum = 0;
            for (int i = 0; i < a[0].dims; ++i) sum += a[0][i] * a[0][i];
            float inv = sum > 1e-10f ? (1.0f / std::sqrt(sum)) : 0.0f;
            GlslVec4 r = a[0];
            for (int i = 0; i < r.dims; ++i) r[i] *= inv;
            return r;
        }
        if (fn == "reflect" && a.size() >= 2) {
            float d2 = 2.0f * (a[0].x*a[1].x + a[0].y*a[1].y + a[0].z*a[1].z);
            return { a[0].x - d2*a[1].x, a[0].y - d2*a[1].y, a[0].z - d2*a[1].z, 0, a[0].dims };
        }
        if (fn == "mix" && a.size() >= 3) {
            int d = std::max(a[0].dims, a[1].dims);
            GlslVec4 x = broadcast(a[0], d), y = broadcast(a[1], d), t = broadcast(a[2], d);
            GlslVec4 r = { 0, 0, 0, 1, d };
            for (int i = 0; i < d; ++i) r[i] = x[i] * (1.0f - t[i]) + y[i] * t[i];
            return r;
        }
        if (fn == "clamp" && a.size() >= 3) {
            int d = a[0].dims;
            GlslVec4 lo = broadcast(a[1], d), hi = broadcast(a[2], d), r = a[0];
            for (int i = 0; i < d; ++i) r[i] = std::max(lo[i], std::min(hi[i], r[i]));
            return r;
        }
        if (fn == "smoothstep" && a.size() >= 3) {
            int d = a[2].dims;
            GlslVec4 e0 = broadcast(a[0], d), e1 = broadcast(a[1], d), r = a[2];
            for (int i = 0; i < d; ++i) {
                float denom = e1[i] - e0[i];
                float t = clamp01(std::fabs(denom) > 1e-6f ? (r[i] - e0[i]) / denom : 0.0f);
                r[i] = t * t * (3.0f - 2.0f * t);
            }
            return r;
        }
        if (fn == "step" && a.size() >= 2) {
            int d = std::max(a[0].dims, a[1].dims);
            GlslVec4 e = broadcast(a[0], d), x = broadcast(a[1], d), r = {0,0,0,1,d};
            for (int i = 0; i < d; ++i) r[i] = x[i] < e[i] ? 0.0f : 1.0f;
            return r;
        }
        if ((fn == "min" || fn == "max" || fn == "pow") && a.size() >= 2) {
            int d = std::max(a[0].dims, a[1].dims);
            GlslVec4 x = broadcast(a[0], d), y = broadcast(a[1], d), r = {0,0,0,1,d};
            for (int i = 0; i < d; ++i) {
                if (fn == "min") r[i] = std::min(x[i], y[i]);
                else if (fn == "max") r[i] = std::max(x[i], y[i]);
                else r[i] = std::pow(std::max(0.0f, x[i]), y[i]);
            }
            return r;
        }
        // Unary math functions
        GlslVec4 r = a[0];
        for (int i = 0; i < r.dims; ++i) {
            if (fn == "abs") r[i] = std::fabs(r[i]);
            else if (fn == "sin") r[i] = std::sin(r[i]);
            else if (fn == "cos") r[i] = std::cos(r[i]);
            else if (fn == "sqrt") r[i] = std::sqrt(std::max(0.0f, r[i]));
            else if (fn == "floor") r[i] = std::floor(r[i]);
            else if (fn == "fract") r[i] = r[i] - std::floor(r[i]);
        }
        return r;
    }

    int depth = 0;

    GlslVec4 parsePrimary()
    {
        skipWs();
        if (pos >= src.size() || depth >= 32) return { 0, 0, 0, 1, 1 };
        ++depth;
        struct DepthGuard { int& d; ~DepthGuard() { --d; } } guard { depth };
        if (match('(')) {
            GlslVec4 v = parseExpr();
            match(')');
            return parsePostfix(v);
        }
        if (src[pos] == '-' || src[pos] == '+') {
            char sign = src[pos++];
            GlslVec4 v = parsePrimary();
            if (sign == '-') for (int i = 0; i < v.dims; ++i) v[i] = -v[i];
            return v;
        }
        if (std::isdigit(static_cast<unsigned char>(src[pos])) || src[pos] == '.') {
            const char* start = src.c_str() + pos;
            char* endp = nullptr;
            float num = static_cast<float>(std::strtod(start, &endp));
            if (endp && endp > start) {
                pos = static_cast<size_t>(endp - src.c_str());
                if (pos < src.size() && (src[pos] == 'f' || src[pos] == 'F')) ++pos;
            }
            return { num, num, num, num, 1 };
        }
        std::string id = parseIdent();
        if (id.empty()) return { 0, 0, 0, 1, 1 };
        skipWs();
        if (match('(')) {
            std::vector<GlslVec4> args;
            skipWs();
            if (!match(')')) {
                do { args.push_back(parseExpr()); } while (match(','));
                match(')');
            }
            return parsePostfix(callBuiltin(id, args));
        }
        return parsePostfix(lookupVar(id));
    }

    GlslVec4 parsePostfix(GlslVec4 base)
    {
        while (match('.')) {
            std::string sw = parseIdent();
            base = applySwizzle(base, sw);
        }
        return base;
    }

    GlslVec4 parseMul()
    {
        GlslVec4 v = parsePrimary();
        for (;;) {
            skipWs();
            if (pos < src.size() && (src[pos] == '*' || src[pos] == '/')) {
                char op = src[pos++];
                v = binOp(v, parsePrimary(), op);
            } else break;
        }
        return v;
    }

    GlslVec4 parseExpr()
    {
        GlslVec4 v = parseMul();
        for (;;) {
            skipWs();
            if (pos < src.size() && (src[pos] == '+' || src[pos] == '-')) {
                char op = src[pos++];
                v = binOp(v, parseMul(), op);
            } else break;
        }
        return v;
    }
};

} // namespace

bool xc_glsl_eval_fragment(
    const std::string& glslSource,
    const std::vector<GlslVarBinding>& inputs,
    GlslVec4& outFragColor)
{
    size_t mainPos = glslSource.find("main");
    if (mainPos == std::string::npos) return false;
    size_t braceStart = glslSource.find('{', mainPos);
    if (braceStart == std::string::npos) return false;
    size_t braceEnd = glslSource.rfind('}');
    if (braceEnd == std::string::npos || braceEnd <= braceStart) return false;

    std::string body = glslSource.substr(braceStart + 1, braceEnd - braceStart - 1);
    std::vector<GlslVarBinding> vars = inputs;
    bool wroteFrag = false;

    size_t pos = 0;
    while (pos < body.size()) {
        size_t semi = body.find(';', pos);
        if (semi == std::string::npos) break;
        std::string stmt = body.substr(pos, semi - pos);
        pos = semi + 1;

        size_t eq = stmt.find('=');
        if (eq == std::string::npos) continue;
        std::string lhs = stmt.substr(0, eq);
        std::string rhs = stmt.substr(eq + 1);

        // Extract last identifier on LHS (handles "vec3 col = ..." or "gl_FragColor = ...")
        std::string varName;
        size_t i = lhs.size();
        while (i > 0 && std::isspace(static_cast<unsigned char>(lhs[i - 1]))) --i;
        size_t endId = i;
        while (i > 0 && (std::isalnum(static_cast<unsigned char>(lhs[i - 1])) || lhs[i - 1] == '_')) --i;
        varName = lhs.substr(i, endId - i);
        if (varName.empty()) continue;

        GlslParser p { rhs, 0, vars };
        GlslVec4 val = p.parseExpr();
        p.setVar(varName, val);
        if (varName == "gl_FragColor" || varName == "fragColor" || varName == "outColor") {
            outFragColor = val;
            wroteFrag = true;
        }
    }
    return wroteFrag;
}
