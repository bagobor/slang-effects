// sfx_cook: loads a Slang module, groups its entry points into passes from
// their attributes, checks them, generates code per pass and writes a package.
#include "internal.h"

#include <slang-com-ptr.h>
#if __has_include(<slang-tag-version.h>)
#include <slang-tag-version.h>
#endif

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <regex>
#include <sstream>

#ifndef SFX_DEFAULT_MODULE_DIR
#define SFX_DEFAULT_MODULE_DIR ""
#endif

namespace sfx {

std::string format(const Diagnostic& d) {
    std::string s = d.file;
    if (d.line > 0) s += ":" + std::to_string(d.line);
    s += ": error " + d.code + ": " + d.message;
    return s;
}

namespace detail {

int Context::lineOf(std::string_view name, bool function) const {
    if (name.empty()) return 0;
    std::string pattern = "\\b" + std::string(name) + (function ? "\\s*\\(" : "\\s*[;:\\[=]");
    std::regex re(pattern);
    std::istringstream in(source);
    std::string line;
    for (int n = 1; std::getline(in, line); ++n)
        if (std::regex_search(line, re)) return n;
    return 0;
}

namespace {

namespace fs = std::filesystem;
using Slang::ComPtr;

slang::IGlobalSession* globalSession() {
    // Creating the global session takes a while; share one per process.
    static ComPtr<slang::IGlobalSession> session = [] {
        ComPtr<slang::IGlobalSession> s;
        SlangGlobalSessionDesc desc = {};
        slang::createGlobalSession(&desc, s.writeRef());
        return s;
    }();
    return session.get();
}

// First "--> file:line:col" line in Slang's diagnostics; 0 if none.
int slangLine(const std::string& text) {
    static const std::regex re(R"(-->\s*[^\n]*?:(\d+):\d+)");
    std::smatch m;
    return std::regex_search(text, m, re) ? std::stoi(m[1].str()) : 0;
}

std::string blobText(slang::IBlob* b) {
    if (!b || b->getBufferSize() == 0) return {};
    std::string s(static_cast<const char*>(b->getBufferPointer()), b->getBufferSize());
    while (!s.empty() && (s.back() == '\0' || s.back() == '\n')) s.pop_back();
    return s;
}

// ---------------------------------------------------------------- attributes

// What one entry point says about its passes and state.
struct EntryInfo {
    std::string name;
    Stage stage = Stage::Vertex;
    int line = 0;
    ComPtr<slang::IEntryPoint> ep;
    std::vector<std::pair<std::string, std::string>> passes;  // technique, pass
    bool passAttribute = false;  // any [Pass], even an invalid one
    State state;
    uint32_t mask = 0;
};

struct AttrReader {
    const Context& ctx;
    EntryInfo& e;
    slang::Attribute* a;
    bool ok = true;

    std::string where() const { return "'" + e.name + "': [" + a->getName() + "]"; }
    void bad(const std::string& what) {
        if (ok) ctx.error(err::BadArgument, e.line, where() + " " + what);
        ok = false;
    }
    int integer(unsigned i, int lo, int hi, const char* what) {
        int v = 0;
        if (i >= a->getArgumentCount() || SLANG_FAILED(a->getArgumentValueInt(i, &v))) {
            bad(std::string("needs an integer ") + what);
            return lo;
        }
        if (v < lo || v > hi) {
            bad(std::string(what) + " " + std::to_string(v) + " is out of range " + std::to_string(lo) + ".." +
                std::to_string(hi));
            return lo;
        }
        return v;
    }
    float number(unsigned i, const char* what) {
        float f = 0;
        int n = 0;
        if (i < a->getArgumentCount() && SLANG_SUCCEEDED(a->getArgumentValueFloat(i, &f))) {
        } else if (i < a->getArgumentCount() && SLANG_SUCCEEDED(a->getArgumentValueInt(i, &n))) {
            f = float(n);
        } else {
            bad(std::string("needs a number ") + what);
        }
        if (!std::isfinite(f)) bad(std::string(what) + " is not finite");
        return f;
    }
    std::string text(unsigned i, const char* what) {
        size_t size = 0;
        const char* s = i < a->getArgumentCount() ? a->getArgumentValueString(i, &size) : nullptr;
        if (!s) {
            bad(std::string("needs a string ") + what);
            return {};
        }
        return std::string(s, size);
    }
    // Marks a state bit; a second attribute setting it on the same entry point
    // is an error.
    bool claim(uint32_t bit) {
        if (e.mask & bit) {
            ctx.error(err::DuplicateAttribute, e.line, where() + " given twice");
            ok = false;
            return false;
        }
        e.mask |= bit;
        return true;
    }
};

template <class E>
E as(int v) { return static_cast<E>(v); }

bool readAttributes(const Context& ctx, EntryInfo& e, slang::FunctionReflection* f) {
    bool ok = true;
    for (unsigned i = 0; i < f->getUserAttributeCount(); ++i) {
        AttrReader r{ctx, e, f->getUserAttributeByIndex(i)};
        std::string_view n = r.a->getName();
        State& s = e.state;
        if (n == "Pass") {
            e.passAttribute = true;
            std::pair<std::string, std::string> p{r.text(0, "technique"), r.text(1, "pass")};
            if (r.ok && (p.first.empty() || p.second.empty())) {
                ctx.error(err::EmptyName, e.line, r.where() + " technique and pass names must not be empty");
                r.ok = false;
            } else if (r.ok && std::find(e.passes.begin(), e.passes.end(), p) != e.passes.end()) {
                ctx.error(err::DuplicateAttribute, e.line, r.where() + " names pass " + p.first + "/" + p.second +
                                                               " twice");
                r.ok = false;
            }
            if (r.ok) e.passes.push_back(p);
        } else if (n == "Blend") {
            auto preset = as<BlendPreset>(r.integer(0, 0, 4, "preset"));
            uint32_t t = uint32_t(r.integer(1, 0, kMaxColorTargets - 1, "target"));
            if (r.ok && r.claim(stateBits::Blend0 << t)) {
                uint32_t mask = s.targets[t].writeMask;
                s.targets[t] = blendPreset(preset);
                s.targets[t].writeMask = mask;
            }
        } else if (n == "BlendCustom") {
            BlendTarget b;
            b.enable = 1;
            b.srcColor = as<BlendFactor>(r.integer(0, 0, 9, "srcColor"));
            b.dstColor = as<BlendFactor>(r.integer(1, 0, 9, "dstColor"));
            b.colorOp = as<BlendOp>(r.integer(2, 0, 4, "colorOp"));
            b.srcAlpha = as<BlendFactor>(r.integer(3, 0, 9, "srcAlpha"));
            b.dstAlpha = as<BlendFactor>(r.integer(4, 0, 9, "dstAlpha"));
            b.alphaOp = as<BlendOp>(r.integer(5, 0, 4, "alphaOp"));
            // Min and Max ignore the factors on Vulkan and Metal; WebGPU
            // requires them to be One. Store One so every target agrees.
            auto minMax = [](BlendOp op) { return op == BlendOp::Min || op == BlendOp::Max; };
            if (minMax(b.colorOp)) b.srcColor = b.dstColor = BlendFactor::One;
            if (minMax(b.alphaOp)) b.srcAlpha = b.dstAlpha = BlendFactor::One;
            uint32_t t = uint32_t(r.integer(6, 0, kMaxColorTargets - 1, "target"));
            if (r.ok && r.claim(stateBits::Blend0 << t)) {
                b.writeMask = s.targets[t].writeMask;
                s.targets[t] = b;
            }
        } else if (n == "ColorWrite") {
            uint32_t mask = uint32_t(r.integer(0, 0, 15, "mask"));
            uint32_t t = uint32_t(r.integer(1, 0, kMaxColorTargets - 1, "target"));
            if (r.ok && r.claim(stateBits::ColorWrite0 << t)) s.targets[t].writeMask = mask;
        } else if (n == "Depth") {
            int test = r.integer(0, 0, 8, "test");
            int write = r.integer(1, 0, 1, "write");
            if (r.ok && r.claim(stateBits::Depth)) {
                s.depthTest = test != 0;
                s.depthCompare = test ? as<CompareOp>(test - 1) : CompareOp::Always;
                s.depthWrite = test != 0 && write != 0;  // Off also turns writes off
            }
        } else if (n == "DepthBias") {
            float c = r.number(0, "constant"), sl = r.number(1, "slope");
            if (r.ok && r.claim(stateBits::DepthBias)) {
                s.depthBiasConstant = c;
                s.depthBiasSlope = sl;
            }
        } else if (n == "Cull") {
            auto v = as<CullMode>(r.integer(0, 0, 2, "mode"));
            if (r.ok && r.claim(stateBits::Cull)) s.cull = v;
        } else if (n == "FrontFace") {
            auto v = as<FrontFace>(r.integer(0, 0, 1, "winding"));
            if (r.ok && r.claim(stateBits::FrontFace)) s.frontFace = v;
        } else if (n == "Topology") {
            auto v = as<Topology>(r.integer(0, 0, 4, "topology"));
            if (r.ok && r.claim(stateBits::Topology)) s.topology = v;
        } else {
            // Attributes from other modules are none of the cooker's business.
            continue;
        }
        ok = ok && r.ok;
    }
    return ok;
}

// Equality of the state one bit covers.
bool sameState(const State& a, const State& b, uint32_t bit) {
    for (uint32_t t = 0; t < kMaxColorTargets; ++t) {
        const BlendTarget &x = a.targets[t], &y = b.targets[t];
        if (bit == (stateBits::Blend0 << t))
            return x.enable == y.enable && x.srcColor == y.srcColor && x.dstColor == y.dstColor &&
                   x.colorOp == y.colorOp && x.srcAlpha == y.srcAlpha && x.dstAlpha == y.dstAlpha &&
                   x.alphaOp == y.alphaOp;
        if (bit == (stateBits::ColorWrite0 << t)) return x.writeMask == y.writeMask;
    }
    switch (bit) {
    case stateBits::Depth:
        return a.depthTest == b.depthTest && a.depthCompare == b.depthCompare && a.depthWrite == b.depthWrite;
    case stateBits::DepthBias:
        return a.depthBiasConstant == b.depthBiasConstant && a.depthBiasSlope == b.depthBiasSlope;
    case stateBits::Cull: return a.cull == b.cull;
    case stateBits::FrontFace: return a.frontFace == b.frontFace;
    case stateBits::Topology: return a.topology == b.topology;
    }
    return true;
}

void copyState(State& to, const State& from, uint32_t bit) {
    for (uint32_t t = 0; t < kMaxColorTargets; ++t) {
        if (bit == (stateBits::Blend0 << t)) {
            uint32_t mask = to.targets[t].writeMask;
            to.targets[t] = from.targets[t];
            to.targets[t].writeMask = mask;
            return;
        }
        if (bit == (stateBits::ColorWrite0 << t)) {
            to.targets[t].writeMask = from.targets[t].writeMask;
            return;
        }
    }
    switch (bit) {
    case stateBits::Depth:
        to.depthTest = from.depthTest;
        to.depthCompare = from.depthCompare;
        to.depthWrite = from.depthWrite;
        break;
    case stateBits::DepthBias:
        to.depthBiasConstant = from.depthBiasConstant;
        to.depthBiasSlope = from.depthBiasSlope;
        break;
    case stateBits::Cull: to.cull = from.cull; break;
    case stateBits::FrontFace: to.frontFace = from.frontFace; break;
    case stateBits::Topology: to.topology = from.topology; break;
    }
}

std::string bitName(uint32_t bit) {
    for (uint32_t t = 0; t < kMaxColorTargets; ++t) {
        if (bit == (stateBits::Blend0 << t)) return "blend (target " + std::to_string(t) + ")";
        if (bit == (stateBits::ColorWrite0 << t)) return "color write (target " + std::to_string(t) + ")";
    }
    switch (bit) {
    case stateBits::Depth: return "depth";
    case stateBits::DepthBias: return "depth bias";
    case stateBits::Cull: return "cull";
    case stateBits::FrontFace: return "front face";
    case stateBits::Topology: return "topology";
    }
    return "state";
}

Stage stageOf(SlangStage s, bool& known) {
    known = true;
    switch (s) {
    case SLANG_STAGE_VERTEX: return Stage::Vertex;
    case SLANG_STAGE_FRAGMENT: return Stage::Fragment;
    case SLANG_STAGE_COMPUTE: return Stage::Compute;
    default: known = false; return Stage::Vertex;
    }
}

// ---------------------------------------------------------------- passes

struct PassInfo {
    std::string technique, pass;
    std::vector<size_t> entries;  // into the entry list, in declaration order
    State state;
};

// Groups entry points into passes and merges their state. Reports every
// problem it finds rather than stopping at the first.
bool groupPasses(const Context& ctx, const std::vector<EntryInfo>& entries, std::vector<PassInfo>& passes) {
    bool ok = true;
    for (size_t i = 0; i < entries.size(); ++i) {
        const EntryInfo& e = entries[i];
        if (!e.passAttribute) {
            ctx.error(err::NoPass, e.line, "entry point '" + e.name + "' has no [Pass(...)]");
            ok = false;
        }
        for (const auto& [tech, pass] : e.passes) {
            auto it = std::find_if(passes.begin(), passes.end(),
                                   [&](const PassInfo& p) { return p.technique == tech && p.pass == pass; });
            if (it == passes.end()) {
                passes.push_back({tech, pass, {}, {}});
                it = passes.end() - 1;
            }
            it->entries.push_back(i);
        }
    }

    for (PassInfo& p : passes) {
        std::string label = "pass " + p.technique + "/" + p.pass;
        const EntryInfo* byStage[kStageCount] = {};
        for (size_t i : p.entries) {
            const EntryInfo& e = entries[i];
            const EntryInfo*& slot = byStage[uint32_t(e.stage)];
            if (slot) {
                ctx.error(err::DuplicateStage, e.line,
                          label + " has two " + toString(e.stage) + " entry points: '" + slot->name + "' and '" +
                              e.name + "'");
                ok = false;
            } else {
                slot = &e;
            }
        }
        const EntryInfo* vs = byStage[uint32_t(Stage::Vertex)];
        const EntryInfo* fs = byStage[uint32_t(Stage::Fragment)];
        const EntryInfo* cs = byStage[uint32_t(Stage::Compute)];
        if (cs && (vs || fs)) {
            ctx.error(err::MixedCompute, cs->line, label + " mixes a compute stage with graphics stages");
            ok = false;
        } else if (!cs && !vs) {
            ctx.error(err::NoVertexStage, fs ? fs->line : 0, label + " has no vertex stage");
            ok = false;
        }

        // Merge state; stages may each state parts of it but must not disagree.
        uint32_t mask = 0;
        const EntryInfo* owner[32] = {};
        for (size_t i : p.entries) {
            const EntryInfo& e = entries[i];
            if (e.stage == Stage::Compute && e.mask) {
                ctx.error(err::StateOnCompute, e.line,
                          "'" + e.name + "': render state attributes on a compute entry point");
                ok = false;
                continue;
            }
            for (uint32_t b = 0; b < 32; ++b) {
                uint32_t bit = 1u << b;
                if (!(e.mask & bit)) continue;
                if (mask & bit) {
                    if (!sameState(p.state, e.state, bit)) {
                        ctx.error(err::StateConflict, e.line,
                                  label + ": " + bitName(bit) + " differs between '" + owner[b]->name + "' and '" +
                                      e.name + "'");
                        ok = false;
                    }
                    continue;
                }
                copyState(p.state, e.state, bit);
                mask |= bit;
                owner[b] = &e;
            }
        }
        p.state.setMask = mask;
    }

    // Techniques contiguous, in order of first appearance.
    std::vector<std::string> order;
    for (const PassInfo& p : passes)
        if (std::find(order.begin(), order.end(), p.technique) == order.end()) order.push_back(p.technique);
    std::stable_sort(passes.begin(), passes.end(), [&](const PassInfo& a, const PassInfo& b) {
        return std::find(order.begin(), order.end(), a.technique) < std::find(order.begin(), order.end(), b.technique);
    });
    return ok;
}

// ---------------------------------------------------------------- cook one pass

struct Cooker {
    Context& ctx;
    slang::ISession* session;
    slang::IModule* module;
    PackageBuilder& b;
    Reflector reflector;
    int metalTarget = -1, wgslTarget = -1;   // session target indices, -1 = not cooked
    std::map<std::string, Range> codeCache;  // identical code stored once

    // WGSL is stored once every pass is cooked: the push constant's group is
    // one past the package's highest, which only the last pass settles.
    struct PendingWgsl {
        size_t stage;  // index into b.stages
        std::string text;
        WgslUsage usage;
    };
    std::vector<PendingWgsl> wgslStages;

    Range storeCode(slang::IBlob* blob) {
        return storeCode(std::string(static_cast<const char*>(blob->getBufferPointer()), blob->getBufferSize()));
    }

    // Places the push constants and stores the WGSL.
    bool finishWgsl() {
        uint32_t group = 0;
        for (const auto& r : b.bindings)
            if (r.wgslGroup != kNone) group = std::max(group, r.wgslGroup + 1);
        bool push = false;
        for (auto& blk : b.blocks)
            if (blk.kind == BlockKind::PushConstant) {
                blk.wgslGroup = group;
                blk.wgslBinding = 0;
                push = true;
            }
        if (push && group >= kWgslGroups) {
            ctx.error(err::Unsupported, 0,
                      "push constants need WGSL group " + std::to_string(group) + ", but WebGPU has " +
                          std::to_string(kWgslGroups) + "; use fewer ParameterBlocks");
            return false;
        }
        // Slang leaves a parameter a pass does not read out of that pass's
        // WGSL. Take its type from a pass that declares it, so one bind group
        // layout serves both passes.
        for (auto& r : b.bindings)
            if (r.wgslType.size == 0 && r.wgslBinding != kNone)
                for (const auto& o : b.bindings)
                    if (o.wgslType.size != 0 && o.name.offset == r.name.offset && o.name.size == r.name.size &&
                        o.wgslGroup == r.wgslGroup && o.wgslBinding == r.wgslBinding) {
                        r.wgslType = o.wgslType;
                        break;
                    }
        for (auto& w : wgslStages) {
            std::string text = patchWgsl(w.text, w.usage, group);
            b.stages[w.stage].code = storeCode(text);
        }
        return true;
    }

    Range storeCode(const std::string& text) {
        auto it = codeCache.find(text);
        if (it != codeCache.end()) return it->second;
        Range r = b.code(std::as_bytes(std::span(text.data(), text.size())));
        codeCache.emplace(text, r);
        return r;
    }

    bool pass(const PassInfo& p, uint32_t techniqueIndex, std::vector<EntryInfo>& entries) {
        std::string label = "pass " + p.technique + "/" + p.pass;
        std::vector<const EntryInfo*> eps;
        for (size_t i : p.entries) eps.push_back(&entries[i]);
        std::sort(eps.begin(), eps.end(), [](auto* x, auto* y) { return x->stage < y->stage; });

        std::vector<slang::IComponentType*> parts{module};
        for (auto* e : eps) parts.push_back(e->ep.get());
        ComPtr<slang::IComponentType> composite, linked;
        ComPtr<slang::IBlob> diag;
        if (SLANG_FAILED(session->createCompositeComponentType(parts.data(), SlangInt(parts.size()),
                                                               composite.writeRef(), diag.writeRef())) ||
            SLANG_FAILED(composite->link(linked.writeRef(), diag.writeRef()))) {
            ctx.error(err::Compile, eps.front()->line, label + ": link failed\n" + blobText(diag));
            return false;
        }
        slang::ProgramLayout* layout = linked->getLayout(0, diag.writeRef());
        if (!layout) {
            ctx.error(err::Compile, eps.front()->line, label + ": no layout\n" + blobText(diag));
            return false;
        }

        PassRec rec;
        rec.name = b.string(p.pass);
        rec.technique = techniqueIndex;
        rec.state = p.state;

        Reflector::PassLayout pl;
        bool ok = reflector.globals(layout, pl);
        slang::ProgramLayout* metalLayout = nullptr;
        if (metalTarget >= 0 && ok) {
            metalLayout = linked->getLayout(metalTarget, diag.writeRef());
            if (!metalLayout) {
                ctx.error(err::Compile, eps.front()->line, label + ": no Metal layout\n" + blobText(diag));
                return false;
            }
            ok = reflector.metal(metalLayout, pl);
        }
        slang::ProgramLayout* wgslLayout = nullptr;
        if (wgslTarget >= 0 && ok) {
            wgslLayout = linked->getLayout(wgslTarget, diag.writeRef());
            if (!wgslLayout) {
                ctx.error(err::Compile, eps.front()->line, label + ": no WGSL layout\n" + blobText(diag));
                return false;
            }
            if (!reflector.wgslCanGenerate(pl)) return false;
            ok = reflector.wgsl(wgslLayout, pl);
        }
        const bool layoutOk = ok;
        rec.pushConstantBlock = pl.pushConstantBlock;

        std::vector<VertexInputRec> inputs;
        std::vector<SpirvUsage> usage;
        rec.stageFirst = uint32_t(b.stages.size());
        for (size_t i = 0; i < eps.size(); ++i) {
            const EntryInfo& e = *eps[i];
            slang::EntryPointReflection* er = layout->getEntryPointByIndex(i);
            const bool uniformsOk = reflector.entryPointUniforms(er, e.line);
            ok = uniformsOk && ok;
            if (e.stage == Stage::Vertex) {
                std::vector<std::string> matrices;
                reflector.vertexInputs(er, inputs, &matrices);
                // Slang gives a matrix input one WGSL location; WGSL allows
                // only scalars and vectors there.
                if (wgslLayout && !matrices.empty()) {
                    for (const auto& m : matrices)
                        ctx.error(err::Unsupported, e.line,
                                  "'" + e.name + "': vertex input '" + m +
                                      "' is a matrix, which WGSL does not allow; use one float4 per row");
                    ok = false;
                    continue;
                }
            }
            if (e.stage == Stage::Fragment) rec.colorTargets = reflector.colorTargets(er);
            if (e.stage == Stage::Compute) {
                SlangUInt size[3] = {1, 1, 1};
                er->getComputeThreadGroupSize(3, size);
                for (int k = 0; k < 3; ++k) rec.threadGroup[k] = uint32_t(size[k]);
            }

            ComPtr<slang::IBlob> code;
            if (SLANG_FAILED(linked->getEntryPointCode(SlangInt(i), 0, code.writeRef(), diag.writeRef())) || !code) {
                ctx.error(err::Compile, e.line, "'" + e.name + "': code generation failed\n" + blobText(diag));
                ok = false;
                continue;
            }
            StageRec s;
            s.stage = e.stage;
            s.target = Target::SpirV;
            s.entryPoint = b.string(e.name);
            s.code = storeCode(code);
            b.stages.push_back(s);

            if (metalLayout) {
                ComPtr<slang::IBlob> msl;
                if (SLANG_FAILED(linked->getEntryPointCode(SlangInt(i), 1, msl.writeRef(), diag.writeRef())) || !msl) {
                    ctx.error(err::Compile, e.line, "'" + e.name + "': Metal code generation failed\n" + blobText(diag));
                    ok = false;
                } else {
                    // Slang renames entry points whose names MSL reserves (main -> main_0).
                    const char* mslName = metalLayout->getEntryPointByIndex(i)->getNameOverride();
                    StageRec m;
                    m.stage = e.stage;
                    m.target = Target::Metal;
                    m.entryPoint = b.string(mslName && *mslName ? mslName : e.name.c_str());
                    m.code = storeCode(msl);
                    b.stages.push_back(m);
                }
            }

            WgslUsage wgslUsage;
            if (wgslLayout) {
                ComPtr<slang::IBlob> wgsl;
                if (SLANG_FAILED(linked->getEntryPointCode(SlangInt(i), wgslTarget, wgsl.writeRef(), diag.writeRef())) ||
                    !wgsl) {
                    ctx.error(err::Compile, e.line, "'" + e.name + "': WGSL code generation failed\n" + blobText(diag));
                    ok = false;
                } else {
                    const char* wgslName = wgslLayout->getEntryPointByIndex(i)->getNameOverride();
                    StageRec w;
                    w.stage = e.stage;
                    w.target = Target::Wgsl;
                    w.entryPoint = b.string(wgslName && *wgslName ? wgslName : e.name.c_str());
                    PendingWgsl pending{b.stages.size(),
                                        std::string(static_cast<const char*>(wgsl->getBufferPointer()),
                                                    wgsl->getBufferSize()),
                                        {}};
                    if (e.stage == Stage::Vertex &&
                        !fixWgslVertexLocations(pending.text, wgslName && *wgslName ? wgslName : e.name, inputs)) {
                        ctx.error(err::Internal, e.line,
                                  "'" + e.name + "': the generated WGSL's vertex inputs do not match reflection");
                        ok = false;
                    }
                    pending.usage = scanWgsl(pending.text);
                    wgslUsage = pending.usage;
                    if (!wgslUsage.valid) {
                        ctx.error(err::Internal, e.line, "'" + e.name + "': generated WGSL could not be read");
                        ok = false;
                    }
                    b.stages.push_back(w);
                    wgslStages.push_back(std::move(pending));
                }
            }

            std::span<const uint32_t> words(static_cast<const uint32_t*>(code->getBufferPointer()),
                                            code->getBufferSize() / 4);
            SpirvUsage u = scanSpirv(words);
            if (!u.valid) {
                ctx.error(err::Internal, e.line, "'" + e.name + "': generated SPIR-V could not be read");
                ok = false;
            }
            for (auto& br : pl.bindings)
                if (u.bindings.count({br.set, br.binding})) br.stageMask |= stageBit(e.stage);
            if (u.pushConstants) rec.pushConstantStages |= stageBit(e.stage);
            // Every binding in the code must be one reflection reported. (After
            // a layout error the walk is incomplete, so skip the check.)
            for (auto [set, binding] : u.bindings) {
                if (!layoutOk) break;
                bool found = std::any_of(pl.bindings.begin(), pl.bindings.end(),
                                         [&](const BindingRec& r) { return r.set == set && r.binding == binding; });
                if (!found) {
                    ctx.error(err::Internal, e.line,
                              "'" + e.name + "': code uses set " + std::to_string(set) + " binding " +
                                  std::to_string(binding) + ", which reflection did not report");
                    ok = false;
                }
            }
            // The same for WGSL, whose numbers differ from SPIR-V's. Slang
            // drops unused globals per target, so the stages are unioned.
            for (const auto& [slot, type] : wgslUsage.bindings) {
                if (!layoutOk || !uniformsOk) break;
                auto [group, binding] = slot;
                auto it = std::find_if(pl.bindings.begin(), pl.bindings.end(), [&](const BindingRec& r) {
                    return r.wgslGroup == group && r.wgslBinding == binding;
                });
                if (it != pl.bindings.end()) {
                    it->stageMask |= stageBit(e.stage);
                    if (it->wgslType.size == 0) {
                        it->wgslType = b.string(type);
                    } else if (b.str(it->wgslType) != type) {
                        ctx.error(err::Internal, e.line,
                                  "'" + e.name + "': WGSL declares '" + std::string(b.str(it->name)) + "' as " + type +
                                      ", another stage as " + std::string(b.str(it->wgslType)));
                        ok = false;
                    }
                    continue;
                }
                ctx.error(err::Internal, e.line,
                          "'" + e.name + "': WGSL uses group " + std::to_string(group) + " binding " +
                              std::to_string(binding) + ", which reflection did not report");
                ok = false;
            }
            if (wgslUsage.pushConstantLine != std::string_view::npos) {
                if (rec.pushConstantBlock == kNone) {
                    ctx.error(err::Internal, e.line, "'" + e.name + "': WGSL has a push constant reflection did not report");
                    ok = false;
                }
                rec.pushConstantStages |= stageBit(e.stage);
            }
        }
        rec.stageCount = uint32_t(b.stages.size()) - rec.stageFirst;

        // Two names on one slot would mean the walk above is wrong.
        for (size_t i = 0; i < pl.bindings.size(); ++i)
            for (size_t j = i + 1; j < pl.bindings.size(); ++j)
                if (pl.bindings[i].set == pl.bindings[j].set && pl.bindings[i].binding == pl.bindings[j].binding) {
                    ctx.error(err::Internal, eps.front()->line,
                              label + ": two parameters share set " + std::to_string(pl.bindings[i].set) +
                                  " binding " + std::to_string(pl.bindings[i].binding));
                    ok = false;
                }
        if (wgslLayout)
            for (size_t i = 0; i < pl.bindings.size(); ++i)
                for (size_t j = i + 1; j < pl.bindings.size(); ++j)
                    if (pl.bindings[i].wgslGroup == pl.bindings[j].wgslGroup &&
                        pl.bindings[i].wgslBinding == pl.bindings[j].wgslBinding) {
                        ctx.error(err::Internal, eps.front()->line,
                                  label + ": two parameters share WGSL group " + std::to_string(pl.bindings[i].wgslGroup) +
                                      " binding " + std::to_string(pl.bindings[i].wgslBinding));
                        ok = false;
                    }

        // Blend and color write must name a target the fragment stage writes.
        for (uint32_t t = 0; t < kMaxColorTargets; ++t) {
            uint32_t bits = (stateBits::Blend0 | stateBits::ColorWrite0) << t;
            if ((p.state.setMask & bits) && t >= rec.colorTargets) {
                ctx.error(err::BadTarget, eps.back()->line,
                          label + ": blend or color write for target " + std::to_string(t) + ", but the pass writes " +
                              std::to_string(rec.colorTargets) + " color target(s)");
                ok = false;
            }
        }

        for (const auto& br : pl.bindings)
            if (br.set >= kMaxDescriptorSets) {
                ctx.error(err::Unsupported, eps.front()->line,
                          label + ": a parameter is in set " + std::to_string(br.set) + " binding " + std::to_string(br.binding) +
                              "; sets go up to " + std::to_string(kMaxDescriptorSets - 1));
                ok = false;
            }

        // Samplers per stage (Metal's limit; the strictest of the targets).
        for (uint32_t st = 0; st < kStageCount; ++st) {
            uint32_t n = 0;
            for (const auto& br : pl.bindings)
                if ((br.stageMask & (1u << st)) &&
                    (br.kind == BindingKind::Sampler || br.kind == BindingKind::CombinedTextureSampler))
                    n += br.count ? br.count : 1;
            if (n > kMaxSamplersPerStage) {
                ctx.error(err::TooManySamplers, eps.front()->line,
                          label + ": " + std::to_string(n) + " samplers in the " + toString(Stage(st)) +
                              " stage; the limit is " + std::to_string(kMaxSamplersPerStage));
                ok = false;
            }
        }

        std::sort(pl.bindings.begin(), pl.bindings.end(), [](const BindingRec& x, const BindingRec& y) {
            return x.set != y.set ? x.set < y.set : x.binding < y.binding;
        });
        rec.bindingFirst = uint32_t(b.bindings.size());
        rec.bindingCount = uint32_t(pl.bindings.size());
        b.bindings.insert(b.bindings.end(), pl.bindings.begin(), pl.bindings.end());
        rec.vertexInputFirst = uint32_t(b.vertexInputs.size());
        rec.vertexInputCount = uint32_t(inputs.size());
        b.vertexInputs.insert(b.vertexInputs.end(), inputs.begin(), inputs.end());
        b.passes.push_back(rec);
        return ok;
    }
};

}  // namespace
}  // namespace detail

std::string slangHeaderVersion() {
#ifdef SLANG_TAG_VERSION
    return SLANG_TAG_VERSION;
#else
    return {};
#endif
}

std::string slangLoadedVersion() {
    const char* tag = spGetBuildTagString();
    return tag ? tag : "";
}

bool slangVersionsMatch(std::string* detail) {
    const std::string built = slangHeaderVersion(), loaded = slangLoadedVersion();
    // The build tag can carry a prefix or suffix ("v2026.17", "2026.17-dirty").
    const bool ok = built.empty() || loaded.find(built) != std::string::npos;
    if (detail)
        *detail = "built against Slang " + (built.empty() ? std::string("(unknown)") : built) +
                  ", loaded " + (loaded.empty() ? std::string("(no build tag)") : loaded);
    return ok;
}

CookResult cook(const CookOptions& options) {
    using namespace detail;
    // One cook at a time per process: the Slang global session is shared and
    // not thread-safe, and sfx::Reloader cooks on its own thread.
    static std::mutex cookMutex;
    std::lock_guard cookLock(cookMutex);
    CookResult result;
    Context ctx;
    ctx.path = options.path;
    ctx.errors = &result.errors;

    if (!options.source.empty()) {
        ctx.source = options.source;
    } else {
        std::ifstream f(options.path, std::ios::binary);
        if (!f) {
            ctx.error(err::CannotRead, 0, "cannot read " + options.path);
            return result;
        }
        std::ostringstream ss;
        ss << f.rdbuf();
        ctx.source = ss.str();
    }

    slang::IGlobalSession* global = globalSession();
    if (!global) {
        ctx.error(err::Internal, 0, "could not create a Slang session");
        return result;
    }
    if (options.targets >> kTargetCount) {
        ctx.error(err::Internal, 0, "unknown code target bits " + std::to_string(options.targets));
        return result;
    }
    // Targets besides SPIR-V, in session order after it.
    std::vector<Target> extra;
    for (Target t : {Target::Metal, Target::Wgsl})
        if (options.targets & targetBit(t)) extra.push_back(t);
    auto targetDesc = [&](Target t) {
        slang::TargetDesc d = {};
        d.format = t == Target::SpirV ? SLANG_SPIRV : t == Target::Metal ? SLANG_METAL : SLANG_WGSL;
        if (t == Target::SpirV) d.profile = global->findProfile("spirv_1_3");
        return d;
    };
    std::vector<slang::TargetDesc> targets;

    std::vector<slang::CompilerOptionEntry> compilerOptions;
    {
        slang::CompilerOptionEntry e;
        e.name = slang::CompilerOptionName::VulkanUseEntryPointName;
        e.value.kind = slang::CompilerOptionValueKind::Int;
        e.value.intValue0 = 1;
        compilerOptions.push_back(e);
        // Unknown attributes are a warning in Slang; a misspelt [Blnd] must not
        // silently drop state.
        e = {};
        e.name = slang::CompilerOptionName::WarningsAsErrors;
        e.value.kind = slang::CompilerOptionValueKind::String;
        e.value.stringValue0 = "31000";
        compilerOptions.push_back(e);
        e = {};
        e.name = slang::CompilerOptionName::Optimization;
        e.value.kind = slang::CompilerOptionValueKind::Int;
        e.value.intValue0 = std::clamp(options.optimization, 0, 3);
        compilerOptions.push_back(e);
    }

    std::vector<std::string> paths;
    fs::path sourcePath(options.path);
    if (sourcePath.has_parent_path()) paths.push_back(sourcePath.parent_path().string());
    for (const auto& d : options.includeDirs) paths.push_back(d);
    paths.push_back(options.sfxModuleDir.empty() ? SFX_DEFAULT_MODULE_DIR : options.sfxModuleDir);
    std::vector<const char*> pathPtrs;
    for (const auto& p : paths) pathPtrs.push_back(p.c_str());

    std::vector<slang::PreprocessorMacroDesc> macros;
    for (const auto& [name, value] : options.defines) macros.push_back({name.c_str(), value.c_str()});

    slang::SessionDesc sd = {};
    sd.searchPaths = pathPtrs.data();
    sd.searchPathCount = SlangInt(pathPtrs.size());
    sd.preprocessorMacros = macros.data();
    sd.preprocessorMacroCount = SlangInt(macros.size());
    sd.compilerOptionEntries = compilerOptions.data();
    sd.compilerOptionEntryCount = uint32_t(compilerOptions.size());
    sd.defaultMatrixLayoutMode = options.columnMajor ? SLANG_MATRIX_LAYOUT_COLUMN_MAJOR : SLANG_MATRIX_LAYOUT_ROW_MAJOR;

    std::string moduleName = sourcePath.stem().string();
    if (moduleName.empty()) moduleName = "effect";
    ComPtr<slang::ISession> session;
    slang::IModule* module = nullptr;
    std::string diagText;
    auto load = [&](const std::vector<Target>& with) {
        targets.assign(1, targetDesc(Target::SpirV));
        for (Target t : with) targets.push_back(targetDesc(t));
        sd.targets = targets.data();
        sd.targetCount = SlangInt(targets.size());
        session = nullptr;
        if (SLANG_FAILED(global->createSession(sd, session.writeRef()))) return false;
        ComPtr<slang::IBlob> diag;
        module = session->loadModuleFromSourceString(moduleName.c_str(), options.path.c_str(), ctx.source.c_str(),
                                                     diag.writeRef());
        diagText = blobText(diag);
        return true;
    };
    if (!load(extra)) {
        ctx.error(err::Internal, 0, "could not create a Slang session");
        return result;
    }
    // Slang checks every target while loading. When only Metal or WGSL fails,
    // cook the SPIR-V side anyway: its checks (an unsupported stage, say)
    // explain the problem better, and the other target's error is reported
    // if they pass.
    std::string targetErrors;
    if (!module && !extra.empty()) {
        std::string allDiag = diagText;
        std::vector<Target> working;
        for (Target t : extra) {
            if (!load({t})) {
                ctx.error(err::Internal, 0, "could not create a Slang session");
                return result;
            }
            if (module) working.push_back(t);
            else targetErrors += std::string(t == Target::Metal ? "Metal: " : "WGSL: ") + diagText;
        }
        if (!load(working)) {
            ctx.error(err::Internal, 0, "could not create a Slang session");
            return result;
        }
        if (module) extra = working;
        else diagText = std::move(allDiag), targetErrors.clear();
    }
    if (!module) {
        bool unknownAttribute = diagText.find("31000") != std::string::npos;
        ctx.error(unknownAttribute ? err::UnknownAttribute : err::Compile, slangLine(diagText), diagText);
        return result;
    }
    if (!diagText.empty()) result.warnings.push_back(diagText);

    for (SlangInt32 i = 0; i < module->getDependencyFileCount(); ++i)
        if (const char* dep = module->getDependencyFilePath(i)) result.dependencies.push_back(dep);

    // Entry points and their attributes.
    std::vector<EntryInfo> entries;
    std::vector<std::string> entryNames;  // including rejected ones
    bool ok = true;
    for (SlangInt32 i = 0; i < module->getDefinedEntryPointCount(); ++i) {
        EntryInfo e;
        module->getDefinedEntryPoint(i, e.ep.writeRef());
        slang::FunctionReflection* f = e.ep->getFunctionReflection();
        e.name = f->getName();
        entryNames.push_back(e.name);
        e.line = ctx.lineOf(e.name, true);
        bool known = false;
        slang::ProgramLayout* epLayout = e.ep->getLayout();
        if (epLayout && epLayout->getEntryPointCount() > 0)
            e.stage = stageOf(epLayout->getEntryPointByIndex(0)->getStage(), known);
        if (!known) {
            ctx.error(err::Unsupported, e.line, "'" + e.name + "': only vertex, fragment and compute stages are supported");
            ok = false;
            continue;
        }
        ok = readAttributes(ctx, e, f) && ok;
        entries.push_back(std::move(e));
    }

    // [Pass] on a function Slang does not treat as an entry point (no
    // [shader(...)]) would otherwise be dropped without a word.
    std::function<void(slang::DeclReflection*)> findStray = [&](slang::DeclReflection* d) {
        for (unsigned i = 0; i < d->getChildrenCount(); ++i) {
            slang::DeclReflection* c = d->getChild(i);
            if (c->getKind() == slang::DeclReflection::Kind::Namespace) {
                findStray(c);
                continue;
            }
            if (c->getKind() != slang::DeclReflection::Kind::Func) continue;
            slang::FunctionReflection* f = c->asFunction();
            const char* name = f ? f->getName() : nullptr;
            if (!name || std::find(entryNames.begin(), entryNames.end(), name) != entryNames.end())
                continue;
            for (unsigned a = 0; a < f->getUserAttributeCount(); ++a) {
                if (std::string_view(f->getUserAttributeByIndex(a)->getName()) != "Pass") continue;
                ctx.error(err::NotEntryPoint, ctx.lineOf(name, true),
                          std::string("'") + name + "' has [Pass] but no [shader(\"vertex\")], [shader(\"fragment\")] or [shader(\"compute\")]");
                ok = false;
                break;
            }
        }
    };
    if (slang::DeclReflection* root = module->getModuleReflection()) findStray(root);

    std::vector<PassInfo> passes;
    ok = groupPasses(ctx, entries, passes) && ok;
    if (!ok) return result;
    if (passes.empty()) {
        ctx.error(err::NoPasses, 1, "no passes: mark entry points with [shader(...)] and [Pass(...)]");
        return result;
    }

    PackageBuilder b;
    b.source = b.string(sourcePath.filename().string());
    b.targetMask = targetBit(Target::SpirV);
    Cooker cooker{ctx, session.get(), module, b, Reflector(b, ctx), -1, -1, {}, {}};
    for (size_t i = 0; i < extra.size(); ++i) {
        b.targetMask |= targetBit(extra[i]);
        (extra[i] == Target::Metal ? cooker.metalTarget : cooker.wgslTarget) = int(i + 1);
    }
    for (size_t i = 0; i < passes.size(); ++i) {
        const PassInfo& p = passes[i];
        // New technique when the name changes (passes are grouped by technique).
        if (i == 0 || passes[i - 1].technique != p.technique) {
            TechniqueRec t;
            t.name = b.string(p.technique);
            t.passFirst = uint32_t(b.passes.size());
            b.techniques.push_back(t);
        }
        ok = cooker.pass(p, uint32_t(b.techniques.size() - 1), entries) && ok;
        b.techniques.back().passCount = uint32_t(b.passes.size()) - b.techniques.back().passFirst;
    }
    if (ok && cooker.wgslTarget >= 0) ok = cooker.finishWgsl();
    if (!ok || ctx.failed()) return result;
    if (!targetErrors.empty()) {
        ctx.error(err::Compile, slangLine(targetErrors), targetErrors);
        return result;
    }

    result.package = b.finish();
    result.ok = true;
    return result;
}

}  // namespace sfx
