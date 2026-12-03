// JSON dump of a package: same content as the binary, stable order, two-space
// indent. Golden tests compare these files, so keep the output deterministic.
#include "sfx/package.h"

#include <cstdio>

namespace sfx {

namespace {

class Writer {
public:
    std::string out;

    void open(char c) {
        sep();
        out += c;
        ++depth_;
        first_ = true;
    }
    void close(char c) {
        --depth_;
        if (!first_) newline();
        out += c;
        first_ = false;
    }
    void key(std::string_view k) {
        sep();
        string(k);
        out += ": ";
        keyed_ = true;
    }
    void value(std::string_view s) { sep(); string(s); }
    void value(const char* s) { value(std::string_view(s)); }
    void value(uint32_t v) { sep(); out += std::to_string(v); }
    void value(bool v) { sep(); out += v ? "true" : "false"; }
    void value(float v) {
        sep();
        char buf[32];
        std::snprintf(buf, sizeof buf, "%.9g", double(v));
        out += buf;
    }
    void raw(std::string_view s) { sep(); out += s; }

    template <class T>
    void kv(std::string_view k, T v) { key(k); value(v); }

    // Short arrays of numbers on one line.
    void inlineArray(std::string_view k, std::initializer_list<uint32_t> vs) {
        key(k);
        std::string s = "[";
        for (auto it = vs.begin(); it != vs.end(); ++it) {
            if (it != vs.begin()) s += ", ";
            s += std::to_string(*it);
        }
        raw(s + "]");
    }

private:
    int depth_ = 0;
    bool first_ = true;
    bool keyed_ = false;

    void newline() {
        out += '\n';
        out.append(size_t(depth_) * 2, ' ');
    }
    void sep() {
        if (keyed_) {
            keyed_ = false;
            return;
        }
        if (depth_ > 0) {
            if (!first_) out += ',';
            newline();
        }
        first_ = false;
    }
    void string(std::string_view s) {
        out += '"';
        for (char c : s) {
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out += c;
                }
            }
        }
        out += '"';
    }
};

std::string stageMaskString(uint32_t mask) {
    std::string s;
    for (uint32_t i = 0; i < kStageCount; ++i)
        if (mask & (1u << i)) {
            if (!s.empty()) s += '|';
            s += toString(Stage(i));
        }
    return s.empty() ? "none" : s;
}

uint64_t fnv1a(std::span<const std::byte> bytes) {
    uint64_t h = 1469598103934665603ull;
    for (std::byte b : bytes) {
        h ^= uint64_t(b);
        h *= 1099511628211ull;
    }
    return h;
}

void writeState(Writer& w, const State& s, uint32_t colorTargets) {
    w.open('{');
    // Show the targets the pass writes, or target 0 when it writes none
    // (depth-only passes still get a blend state in Vulkan).
    uint32_t n = colorTargets ? colorTargets : 1;
    w.key("targets");
    w.open('[');
    for (uint32_t i = 0; i < n; ++i) {
        const BlendTarget& b = s.targets[i];
        w.open('{');
        w.kv("blend", b.enable != 0);
        if (b.enable) {
            w.kv("srcColor", toString(b.srcColor));
            w.kv("dstColor", toString(b.dstColor));
            w.kv("colorOp", toString(b.colorOp));
            w.kv("srcAlpha", toString(b.srcAlpha));
            w.kv("dstAlpha", toString(b.dstAlpha));
            w.kv("alphaOp", toString(b.alphaOp));
        }
        w.kv("writeMask", b.writeMask);
        w.close('}');
    }
    w.close(']');
    w.kv("depthTest", s.depthTest != 0);
    if (s.depthTest) w.kv("depthCompare", toString(s.depthCompare));
    w.kv("depthWrite", s.depthWrite != 0);
    if (s.setMask & stateBits::DepthBias) {
        w.kv("depthBiasConstant", s.depthBiasConstant);
        w.kv("depthBiasSlope", s.depthBiasSlope);
    }
    w.kv("cull", toString(s.cull));
    w.kv("frontFace", toString(s.frontFace));
    w.kv("topology", toString(s.topology));
    // Which of the above the source stated.
    w.key("stated");
    w.open('[');
    for (uint32_t i = 0; i < kMaxColorTargets; ++i)
        if (s.setMask & (stateBits::Blend0 << i)) w.value("blend" + std::to_string(i));
    for (uint32_t i = 0; i < kMaxColorTargets; ++i)
        if (s.setMask & (stateBits::ColorWrite0 << i)) w.value("colorWrite" + std::to_string(i));
    if (s.setMask & stateBits::Depth) w.value("depth");
    if (s.setMask & stateBits::DepthBias) w.value("depthBias");
    if (s.setMask & stateBits::Cull) w.value("cull");
    if (s.setMask & stateBits::FrontFace) w.value("frontFace");
    if (s.setMask & stateBits::Topology) w.value("topology");
    w.close(']');
    w.close('}');
}

}  // namespace

std::string toJson(const Package& pkg, const JsonOptions& options) {
    const Header& h = pkg.header();
    const bool metal = h.targetMask & targetBit(Target::Metal);
    const bool wgsl = h.targetMask & targetBit(Target::Wgsl);
    Writer w;
    w.open('{');
    w.kv("format", "sfx-package");
    w.kv("version", h.version);
    w.kv("source", pkg.str(h.source));
    w.key("targets");
    w.open('[');
    for (uint32_t i = 0; i < kTargetCount; ++i)
        if (h.targetMask & (1u << i)) w.value(toString(Target(i)));
    w.close(']');

    w.key("techniques");
    w.open('[');
    for (const auto& t : pkg.techniques()) {
        w.open('{');
        w.kv("name", pkg.str(t.name));
        w.key("passes");
        w.open('[');
        for (const auto& p : pkg.passes(t)) {
            w.open('{');
            w.kv("name", pkg.str(p.name));

            w.key("stages");
            w.open('[');
            for (const auto& s : pkg.stages(p)) {
                w.open('{');
                w.kv("stage", toString(s.stage));
                w.kv("target", toString(s.target));
                w.kv("entryPoint", pkg.str(s.entryPoint));
                if (options.includeCode) {
                    w.kv("codeSize", s.code.count);
                    char buf[24];
                    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(fnv1a(pkg.code(s))));
                    w.kv("codeHash", std::string_view(buf));
                }
                w.close('}');
            }
            w.close(']');

            if (p.threadGroup[0])
                w.inlineArray("threadGroup", {p.threadGroup[0], p.threadGroup[1], p.threadGroup[2]});
            else {
                w.kv("colorTargets", p.colorTargets);
                w.key("state");
                writeState(w, p.state, p.colorTargets);
            }

            if (p.vertexInputCount) {
                w.key("vertexInputs");
                w.open('[');
                for (const auto& vi : pkg.vertexInputs(p)) {
                    w.open('{');
                    w.kv("name", pkg.str(vi.name));
                    w.kv("semantic", pkg.str(vi.semantic));
                    w.kv("semanticIndex", vi.semanticIndex);
                    w.kv("location", vi.location);
                    w.kv("type", toString(vi.scalar));
                    w.kv("components", vi.components);
                    w.close('}');
                }
                w.close(']');
            }

            w.key("bindings");
            w.open('[');
            for (const auto& b : pkg.bindings(p)) {
                w.open('{');
                w.kv("name", pkg.str(b.name));
                w.kv("set", b.set);
                w.kv("binding", b.binding);
                w.kv("kind", toString(b.kind));
                if (b.count != 1) w.kv("count", b.count);
                w.kv("stages", stageMaskString(b.stageMask));
                if (b.block != kNone) w.kv("block", pkg.str(pkg.blocks()[b.block].name));
                if (metal) {
                    w.key("metal");
                    w.open('{');
                    if (b.metalIndex != kNone) w.kv("index", b.metalIndex);
                    if (b.metalOffset != kNone) w.kv("offset", b.metalOffset);
                    w.close('}');
                }
                if (wgsl) {
                    w.key("wgsl");
                    w.open('{');
                    w.inlineArray("binding", {b.wgslGroup, b.wgslBinding});
                    if (!pkg.str(b.wgslType).empty()) w.kv("type", pkg.str(b.wgslType));
                    w.close('}');
                }
                w.close('}');
            }
            w.close(']');

            if (p.pushConstantBlock != kNone) {
                w.key("pushConstants");
                w.open('{');
                w.kv("block", pkg.str(pkg.blocks()[p.pushConstantBlock].name));
                w.kv("stages", stageMaskString(p.pushConstantStages));
                w.close('}');
            }
            w.close('}');
        }
        w.close(']');
        w.close('}');
    }
    w.close(']');

    w.key("blocks");
    w.open('[');
    for (const auto& b : pkg.blocks()) {
        w.open('{');
        w.kv("name", pkg.str(b.name));
        w.kv("type", pkg.str(b.typeName));
        w.kv("kind", toString(b.kind));
        if (b.set != kNone) w.kv("set", b.set);
        if (b.binding != kNone) w.kv("binding", b.binding);
        w.kv("size", b.size[targetIndex(Target::SpirV)]);
        if (metal) {
            w.key("metal");
            w.open('{');
            w.kv("buffer", b.metalBuffer);
            w.kv("size", b.size[targetIndex(Target::Metal)]);
            w.close('}');
        }
        if (wgsl) {
            w.key("wgsl");
            w.open('{');
            if (b.wgslGroup != kNone) w.inlineArray("binding", {b.wgslGroup, b.wgslBinding});
            w.kv("size", b.size[targetIndex(Target::Wgsl)]);
            w.close('}');
        }
        w.key("fields");
        w.open('[');
        for (const auto& f : pkg.fields(b)) {
            w.open('{');
            w.kv("name", pkg.str(f.name));
            w.kv("type", toString(f.scalar));
            if (f.rows != 1 || f.cols != 1) w.inlineArray("shape", {f.rows, f.cols});
            const FieldLayout& spv = f.at(Target::SpirV);
            w.kv("offset", spv.offset);
            w.kv("size", spv.size);
            if (f.arrayCount) {
                w.kv("arrayCount", f.arrayCount);
                w.kv("arrayStride", spv.arrayStride);
            }
            if (metal) {
                const FieldLayout& m = f.at(Target::Metal);
                w.key("metal");
                w.open('{');
                w.kv("offset", m.offset);
                w.kv("size", m.size);
                if (f.arrayCount) w.kv("arrayStride", m.arrayStride);
                w.close('}');
            }
            if (wgsl) {
                const FieldLayout& g = f.at(Target::Wgsl);
                w.key("wgsl");
                w.open('{');
                w.kv("offset", g.offset);
                w.kv("size", g.size);
                if (f.arrayCount) w.kv("arrayStride", g.arrayStride);
                w.close('}');
            }
            if (f.annotationCount) {
                w.key("annotations");
                w.open('[');
                for (const auto& a : pkg.annotations(f)) {
                    w.open('{');
                    w.kv("kind", toString(a.kind));
                    if (a.kind == AnnotationKind::UIRange) {
                        w.kv("min", a.a);
                        w.kv("max", a.b);
                    }
                    if (a.text.size) w.kv("text", pkg.str(a.text));
                    w.close('}');
                }
                w.close(']');
            }
            w.close('}');
        }
        w.close(']');
        w.close('}');
    }
    w.close(']');
    w.close('}');
    w.out += '\n';
    return w.out;
}

}  // namespace sfx
