#pragma once

// Where in the game's memory a kernel finds the textures it does not name among its arguments (MACHLATOR_GPU_DETAIL).
//
// Metal Shader Converter (DXIL -> AIR) gives a kernel one buffer, the top-level argument buffer, with the addresses of
// descriptor tables in it; the texture is a number in a 24-byte entry of such a table, and the function's metadata says nothing
// of it. So the instructions are read instead: each texture function's first argument is followed back to the loads and the
// sums it comes from, down to the address of a bound buffer. A dispatch then asks the same loads of the memory as it is when the
// command buffer is committed (the game writes its tables until then).
//
// What depends on the thread, on a branch or on scratch memory is not followed: it is counted (`open`), never guessed.
//
// No Vulkan here: tests/test_metal_logic/kernel_paths_test.cpp. metal_runtime*: not a part of the translator.

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

#include "../../core/gpu_detail.hpp"
#include "air_module.hpp"

namespace machlator::gfx::metal {

struct KernelPaths {
    struct Node {
        enum Op : uint8_t { kConst, kBuffer, kLoad, kAdd, kMul, kShl, kShr, kOr, kAnd, kSext };
        Op op = kConst;
        uint32_t a = 0, b = 0;  // earlier nodes; kBuffer: a = its index; kLoad: b = bytes, 8 at most; kSext: b = bits
        uint64_t v = 0;         // kConst
        bool operator==(const Node&) const = default;
    };
    struct Image {
        uint32_t node = 0;  // the number of the texture
        perf::DetailImage::Access access = perf::DetailImage::kRead;
    };
    struct Input {
        uint32_t node = 0;   // an address
        uint32_t bytes = 0;  // what is read there; 0: the address is what is known, the place behind it depends on the thread
    };
    static constexpr size_t kMaxNodes = 4096, kMaxImages = 64, kMaxInputs = 512;
    std::vector<Node> nodes;  // operands before what uses them
    std::vector<Image> images;
    std::vector<Input> inputs;    // the other memory it reads or writes, as far as the way to it is known
    std::vector<uint32_t> buffers;  // the bound buffers the nodes begin at
    uint32_t open = 0;            // textures whose way is not known
    bool loose = false;           // memory whose way is not known: nothing says that two dispatches are the same
    bool writes = false;          // it writes buffers
};

namespace kernel_paths_detail {
constexpr uint32_t kNone = UINT32_MAX;

struct Walker {
    const air::AirModule& m;
    KernelPaths& out;
    std::vector<uint32_t> def;  // value -> instruction
    enum class Kind : uint8_t { kOpen, kNode, kArgument, kLocal };  // kArgument: a texture among the arguments
    struct Way {
        Kind kind = Kind::kOpen;
        uint32_t node = 0;
    };
    std::unordered_map<uint32_t, Way> ways;

    explicit Walker(const air::AirModule& mod, KernelPaths& o) : m(mod), out(o), def(mod.values.size(), kNone) {
        for (uint32_t i = 0; i < m.insts.size(); ++i) {
            if (m.insts[i].val_idx < def.size()) def[m.insts[i].val_idx] = i;
        }
    }

    uint32_t put(const KernelPaths::Node& n) {
        for (uint32_t i = 0; i < out.nodes.size(); ++i) {
            if (out.nodes[i] == n) return i;
        }
        if (out.nodes.size() >= KernelPaths::kMaxNodes) return kNone;
        out.nodes.push_back(n);
        return static_cast<uint32_t>(out.nodes.size() - 1);
    }
    uint32_t number(uint64_t v) { return put({KernelPaths::Node::kConst, 0, 0, v}); }
    static Way way(uint32_t node) { return node == kNone ? Way{} : Way{Kind::kNode, node}; }
    Way both(KernelPaths::Node::Op op, uint32_t a, uint32_t b) {
        if (a == kNone || b == kNone) return {};
        const KernelPaths::Node &x = out.nodes[a], &y = out.nodes[b];
        if (y.op == KernelPaths::Node::kConst && y.v == 0 && op == KernelPaths::Node::kAdd) return way(a);
        if (x.op == KernelPaths::Node::kConst && y.op == KernelPaths::Node::kConst) return way(number(apply(op, x.v, y.v)));
        return way(put({op, a, b, 0}));
    }
    static uint64_t apply(KernelPaths::Node::Op op, uint64_t a, uint64_t b) {
        using N = KernelPaths::Node;
        switch (op) {
            case N::kAdd: return a + b;
            case N::kMul: return a * b;
            case N::kShl: return b < 64 ? a << b : 0;
            case N::kShr: return b < 64 ? a >> b : 0;
            case N::kOr: return a | b;
            case N::kAnd: return a & b;
            default: return 0;
        }
    }
    uint32_t bits_of(uint32_t type) const {
        if (type >= m.types.size()) return 0;
        const air::AirType& t = m.types[type];
        return t.kind == air::AirType::Int ? t.bits : t.kind == air::AirType::Bool ? 1 : t.kind == air::AirType::Pointer ? 64 : 0;
    }
    Way narrowed(Way w, uint32_t bits) {
        if (w.kind != Kind::kNode || bits >= 64) return w;
        return both(KernelPaths::Node::kAnd, w.node, number((1ULL << bits) - 1));
    }
    Way extended(Way w, uint32_t bits) {
        if (w.kind != Kind::kNode || bits == 0 || bits >= 64) return w;
        const KernelPaths::Node& n = out.nodes[w.node];
        if (n.op == KernelPaths::Node::kConst) return way(number(static_cast<uint64_t>(static_cast<int64_t>(n.v << (64 - bits)) >> (64 - bits))));
        return way(put({KernelPaths::Node::kSext, w.node, bits, 0}));
    }

    // base + the steps of a GEP. `steps`: values, the first counts whole elements of type `type`.
    template <class Steps>
    Way steps(Way base, uint32_t type, const Steps& args, size_t from, int depth) {
        if (base.kind != Kind::kNode) return base;
        for (size_t i = from; i < args.size(); ++i) {
            uint64_t stride;
            if (i == from) {
                stride = air::air_type_byte_size(m, type);
            } else {
                if (type >= m.types.size()) return {};
                const air::AirType& t = m.types[type];
                if (t.kind == air::AirType::Struct) {
                    const air::AirValue* const c = args[i] < m.values.size() ? &m.values[args[i]] : nullptr;
                    if (!c || c->kind != air::AirValue::Const || c->ce_rec_code || c->u_val >= t.elems.size()) return {};
                    const uint32_t field = c->is_null ? 0 : static_cast<uint32_t>(c->u_val);
                    base = both(KernelPaths::Node::kAdd, base.node, number(air::air_struct_field_offset(m, type, field)));
                    if (base.kind != Kind::kNode) return {};
                    type = t.elems[field];
                    continue;
                }
                if ((t.kind != air::AirType::Array && t.kind != air::AirType::Vector) || t.elems.empty()) return {};
                type = t.elems[0];
                stride = air::air_type_byte_size(m, type);
            }
            Way at = follow(args[i], depth + 1);
            if (at.kind != Kind::kNode) return {};
            at = extended(at, args[i] < m.values.size() ? bits_of(m.values[args[i]].type_id) : 64);
            if (at.kind != Kind::kNode) return {};
            at = both(KernelPaths::Node::kMul, at.node, number(stride));
            if (at.kind != Kind::kNode) return {};
            base = both(KernelPaths::Node::kAdd, base.node, at.node);
            if (base.kind != Kind::kNode) return {};
        }
        return base;
    }

    Way follow(uint32_t v, int depth = 0) {
        if (v >= m.values.size() || depth > 200) return {};
        if (const auto it = ways.find(v); it != ways.end()) return it->second;
        ways[v] = {};  // a value that depends on itself (a loop) is open
        const Way w = found(v, depth);
        return ways[v] = w;
    }
    Way found(uint32_t v, int depth) {
        const air::AirValue& a = m.values[v];
        if (a.kind == air::AirValue::Global) return {Kind::kLocal, 0};
        if (a.kind == air::AirValue::Param) {
            for (const air::AirParamMeta& p : m.param_meta) {
                if (p.arg_idx != a.param_idx) continue;
                if (p.semantic == "air.texture") return {Kind::kArgument, 0};
                if (p.semantic != "air.buffer" && p.semantic != "air.indirect_buffer") return {};
                if (p.location_idx >= 32 || a.type_id >= m.types.size() || m.types[a.type_id].kind != air::AirType::Pointer) return {};
                if (m.types[a.type_id].addrspace == 3) return {Kind::kLocal, 0};
                if (std::find(out.buffers.begin(), out.buffers.end(), p.location_idx) == out.buffers.end()) out.buffers.push_back(p.location_idx);
                return way(put({KernelPaths::Node::kBuffer, p.location_idx, 0, 0}));
            }
            return {};
        }
        if (a.kind == air::AirValue::Const) {
            if (a.is_undef) return {};
            if (a.ce_rec_code == 11 && !a.elems.empty()) return follow(a.elems[0], depth + 1);
            if ((a.ce_rec_code == 12 || a.ce_rec_code == 20) && !a.elems.empty()) return steps(follow(a.elems[0], depth + 1), a.ce_src_elem_ty, a.elems, 1, depth);
            if (a.ce_rec_code || !bits_of(a.type_id)) return {};
            const uint32_t bits = bits_of(a.type_id);
            return way(number(a.is_null ? 0 : bits < 64 ? a.u_val & ((1ULL << bits) - 1) : a.u_val));
        }
        const uint32_t at = def[v];
        if (at == kNone) return {};
        const air::AirInst& in = m.insts[at];
        switch (in.rec_code) {
            case 2: {  // integer sums; the bits above the type's are cut off
                using N = KernelPaths::Node;
                const uint32_t bits = bits_of(in.explicit_type);
                if (in.args.size() < 2 || bits == 0) return {};
                N::Op op;
                switch (in.op_kind) {
                    case 0: op = N::kAdd; break;
                    case 2: op = N::kMul; break;
                    case 7: op = N::kShl; break;
                    case 8: op = N::kShr; break;
                    case 10: op = N::kAnd; break;
                    case 11: op = N::kOr; break;
                    default: return {};
                }
                const Way x = follow(in.args[0], depth + 1), y = follow(in.args[1], depth + 1);
                if (x.kind != Kind::kNode || y.kind != Kind::kNode) return {};
                return narrowed(both(op, x.node, y.node), bits);
            }
            case 3: {  // trunc 0, zext 1, sext 2, ptrtoint 9, inttoptr 10, bitcast 11, addrspacecast 12
                if (in.args.empty()) return {};
                const uint32_t to = bits_of(in.explicit_type), from = bits_of(m.values[in.args[0]].type_id);
                const Way x = follow(in.args[0], depth + 1);
                if (in.op_kind == 0) return narrowed(x, to);
                if (in.op_kind == 2) return narrowed(extended(x, from), to);
                return in.op_kind == 1 || (in.op_kind >= 9 && in.op_kind <= 12) ? x : Way{};
            }
            case 58: return in.args.empty() ? Way{} : follow(in.args[0], depth + 1);  // freeze
            case 19: return {Kind::kLocal, 0};                                            // alloca
            case 43: return in.args.empty() ? Way{} : steps(follow(in.args[0], depth + 1), in.explicit_type, in.args, 1, depth);
            case 20: {
                if (in.args.empty()) return {};
                const Way p = follow(in.args[0], depth + 1);
                if (p.kind == Kind::kArgument) return p;  // of an array of textures among the arguments
                const uint32_t bits = bits_of(in.explicit_type);
                if (p.kind != Kind::kNode || (bits != 64 && bits != 32 && bits != 16 && bits != 8)) return {};
                return way(put({KernelPaths::Node::kLoad, p.node, bits / 8, 0}));
            }
            default: return {};
        }
    }
    // The nearest known address a pointer is counted from.
    Way start_of(uint32_t v) {
        for (int i = 0; i < 64; ++i) {
            const Way w = follow(v);
            if (w.kind != Kind::kOpen || v >= def.size() || def[v] == kNone) return w;
            const air::AirInst& in = m.insts[def[v]];
            if (in.args.empty() || (in.rec_code != 43 && !(in.rec_code == 3 && in.op_kind >= 11))) return {};
            v = in.args[0];
        }
        return {};
    }
    void memory(uint32_t pointer, uint64_t bytes, bool write) {
        const Way w = follow(pointer);
        if (w.kind == Kind::kLocal || w.kind == Kind::kArgument) return;
        const Way from = w.kind == Kind::kNode ? w : start_of(pointer);
        if (from.kind == Kind::kLocal) return;
        out.writes |= write;
        if (from.kind != Kind::kNode) return void(out.loose = true);
        const KernelPaths::Input i{from.node, w.kind == Kind::kNode && !write && bytes <= 256 ? static_cast<uint32_t>(bytes) : 0};
        for (const KernelPaths::Input& o : out.inputs) {
            if (o.node == i.node && o.bytes == i.bytes) return;
        }
        if (out.inputs.size() >= KernelPaths::kMaxInputs) return void(out.loose = true);
        out.inputs.push_back(i);
    }
};

// What a function of the AIR library does to the texture that is its first argument. False: nothing (its size, a fence).
inline bool texture_access(const std::string& name, perf::DetailImage::Access& access) {
    using Image = perf::DetailImage;
    const auto starts = [&name](const char* s) { return name.rfind(s, 0) == 0; };
    if (starts("air.write_texture")) return access = Image::kWrite, true;
    if (starts("air.atomic_") && name.find("_explicit_texture") != std::string::npos) return access = Image::kReadWrite, true;
    if (starts("air.read_texture") || starts("air.read_depth") || starts("air.sample_texture") || starts("air.sample_depth") ||
        starts("air.sample_compare") || starts("air.gather_texture") || starts("air.gather_depth") || starts("air.gather_compare")) {
        return access = Image::kRead, true;
    }
    return false;
}
}  // namespace kernel_paths_detail

inline KernelPaths kernel_paths(const air::AirModule& m) {
    using namespace kernel_paths_detail;
    KernelPaths out;
    Walker w(m, out);
    std::unordered_map<uint32_t, bool> open;  // by value: one texture used twice is one
    for (const air::AirInst& in : m.insts) {
        if (in.rec_code == 20 && !in.args.empty()) {
            w.memory(in.args[0], air::air_type_byte_size(m, in.explicit_type), false);
        } else if ((in.rec_code == 44 || in.rec_code == 24) && !in.args.empty()) {
            w.memory(in.args[0], 0, true);
        } else if (in.rec_code == 34 && in.callee_val_idx < m.values.size()) {
            const std::string& name = m.values[in.callee_val_idx].name;
            perf::DetailImage::Access access;
            if (in.args.empty()) continue;
            if (!texture_access(name, access)) {
                // Atomics on memory, and whatever else takes a pointer into it.
                for (const uint32_t a : in.args) {
                    if (a >= m.values.size() || m.values[a].type_id >= m.types.size()) continue;
                    const air::AirType& t = m.types[m.values[a].type_id];
                    if (t.kind != air::AirType::Pointer || (t.addrspace != 1 && t.addrspace != 2)) continue;
                    if (name.rfind("air.atomic", 0) == 0) w.memory(a, 0, true);
                    else if (name.find("_texture") == std::string::npos && name.find("_depth") == std::string::npos && name.find("sampler") == std::string::npos &&
                             name.rfind("llvm.", 0) != 0) out.loose = true;
                }
                continue;
            }
            const Walker::Way t = w.follow(in.args[0]);
            if (t.kind == Walker::Kind::kArgument) continue;
            if (t.kind != Walker::Kind::kNode) {
                open.emplace(in.args[0], true);
                continue;
            }
            const auto same = std::find_if(out.images.begin(), out.images.end(), [&t](const auto& i) { return i.node == t.node; });
            if (same != out.images.end()) {
                if (same->access != access) same->access = perf::DetailImage::kReadWrite;
            } else if (out.images.size() < KernelPaths::kMaxImages) {
                out.images.push_back({t.node, access});
            } else {
                open.emplace(in.args[0], true);
            }
        }
    }
    out.open = static_cast<uint32_t>(open.size());
    // An address or a texture's number that was itself loaded: what lies behind it counts, not in which copy of the table it
    // stood. The game gives every dispatch a new place for the same constants.
    std::vector<uint8_t> on_the_way(out.nodes.size());
    for (const KernelPaths::Image& i : out.images) on_the_way[i.node] = 1;
    for (const KernelPaths::Input& i : out.inputs) on_the_way[i.node] = 1;
    for (size_t i = out.nodes.size(); i-- > 0;) {
        const KernelPaths::Node& n = out.nodes[i];
        if (!on_the_way[i] || n.op == KernelPaths::Node::kConst || n.op == KernelPaths::Node::kBuffer) continue;
        on_the_way[n.a] = 1;
        if (n.op != KernelPaths::Node::kLoad && n.op != KernelPaths::Node::kSext) on_the_way[n.b] = 1;
    }
    std::erase_if(out.inputs, [&](const KernelPaths::Input& in) {
        if (in.bytes != 8) return false;
        const auto load = std::find(out.nodes.begin(), out.nodes.end(), KernelPaths::Node{KernelPaths::Node::kLoad, in.node, 8, 0});
        return load != out.nodes.end() && on_the_way[static_cast<size_t>(load - out.nodes.begin())];
    });
    return out;
}

// What the ways lead to for one dispatch.
struct KernelFound {
    enum State : uint8_t { kId, kEmpty, kUnread };  // kEmpty: the entry is zero; kUnread: memory the CPU cannot look at
    struct Image {
        uint64_t id = 0;
        perf::DetailImage::Access access = perf::DetailImage::kRead;
        State state = kUnread;
    };
    std::vector<Image> images;
    uint64_t inputs = 0;       // a number for all the memory it was given
    bool inputs_known = false;  // ... all of it could be read
};

// `buffers`: the address bound at each index. `read(address, to, bytes)`: false when it cannot.
template <class Read>
KernelFound find_images(const KernelPaths& p, const uint64_t (&buffers)[32], const Read& read) {
    using N = KernelPaths::Node;
    std::vector<uint64_t> v(p.nodes.size());
    std::vector<uint8_t> known(p.nodes.size());
    for (size_t i = 0; i < p.nodes.size(); ++i) {
        const N& n = p.nodes[i];
        switch (n.op) {
            case N::kConst: v[i] = n.v, known[i] = 1; break;
            case N::kBuffer: v[i] = buffers[n.a & 31], known[i] = v[i] != 0; break;
            case N::kLoad: known[i] = known[n.a] && v[n.a] != 0 && read(v[n.a], &v[i], n.b); break;
            case N::kSext: v[i] = static_cast<uint64_t>(static_cast<int64_t>(v[n.a] << (64 - n.b)) >> (64 - n.b)), known[i] = known[n.a]; break;
            default: v[i] = kernel_paths_detail::Walker::apply(n.op, v[n.a], v[n.b]), known[i] = known[n.a] && known[n.b]; break;
        }
    }
    KernelFound out;
    for (const KernelPaths::Image& i : p.images) {
        out.images.push_back({known[i.node] ? v[i.node] : 0, i.access, !known[i.node] ? KernelFound::kUnread : v[i.node] ? KernelFound::kId : KernelFound::kEmpty});
    }
    uint64_t h = 1469598103934665603ULL;
    const auto mix = [&h](uint64_t x) { h = (h ^ x) * 1099511628211ULL, h ^= h >> 29; };
    out.inputs_known = !p.loose;
    for (const KernelPaths::Input& i : p.inputs) {
        uint8_t bytes[256];
        if (!known[i.node] || (i.bytes && !read(v[i.node], bytes, i.bytes))) {
            out.inputs_known = false;
            continue;
        }
        if (!i.bytes) mix(v[i.node]);
        for (uint32_t at = 0; at < i.bytes; at += 8) {
            uint64_t x = 0;
            std::memcpy(&x, bytes + at, std::min<uint32_t>(8, i.bytes - at));
            mix(x);
        }
    }
    out.inputs = h;
    return out;
}

}  // namespace machlator::gfx::metal
