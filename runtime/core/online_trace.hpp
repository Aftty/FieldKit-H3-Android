#pragma once

// Whether the servers of the game's maker and Valve's answer, told apart: "FKH3 stage=online check=<resolve|http>
// service=<ioi|steam> status=<ok|failed> code=<n>". A game that needs its own servers shows the same "cannot connect" when
// Steam did not sign it in, when the phone has no network and when the maker's servers refuse it.
//
// Each combination once. Neither an address nor a path or header is written: they may carry an account's id or a token.
// "ok" means a name was found or an HTTP answer came, whatever its code; that the player is signed in, it does not say.
// Header only, over the table of startup_trace.hpp.

#include <atomic>
#include <cstdint>
#include <mutex>
#include <set>
#include <string>
#include <string_view>
#include <tuple>

#include "startup_trace.hpp"

namespace machlator::trace {

enum class Service : uint8_t { kNone, kIoi, kSteam };
constexpr const char* service_name(Service s) {
    return s == Service::kIoi ? "ioi" : s == Service::kSteam ? "steam" : "none";
}

namespace detail {
constexpr char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }
// `host` is `domain` or a name under it.
constexpr bool under(std::string_view host, std::string_view domain) {
    if (!host.empty() && host.back() == '.') host.remove_suffix(1);
    if (host.size() < domain.size()) return false;
    const size_t at = host.size() - domain.size();
    for (size_t i = 0; i < domain.size(); ++i) {
        if (lower(host[at + i]) != domain[i]) return false;
    }
    return at == 0 || host[at - 1] == '.';
}
}  // namespace detail

constexpr Service service_of(std::string_view host) {
    for (std::string_view d : {"hitman.io", "ioi.dk"}) {
        if (detail::under(host, d)) return Service::kIoi;
    }
    for (std::string_view d : {"steampowered.com", "steamcommunity.com", "steamserver.net", "steamcontent.com"}) {
        if (detail::under(host, d)) return Service::kSteam;
    }
    return Service::kNone;
}

// `check` is a literal. `code`: the HTTP status, or the error's number.
inline void online(const char* check, std::string_view host, bool ok, int code) {
    if (!on()) return;
    const Service s = service_of(host);
    if (s == Service::kNone) return;
    static std::mutex* const mtx = new std::mutex;  // threads outlive the statics
    static auto* const said = new std::set<std::tuple<std::string, int, bool, int>>;
    {
        std::lock_guard lock(*mtx);
        if (said->size() >= 40 || !said->emplace(check, static_cast<int>(s), ok, code).second) return;
    }
    line(ok ? LogLevel::Info : LogLevel::Warn, "stage=online check=%s service=%s status=%s code=%d", check,
         service_name(s), ok ? "ok" : "failed", code);
}

}  // namespace machlator::trace
