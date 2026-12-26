// What a pass has to do with the one in front of it (metal_runtime_pass_facts.hpp): each reason, and which one is named when
// there are several.
#include <cstdio>
#include <initializer_list>
#include <utility>

#include "graphics/metal/metal_runtime_pass_facts.hpp"

using namespace machlator::gfx::metal::pass_facts;

namespace {

int g_failed = 0;
void check(bool ok, const char* what, int line) {
    if (ok) return;
    ++g_failed;
    std::printf("FAIL line %d: %s\n", line, what);
}
#define CHECK(c) check((c), #c, __LINE__)

enum How { kLoad, kClear, kFree };
Pass pass(std::initializer_list<std::pair<uint64_t, How>> atts, bool keep = true, uint32_t draws = 1) {
    Pass p;
    for (const auto& [view, how] : atts) p.add(view, how == kLoad, how == kClear, keep);
    p.shape = 7, p.draws = draws;
    return p;
}

}  // namespace

int main() {
    const Pass a = pass({{1, kClear}, {2, kClear}}), on = pass({{1, kLoad}, {2, kLoad}});
    CHECK(next(a, on, true) == Next::kReady);
    CHECK(next(a, on, false) == Next::kApart && next(Pass{}, on, true) == Next::kApart);
    CHECK(next(a, pass({{1, kLoad}}), true) == Next::kOther);
    CHECK(next(a, pass({{2, kLoad}, {1, kLoad}}), true) == Next::kOther);  // the same images in other places
    CHECK(next(a, pass({{1, kLoad}, {2, kClear}}), true) == Next::kClears);
    CHECK(next(a, pass({{1, kLoad}, {2, kFree}}), true) == Next::kUndefined);
    CHECK(next(a, pass({{1, kFree}, {2, kClear}}), true) == Next::kClears);
    CHECK(next(pass({{1, kClear}, {2, kClear}}, false), on, true) == Next::kDropped);
    Pass other = on;
    other.shape = 8;
    CHECK(next(a, other, true) == Next::kShape);
    other.special = true;
    CHECK(next(a, other, true) == Next::kSpecial);
    other = a, other.special = true;
    CHECK(next(other, on, true) == Next::kSpecial);

    // A pass that only clears: the next one could do it, if it loads all of that.
    const Pass c = pass({{1, kClear}}, true, 0);
    CHECK(folds(c, on, true) && !folds(c, on, false) && !folds(a, on, true));  // a has a draw
    CHECK(!folds(c, pass({{1, kClear}, {2, kLoad}}), true) && !folds(c, pass({{2, kLoad}}), true) && !folds(Pass{}, on, true));
    CHECK(!folds(pass({{1, kLoad}}, true, 0), on, true));           // it clears nothing
    CHECK(!folds(pass({{1, kClear}, {3, kLoad}}, true, 0), pass({{1, kLoad}, {3, kLoad}}), true));  // not only
    CHECK(!folds(pass({{1, kClear}}, false, 0), on, true));         // it is thrown away
    CHECK(folds(pass({{1, kClear}, {2, kClear}}, true, 0), pass({{2, kLoad}, {3, kFree}, {1, kLoad}}), true));

    // Nine attachments are all there are; a tenth is not written behind them.
    Pass full;
    for (uint64_t v = 1; v < 12; ++v) full.add(v, true, false, true);
    CHECK(full.n == Pass::kMax && full.all() == 0x1FF && full.loaded == 0x1FF && next(full, full, true) == Next::kReady);
    static_assert(sizeof(kNextNames) / sizeof(kNextNames[0]) == static_cast<size_t>(Next::kCount));

    std::printf("pass_facts: %s\n", g_failed ? "FAILED" : "passed");
    return g_failed != 0;
}
