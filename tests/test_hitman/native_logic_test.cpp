// The small rules behind HITMAN's native changes, without the game, a phone or a GPU: when the virtual pad comes and goes,
// what is let go of when the game loses the window, when unused memory is given back, Metal's purgeable states, and the
// lines about input and servers. Built by run_hitman_profile_test.py.

#include <cstdarg>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "core/input_trace.hpp"
#include "core/logger.hpp"
#include "core/online_trace.hpp"
#include "core/startup_trace.hpp"
#include "frameworks/pad_presence.hpp"
#include "game/memory_relief.hpp"
#include "graphics/metal/purgeable_state.hpp"
#include "graphics/metal/texture_budget.hpp"
#include "graphics/vulkan/idle_budget.hpp"
#include "graphics/vulkan/kept_memory.hpp"

static std::vector<std::string> g_lines;
static std::mutex g_mtx;
namespace machlator {
void log_msg(LogLevel, const char*, const char* fmt, ...) {
    char text[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    std::lock_guard lock(g_mtx);
    g_lines.push_back(text);
}
}  // namespace machlator

using namespace machlator;

static int g_failed = 0;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            std::printf("FAIL line %d: %s\n", __LINE__, #c); \
            ++g_failed; \
        } \
    } while (0)
static int count(const std::string& part) {
    int n = 0;
    for (const std::string& l : g_lines) n += l.find(part) != std::string::npos;
    return n;
}

static void pad() {
    using frameworks::PadPresence;
    using C = PadPresence::Change;
    CHECK(!frameworks::pad_can_disconnect());  // other games: the pad is there for good
    frameworks::allow_pad_disconnect(true);
    CHECK(frameworks::pad_can_disconnect());

    PadPresence p;  // a launcher that never names a pad takes none away
    for (int i = 0; i < 3; ++i) CHECK(p.step(false) == C::kNone && p.there());
    CHECK(p.step(true) == C::kNone && p.there());  // it was there all along: no second announcement
    CHECK(p.step(false) == C::kDisconnected && !p.there());
    CHECK(p.step(false) == C::kNone);
    CHECK(p.step(true) == C::kConnected && p.there());
    CHECK(p.step(true) == C::kNone);
    CHECK(p.step(false) == C::kDisconnected);
}

static void keys() {
    std::vector<int> up;
    const auto note = [&up](uint16_t k) { up.push_back(k); };
    const uint64_t none[2] = {0, 0};
    CHECK(frameworks::release_keys(none, note) == 0 && up.empty());
    // W (13), left Shift (56), Caps Lock (57), Space (49), left arrow (123), key 127: all at once.
    const uint64_t down[2] = {1ull << 13 | 1ull << 56 | 1ull << 57 | 1ull << 49, 1ull << (123 - 64) | 1ull << 63};
    CHECK(frameworks::release_keys(down, note) == 5);
    CHECK((up == std::vector<int>{13, 49, 56, 123, 127}));  // Caps Lock keeps its state
}

static void memory() {
    using darwin::MemoryPressure;
    using R = game::MemoryRelief;
    constexpr int64_t s = 1'000'000'000;
    constexpr uint64_t total = 11170;  // MiB; the unit does not matter
    R r;
    int64_t t = 1000 * s;
    auto a = r.step(4300, total, t);
    CHECK(!a.say && a.trim_level == 0);
    a = r.step(1550, total, t += s);  // early trim before the guest gets a pressure warning
    CHECK(a.say && a.trim_level == R::kRunningLow && r.level() == MemoryPressure::kWarn);
    a = r.step(1450, total, t += s);
    CHECK(!a.say && a.trim_level == 0);  // not every second
    a = r.step(600, total, t += s);      // worse: at once
    CHECK(a.say && a.trim_level == R::kRunningCritical && r.level() == MemoryPressure::kCritical);
    int trims = 0;
    for (int i = 0; i < 60; ++i) trims += r.step(600, total, t += s).trim_level != 0;
    CHECK(trims == 6);  // critical retries, no trim on each 1s sample
    a = r.step(1100, total, t += s);
    CHECK(!a.say && r.level() == MemoryPressure::kCritical);  // a small recovery does not refill the pools
    a = r.step(1400, total, t += s);     // back to a warning: worth a line, no reason to hurry
    CHECK(a.say && r.level() == MemoryPressure::kWarn);
    a = r.step(3000, total, t += s);
    CHECK(a.say && a.trim_level == 0 && r.level() == MemoryPressure::kNormal);
    CHECK(std::string(game::pressure_name(MemoryPressure::kWarn)) == "warn");
    CHECK(R{}.step(0, 0, s).trim_level == 0);  // /proc/meminfo could not be read
}

static void purgeable() {
    using namespace gfx::metal;
    PurgeableState p;
    CHECK(p.set(kPurgeKeepCurrent) == kPurgeNonVolatile);  // as Metal makes a resource
    CHECK(p.set(kPurgeVolatile) == kPurgeNonVolatile);
    CHECK(p.set(kPurgeKeepCurrent) == kPurgeVolatile && p.get() == kPurgeVolatile);  // asks, changes nothing
    CHECK(p.set(kPurgeNonVolatile) == kPurgeVolatile);  // still there: never Empty by itself
    CHECK(p.set(kPurgeEmpty) == kPurgeNonVolatile);
    CHECK(p.set(kPurgeNonVolatile) == kPurgeEmpty);     // the game has to fill it again
    CHECK(p.set(0) == kPurgeNonVolatile && p.set(77) == kPurgeNonVolatile && p.get() == kPurgeNonVolatile);
}

static void hosts() {
    using trace::Service;
    CHECK(trace::service_of("config.hitman.io") == Service::kIoi && trace::service_of("HITMAN.io.") == Service::kIoi);
    CHECK(trace::service_of("api.steampowered.com") == Service::kSteam);
    for (const char* other : {"", ".", "io", "nothitman.io", "hitman.io.example.com", "steampowered.com.evil.net", "example.com"}) {
        CHECK(trace::service_of(other) == Service::kNone);
    }
}

static void lines() {
    trace::input_api(trace::InputApi::kControllers);
    trace::online("http", "config.hitman.io", true, 200);
    CHECK(g_lines.empty());  // off for every other game
    trace::enable("MLR_TEST");
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([] {
            for (int i = 0; i < 100; ++i) {
                trace::input_api(trace::InputApi::kControllers);
                trace::online("resolve", "config.hitman.io", true, 0);
            }
        });
    }
    for (auto& t : threads) t.join();
    CHECK(count("FKH3 stage=input check=game_reads api=gc_controllers") == 1);
    CHECK(count("FKH3 stage=online check=resolve service=ioi status=ok code=0") == 1);
    trace::input_api(trace::InputApi::kSteamInput);
    CHECK(count("api=steam_input") == 1);
    trace::online("http", "user-7656119-token.hitman.io", false, -1009);
    trace::online("http", "auth.hitman.io", true, 401);
    trace::online("http", "example.com", false, 5);
    CHECK(count("check=http service=ioi status=failed code=-1009") == 1 && count("check=http service=ioi status=ok code=401") == 1);
    CHECK(count("hitman.io") == 0 && count("7656119") == 0 && count("example") == 0);  // never a name of a host
    for (int code = 0; code < 200; ++code) trace::online("http", "store.steampowered.com", true, code);
    CHECK(count("service=steam") <= 40);
    for (int a = 0; a < static_cast<int>(trace::InputApi::kCount); ++a) {
        CHECK(std::string(trace::input_api_name(static_cast<trace::InputApi>(a))) != "unknown");
    }
}

static void pressure_budget() {
    using namespace gfx::vk;
    using P = darwin::MemoryPressure;
    constexpr uint64_t mib = 1ULL << 20;
    game::MemoryRelief watch;
    KeptMemory kept;
    kept.set_cap(96 * mib, 256 * mib);
    std::vector<KeptMemory::Piece> gone;
    int64_t time = 0;
    auto sample = [&](uint64_t available) {
        const auto action = watch.step(available, 11084, time += 1'000'000'000);
        if (action.say) idle_pressure.store(watch.level());
        if (action.trim_level) kept.clear(gone);
        return current_idle_budget();
    };
    CHECK(sample(4550).prefetch);
    auto warn = sample(1539);
    CHECK(watch.level() == P::kWarn && darwin::memory_pressure(1539, 11084, P::kNormal) == P::kNormal);
    CHECK(sample(1055).dedicated == warn.dedicated);
    CHECK(!warn.prefetch && warn.staging == 32 * mib && warn.dedicated == 48 * mib);
    for (unsigned i = 1; i <= 4; ++i) kept.keep({i, 16 * mib, 0, time}, gone, warn.dedicated);
    CHECK(kept.bytes() == 48 * mib && gone.size() == 1);
    auto critical = sample(990);
    CHECK(sample(696).dedicated == critical.dedicated);
    CHECK(kept.bytes() == 0 && gone.size() == 4 && !critical.prefetch);
    CHECK(critical.can_recycle(4 * mib, 4 * mib) && !critical.can_recycle(4 * mib, 4 * mib + 1));
    CHECK(!critical.can_recycle(UINT64_MAX, 1));
    for (unsigned i = 5; i <= 8; ++i) kept.keep({i, 8 * mib, 0, time}, gone, critical.dedicated);
    CHECK(kept.bytes() == 16 * mib && gone.size() == 6);
    KeptMemory::Piece piece{};
    CHECK(kept.take(0, 8 * mib, 8 * mib, piece));  // demand reuse still works
    CHECK(sample(800).dedicated == 16 * mib && watch.level() == P::kCritical);
    CHECK(sample(1390).dedicated == 48 * mib && watch.level() == P::kWarn);
    CHECK(!sample(1655).prefetch);
    auto normal = sample(2055);
    CHECK(normal.prefetch && normal.staging == 64 * mib && normal.dedicated == 256 * mib);
    kept.keep({9, 24 * mib, 0, time}, gone, normal.dedicated);
    CHECK(kept.bytes() == 32 * mib && watch.level() == P::kNormal);
}

static void texture_budget() {
    using namespace gfx::metal;
    constexpr uint64_t mib = 1ULL << 20;
    CHECK(trimmed_levels(4096, 2048, 13, 0) == 0);     // original
    CHECK(trimmed_levels(4096, 2048, 1, 1024) == 0);   // no fallback level
    CHECK(trimmed_levels(4096, 2048, 2, 1024) == 0);   // don't drop the last level
    CHECK(trimmed_levels(4096, 2048, 13, 1024) == 2);
    CHECK(trimmed_levels(2048, 511, 10, 1024) == 0);   // exact offset scaling required
    CHECK(trimmed_levels(1024, 1024, 11, 1024) == 0);
    CHECK(trimmed_levels(512, 2048, 12, 512) == 2);
    CHECK(trimmed_levels(512, 0, 10, 256) == 0);
    const auto skipped = omitted_texels_bytes(4096, 2048, 1, 2, 16, 4);
    CHECK(skipped == 10 * mib);  // BC7, 8 + 2 MiB omitted
    CHECK(omitted_texels_bytes(2048, 2048, 4, 1, 8, 4) == 8 * mib); // BC1 array
    CHECK(omitted_texels_bytes(514, 514, 1, 1, 16, 4) == 129 * 129 * 16);
    using C = TextureClass;
    for (const uint64_t usage : {0u, 16u, 1u, 17u}) {
        const auto plan = plan_texture(1024, 512, 11, 3, 1, usage, false, true, 512, true);
        CHECK(plan.skip == 1 && plan.category == C::limited && plan.implicit == !(usage & 1));
        CHECK(plan_texture(1024, 512, 11, 3, 1, usage, false, true, 512, false).skip == (usage & 1));
    }
    for (const uint64_t usage : {2u, 3u, 5u, 32u, 64u, 0x101u})
        CHECK(plan_texture(1024, 512, 11, 2, 1, usage, false, true, 512, true).category == C::usage);
    CHECK(plan_texture(1024, 512, 11, 2, 1, 0, false, false, 512, true).category == C::plain);
    CHECK(plan_texture(1024, 512, 11, 2, 1, 1, true, true, 512, true).category == C::kind);
    CHECK(plan_texture(1024, 512, 11, 2, 4, 1, false, true, 512, true).category == C::kind);
    CHECK(plan_texture(1024, 512, 11, 5, 1, 1, false, true, 512, true).category == C::kind);
    CHECK(plan_texture(1024, 512, 1, 2, 1, 1, false, true, 512, true).category == C::levels);
    CHECK(plan_texture(1024, 511, 11, 2, 1, 1, false, true, 512, true).category == C::shape);
    CHECK(plan_texture(2048, 512, 2, 2, 1, 1, false, true, 512, true).category == C::shape);
    for (uint32_t side : {0u, 1024u, 512u, 256u}) {
        const auto plan = plan_texture(1024, 1024, 11, 2, 1, 0, false, true, side, true);
        const auto c = texture_charge(plan, 1024, 1024, 11, 2, 16, 4);
        CHECK(c.category == (side == 0 || side == 1024 ? C::fits : C::limited));
        CHECK(c.to512 == (!side || side > 512 ? 2 * mib : 0));
        CHECK(c.to256 == (side == 256 ? 0 : c.to512 + mib / 2));
        TextureDistribution dist;
        dist.update(c, 12345, true);
        CHECK(dist.get(c.category) == 12345 && dist.to512 == c.to512 && dist.implicit == bool(plan.skip));
        dist.update(c, 12345, false);
        CHECK(!dist.get(c.category) && !dist.to512 && !dist.to256 && !dist.implicit);
    }
    {
        constexpr TextureBlock rect{8, 6};
        constexpr auto plan = plan_texture(1024, 1024, 11, 2, 1, 1, false, rect.compressed(), 512, true);
        static_assert(plan.skip == 1 && plan.category == C::limited);
        static_assert(omitted_texels_bytes(1024, 1024, 1, 1, 16, rect) == 128 * 171 * 16);
        const auto c = texture_charge(plan, 1024, 1024, 11, 1, 16, rect);
        CHECK(c.rectangular && !c.to512 && c.to256 == 64 * 86 * 16);
        TextureDistribution dist;
        dist.update(c, 4096, true, 211);
        dist.update(c, 1024, true, 193);
        CHECK(dist.first_rect == 211 && dist.rect_live == 2 && dist.rect_bytes == 5120);
        dist.update(c, 1024, false, 193);
        dist.update(c, 4096, false, 211);
        CHECK(dist.first_rect == 211 && !dist.rect_live && !dist.rect_bytes);
        dist.update({}, 2048, true, 70);
        dist.update({}, 4096, true, 80);
        CHECK(dist.largest_plain().format == 80 && dist.largest_plain().bytes == 4096);
        dist.update({}, 4096, false, 80);
        CHECK(dist.largest_plain().format == 70 && dist.largest_plain().bytes == 2048);
        dist.update({}, 2048, false, 70);
        CHECK(!dist.largest_plain().bytes);
    }
    TextureBudget count;
    count.created(skipped);
    count.created(0);
    count.queued(mib);
    CHECK(count.capped == 1 && count.omitted == skipped && count.pending == mib);
    count.queued(2 * mib);
    count.retired(2 * mib, 0);
    CHECK(count.capped == 1 && count.pending == mib);
    count.retired(mib, skipped);
    CHECK(!count.capped && !count.omitted && !count.pending);
}

int main() {
    texture_budget();
    pad();
    keys();
    memory();
    pressure_budget();
    purgeable();
    hosts();
    lines();
    if (g_failed == 0) std::printf("native logic: OK\n");
    return g_failed != 0;
}
