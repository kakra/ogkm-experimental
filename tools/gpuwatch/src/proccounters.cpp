// SPDX-License-Identifier: MIT
#include "proccounters.h"

#include <charconv>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace {

std::string_view nextToken(std::string_view &s)
{
    size_t start = s.find_first_not_of(" \t");
    if (start == std::string_view::npos) {
        s = {};
        return {};
    }
    s.remove_prefix(start);
    size_t end = s.find_first_of(" \t");
    std::string_view token = s.substr(0, end);
    s.remove_prefix(end == std::string_view::npos ? s.size() : end);
    return token;
}

template<typename T>
bool toNumber(std::string_view token, T &value)
{
    if (token.empty())
        return false;
    auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), value);
    return ec == std::errc() && ptr == token.data() + token.size();
}

void parseHeader(std::string_view line, CounterSnapshot &out)
{
    static constexpr std::string_view key = "now_ns=";
    std::string_view token;
    while (!(token = nextToken(line)).empty()) {
        if (token.substr(0, key.size()) == key) {
            int64_t ns = 0;
            if (toNumber(token.substr(key.size()), ns))
                out.now_ns = ns;
        }
    }
}

} // namespace

bool parseCounterFile(std::string_view text, CounterSnapshot &out)
{
    out = CounterSnapshot();

    while (!text.empty()) {
        size_t eol = text.find('\n');
        std::string_view line = text.substr(0, eol);
        text.remove_prefix(eol == std::string_view::npos ? text.size() : eol + 1);

        if (!line.empty() && line.front() == '#') {
            parseHeader(line.substr(1), out);
            continue;
        }

        CounterReading r;
        std::string_view name = nextToken(line);
        if (name.empty())
            continue;
        if (!toNumber(nextToken(line), r.count) || !toNumber(nextToken(line), r.bytes) ||
            !toNumber(nextToken(line), r.last_ns) || !nextToken(line).empty())
            continue;
        r.name = std::string(name);
        out.counters.push_back(std::move(r));
    }

    return !out.counters.empty();
}

bool readCounterFile(const std::string &path, CounterSnapshot &out, std::string &error)
{
    std::ifstream file(path);
    if (!file) {
        error = path + ": cannot open";
        return false;
    }
    std::ostringstream text;
    text << file.rdbuf();
    if (!parseCounterFile(text.str(), out)) {
        error = path + ": no counters";
        return false;
    }
    error.clear();
    return true;
}

std::vector<CounterDelta> diffCounters(const CounterSnapshot &prev, const CounterSnapshot &cur)
{
    std::unordered_map<std::string_view, const CounterReading *> before;
    for (const auto &r : prev.counters)
        before.emplace(r.name, &r);

    std::vector<CounterDelta> deltas;
    deltas.reserve(cur.counters.size());
    for (const auto &r : cur.counters) {
        CounterDelta d{r.name, r.count, r.bytes};
        auto it = before.find(r.name);
        if (it != before.end() && r.count >= it->second->count && r.bytes >= it->second->bytes) {
            d.count -= it->second->count;
            d.bytes -= it->second->bytes;
        }
        deltas.push_back(std::move(d));
    }
    return deltas;
}
