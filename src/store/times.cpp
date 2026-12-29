#include "times.hpp"

#include "../base/text.hpp"

#include <algorithm>
#include <chrono>
#include <ctime>

namespace cex {
namespace {

using namespace std::chrono;

constexpr int64_t kLatest = 253'402'300'799'000;  // The end of the year 9999.

struct Scanner {
    std::string_view rest;
    bool             ok = true;

    bool eat(std::string_view any) {
        if (rest.empty() || !any.contains(rest[0])) return false;
        return rest.remove_prefix(1), true;
    }
    int number(size_t digits, uint32_t max) {
        const auto v = parse_number<uint32_t>(rest.substr(0, digits));
        ok           = ok && rest.size() >= digits && v && *v <= max;
        if (!ok) return 0;
        return rest.remove_prefix(digits), static_cast<int>(*v);
    }
};

// Seconds since 1970. `time` can be longer than the day.
int64_t seconds_of(year_month_day date, seconds time, bool local) {
    if (!local) return (sys_days{ date }.time_since_epoch() + time).count();
    // The system knows the summer time of each year. It takes many seconds as a length and not as a time on the clock.
    const auto           more = floor<days>(time);
    const hh_mm_ss       clock{ time - more };
    const year_month_day day{ sys_days{ date } + more };
    tm                   t{};
    t.tm_year  = static_cast<int>(day.year()) - 1900;
    t.tm_mon   = static_cast<int>(static_cast<unsigned>(day.month())) - 1;
    t.tm_mday  = static_cast<int>(static_cast<unsigned>(day.day()));
    t.tm_hour  = static_cast<int>(clock.hours().count());
    t.tm_min   = static_cast<int>(clock.minutes().count());
    t.tm_sec   = static_cast<int>(clock.seconds().count());
    t.tm_isdst = -1;
    return ::mktime(&t);
}
year_month_day date_of(int64_t ms, bool local) {
    if (!local) return floor<days>(sys_time<milliseconds>{ milliseconds{ ms } });
    const time_t s = static_cast<time_t>(ms / 1000);
    tm           t{};
    ::localtime_r(&s, &t);
    return year{ t.tm_year + 1900 } / (t.tm_mon + 1) / t.tm_mday;
}

std::optional<int64_t> parse_iso_time(std::string_view text, TimeRules rules) {
    Scanner   s{ text };
    const int y = s.number(4, 9999);
    s.ok        = s.ok && s.eat("-");
    const int m = s.number(2, 12);
    s.ok        = s.ok && s.eat("-");
    const int d = s.number(2, 31);
    seconds   time{};
    if (s.eat("tT ")) {
        time += hours{ s.number(2, 23) };
        s.ok = s.ok && s.eat(":");
        time += minutes{ s.number(2, 59) };
        if (s.eat(":")) time += seconds{ s.number(2, 59) };
        if (s.eat(".")) while (s.eat("0123456789")) {}
    } else if (rules.end) {
        time += days{ 1 };
    }
    const int sign = s.rest.starts_with('-') ? -1 : 1;
    bool      local = rules.local;
    if (s.eat("+-")) {
        time -= sign * hours{ s.number(2, 23) };
        (void) s.eat(":");
        time -= sign * minutes{ s.number(2, 59) };
        local = false;
    } else if (s.eat("zZ")) {
        local = false;
    }
    const year_month_day date{ year{ y }, month{ static_cast<unsigned>(m) }, day{ static_cast<unsigned>(d) } };
    if (!s.ok || !s.rest.empty() || !date.ok()) return {};
    const int64_t total = seconds_of(date, time, local);
    return total >= 0 ? std::optional(total * 1000) : std::nullopt;
}

}  // namespace

std::optional<int64_t> parse_time(std::string_view text, int64_t now, TimeRules rules) {
    text           = trim(text);
    const auto low = lower_ascii(text);
    if (low == "now") return now;
    if (low == "today" || low == "yesterday") return seconds_of(date_of(now, rules.local), days{ rules.end - (low == "yesterday") }, rules.local) * 1000;
    if (const auto v = parse_number<uint64_t>(text); v && text.size() >= 10) return static_cast<int64_t>(std::min<uint64_t>(text.size() == 10 ? *v * 1000 : *v, kLatest));
    for (const auto & [unit, length] : { std::pair('m', milliseconds(1min)), std::pair('h', milliseconds(1h)), std::pair('d', milliseconds(days{ 1 })), std::pair('w', milliseconds(weeks{ 1 })) })
        if (low.ends_with(unit)) {
            const auto n = parse_number<uint32_t>(trim(std::string_view(low).substr(0, low.size() - 1)));
            return n && *n <= 1'000'000 ? std::optional(std::max<int64_t>(0, now - int64_t{ *n } * length.count())) : std::nullopt;
        }
    return parse_iso_time(text, rules);
}

}  // namespace cex
