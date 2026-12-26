// metal_runtime_kernel_paths.hpp: how a kernel gets at the textures its metadata does not name (MACHLATOR_GPU_DETAIL). The
// modules are put together here; tests/test_metal_run has kernels as bitcode, and runs them.
#include <cstdio>
#include <map>

#include "graphics/metal/metal_runtime_kernel_images.hpp"
#include "graphics/metal/metal_runtime_kernel_paths.hpp"

using namespace machlator;
using namespace machlator::gfx::metal;
using air::AirInst;
using air::AirModule;
using air::AirType;
using air::AirValue;
using Image = perf::DetailImage;

static int g_failed = 0, g_checks = 0;
#define CHECK(c)                                             \
    do {                                                     \
        ++g_checks;                                          \
        if (!(c)) {                                          \
            ++g_failed;                                      \
            std::printf("FAIL line %d: %s\n", __LINE__, #c); \
        }                                                    \
    } while (0)

// An AIR module, an instruction at a time.
struct Build {
    AirModule m;
    uint32_t i8, i32, i64, ptr, entry, table, tex, f4;
    uint32_t type(AirType::Kind k, uint32_t bits = 0, std::vector<uint32_t> elems = {}, uint32_t count = 0, uint32_t space = 0) {
        AirType t;
        t.kind = k, t.bits = bits, t.elems = std::move(elems), t.count = count, t.addrspace = space, t.is_opaque_ptr = k == AirType::Pointer;
        m.types.push_back(t);
        return static_cast<uint32_t>(m.types.size() - 1);
    }
    uint32_t value(AirValue::Kind k, uint32_t t, uint64_t v = 0) {
        AirValue a;
        a.kind = k, a.type_id = t, a.u_val = v, a.i_val = static_cast<int64_t>(v);
        m.values.push_back(a);
        return static_cast<uint32_t>(m.values.size() - 1);
    }
    Build() {
        i8 = type(AirType::Int, 8), i32 = type(AirType::Int, 32), i64 = type(AirType::Int, 64), ptr = type(AirType::Pointer, 0, {}, 0, 1);
        entry = type(AirType::Struct, 0, {i64, ptr, i64});  // a descriptor: address, texture, metadata
        table = type(AirType::Array, 0, {entry}, 8);
        const uint32_t f = type(AirType::Float, 32);
        f4 = type(AirType::Vector, 0, {f}, 4);
        tex = type(AirType::Pointer, 0, {}, 0, 1);
    }
    uint32_t num(uint64_t v, uint32_t t = 0) { return value(AirValue::Const, t ? t : i64, v); }
    uint32_t param(const char* semantic, uint32_t at, uint32_t t = 0) {
        air::AirParamMeta p;
        p.arg_idx = static_cast<uint32_t>(m.param_meta.size()), p.semantic = semantic, p.location_idx = at;
        m.param_meta.push_back(p);
        const uint32_t v = value(AirValue::Param, t ? t : ptr);
        m.values[v].param_idx = p.arg_idx;
        return v;
    }
    uint32_t inst(uint32_t code, uint32_t t, std::initializer_list<uint32_t> args, uint32_t op = 0, uint32_t source = UINT32_MAX) {
        AirInst i;
        i.rec_code = code, i.op_kind = op, i.explicit_type = source == UINT32_MAX ? t : source;
        for (const uint32_t a : args) i.args.push_back(a);
        if (t != UINT32_MAX) i.val_idx = value(AirValue::Inst, t);
        else i.val_idx = UINT32_MAX;
        m.insts.push_back(i);
        return i.val_idx;
    }
    uint32_t load(uint32_t t, uint32_t p) { return inst(20, t, {p}); }
    uint32_t gep(uint32_t source, std::initializer_list<uint32_t> args) { return inst(43, ptr, args, 1, source); }
    uint32_t add(uint32_t a, uint32_t b, uint32_t t) { return inst(2, t, {a, b}, 0); }
    void store(uint32_t p, uint32_t v) { inst(44, UINT32_MAX, {p, v}, 0, 0); }
    uint32_t call(const char* name, std::initializer_list<uint32_t> args) {
        const uint32_t f = value(AirValue::Global, i32), r = inst(34, f4, args);
        m.values[f].name = name;
        m.insts.back().callee_val_idx = f;
        return r;
    }
};

// The game's memory: 8 bytes at an address.
struct Memory {
    std::map<uint64_t, uint64_t> at;
    int reads = 0;
    bool operator()(uint64_t a, void* to, uint32_t n) {
        ++reads;
        for (uint32_t i = 0; i < n; ++i) {
            const auto it = at.find((a + i) & ~7ull);
            if (it == at.end()) return false;
            static_cast<uint8_t*>(to)[i] = static_cast<uint8_t>(it->second >> ((a + i) % 8 * 8));
        }
        return true;
    }
};
static KernelFound found(const KernelPaths& p, std::initializer_list<std::pair<int, uint64_t>> bound, Memory& mem) {
    uint64_t buffers[32] = {};
    for (const auto& [i, a] : bound) buffers[i] = a;
    return find_images(p, buffers, [&mem](uint64_t a, void* to, uint32_t n) { return mem(a, to, n); });
}

// Metal Shader Converter's form: buffer 2 holds the addresses of the tables, a table 24 bytes for each descriptor.
static void converter() {
    Build b;
    const uint32_t top = b.param("air.buffer", 2), thread = b.param("air.thread_position_in_grid", UINT32_MAX, b.i32);
    const uint32_t tables = b.load(b.ptr, b.gep(b.i64, {top, b.num(0)}));
    const uint32_t from = b.load(b.tex, b.gep(b.table, {tables, b.num(0), b.num(1, b.i32), b.num(1, b.i32)}));
    const uint32_t to = b.load(b.tex, b.gep(b.entry, {tables, b.num(3), b.num(1, b.i32)}));
    const uint32_t both = b.load(b.tex, b.gep(b.i8, {tables, b.num(4 * 24 + 8)}));
    const uint32_t constants = b.load(b.ptr, b.gep(b.i64, {top, b.num(1)}));
    b.load(b.f4, b.gep(b.f4, {constants, b.num(2)}));
    const uint32_t v = b.call("air.read_texture_2d.v4f32", {from, thread});
    b.call("air.write_texture_2d.v4f32", {to, thread, v});
    b.call("air.sample_texture_2d.v4f32", {from, thread});
    b.call("air.read_texture_2d.v4f32", {both, thread});
    b.call("air.write_texture_2d.v4f32", {both, thread, v});
    b.call("air.get_width_texture_2d", {to});
    const KernelPaths p = kernel_paths(b.m);
    CHECK(p.images.size() == 3 && p.open == 0 && !p.loose && !p.writes && p.buffers == std::vector<uint32_t>{2});
    CHECK(p.images[0].access == Image::kRead && p.images[1].access == Image::kWrite && p.images[2].access == Image::kReadWrite);
    // Its own metadata says nothing of all this: the 0 there was.
    CHECK(kernel_images(b.m.param_meta, 128).args.empty() && !kernel_images(b.m.param_meta, 128).in_table);

    Memory mem;
    mem.at = {{0x1000, 0x2000}, {0x1008, 0x3000}, {0x2020, 0x10000005}, {0x2050, 0x10000009}, {0x2068, 0}, {0x3020, 7}, {0x3028, 8}};
    const KernelFound f = found(p, {{2, 0x1000}}, mem);
    CHECK(f.images.size() == 3 && f.images[0].id == 0x10000005 && f.images[1].id == 0x10000009 && f.images[1].state == KernelFound::kId);
    CHECK(f.images[2].state == KernelFound::kEmpty && f.inputs_known);
    // The same constants in another place, by another table: the same work. Another constant: not.
    mem.at.insert({{0x5000, 0x6000}, {0x5008, 0x7000}, {0x6020, 0x10000005}, {0x6050, 0x10000009}, {0x6068, 0}, {0x7020, 7}, {0x7028, 8}});
    CHECK(found(p, {{2, 0x5000}}, mem).inputs == f.inputs);
    mem.at[0x7028] = 9;
    CHECK(found(p, {{2, 0x5000}}, mem).inputs != f.inputs);
    // Memory the CPU cannot see, and no buffer at all: said, not taken for nothing.
    mem.at.erase(0x5000);
    for (const uint64_t at : {uint64_t{0x5000}, uint64_t{0}}) {
        const KernelFound none = found(p, {{2, at}}, mem);
        CHECK(none.images.size() == 3 && none.images[0].state == KernelFound::kUnread && none.images[2].state == KernelFound::kUnread);
        CHECK(none.inputs_known == (at != 0));  // the constants of the first are still there
    }
}

// A number out of the constants picks the entry (bindless); one that depends on the thread does not say which.
static void picked() {
    Build b;
    const uint32_t heap = b.param("air.buffer", 0), constants = b.param("air.buffer", 3), thread = b.param("air.thread_position_in_grid", UINT32_MAX, b.i32);
    const uint32_t n = b.load(b.i32, b.gep(b.i32, {constants, b.num(1)}));
    const uint32_t plus = b.add(n, b.num(UINT64_MAX, b.i32), b.i32);  // n - 1, as 32 bits
    const uint32_t wide = b.inst(3, b.i64, {plus}, 1);
    const uint32_t t = b.load(b.tex, b.gep(b.entry, {heap, wide, b.num(1, b.i32)}));
    const uint32_t any = b.load(b.tex, b.gep(b.entry, {heap, b.inst(3, b.i64, {thread}, 1), b.num(1, b.i32)}));
    b.call("air.read_texture_2d.v4f32", {t, thread});
    b.call("air.read_texture_2d.v4f32", {any, thread});
    b.call("air.sample_texture_2d.v4f32", {any, thread});
    const KernelPaths p = kernel_paths(b.m);
    CHECK(p.images.size() == 1 && p.open == 1 && !p.loose && p.buffers.size() == 2);
    Memory mem;
    mem.at = {{0x900, 3ull << 32}, {0x1000 + 2 * 24 + 8, 0x10000002}};
    const KernelFound f = found(p, {{0, 0x1000}, {3, 0x900}}, mem);
    CHECK(f.images[0].id == 0x10000002 && f.images[0].state == KernelFound::kId);
}

// What is not followed is counted: a choice between two, a loop, scratch memory. A texture among the arguments is not one of these.
static void unknown() {
    Build b;
    const uint32_t top = b.param("air.buffer", 2), arg = b.param("air.texture", 0, b.tex), thread = b.param("air.thread_position_in_grid", UINT32_MAX, b.i32);
    const uint32_t x = b.load(b.tex, b.gep(b.i64, {top, b.num(0)})), y = b.load(b.tex, b.gep(b.i64, {top, b.num(1)}));
    b.call("air.read_texture_2d.v4f32", {b.inst(29, b.tex, {x, y, thread}), thread});
    const uint32_t loop = b.inst(16, b.i64, {});
    b.call("air.read_texture_2d.v4f32", {b.load(b.tex, b.gep(b.i64, {top, loop})), thread});
    const uint32_t cell = b.inst(19, b.ptr, {});
    b.store(cell, x);
    b.call("air.read_texture_2d.v4f32", {b.load(b.tex, cell), thread});
    b.call("air.write_texture_2d.v4f32", {arg, thread});
    KernelPaths p = kernel_paths(b.m);
    CHECK(p.images.empty() && p.open == 3 && !p.writes && !p.loose);
    // It writes a buffer at a place the thread names: where the buffer begins is known. A pointer out of nowhere is not.
    b.store(b.gep(b.i32, {top, b.inst(3, b.i64, {thread}, 1)}), thread);
    p = kernel_paths(b.m);
    CHECK(p.writes && !p.loose);
    b.store(b.inst(3, b.ptr, {loop}, 10), thread);
    CHECK(kernel_paths(b.m).loose);
}

int main() {
    converter();
    picked();
    unknown();
    std::printf("%s: %d checks, %d failed\n", g_failed ? "FAIL" : "ok", g_checks, g_failed);
    return g_failed != 0;
}
