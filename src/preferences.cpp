#include "preferences.h"
#include "settings.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <istream>
#include <ostream>
#include <string_view>

namespace souxin {
namespace {
constexpr size_t maxEntries = 4096;
constexpr size_t perCode = 64;
constexpr unsigned unit = 1000, maxWeight = 4 * unit;
constexpr double active = unit / 2, visible = unit / 4, expired = unit / 8;

// Stable FNV-1a identifiers keep the two preceding strings out of the TSV.
// These are lookup keys, not encryption. Zero means no preceding commit.
uint64_t identifier(const std::string &word) {
    uint64_t hash = 14695981039346656037ULL;
    for (unsigned char ch : word) hash = (hash ^ ch) * 1099511628211ULL;
    return hash ? hash : 1;
}

bool validPair(const std::string &code, const std::string &word) {
    return !code.empty() && code.size() <= 32 && code.front() != '\'' && code.back() != '\'' &&
           code.find("''") == std::string::npos &&
           code.find_first_not_of("abcdefghijklmnopqrstuvwxyz'") == std::string::npos &&
           word.size() <= 48 && validText(word);
}

bool readNumber(std::string_view &fields, auto &value, bool last = false) {
    auto end = fields.data() + fields.size();
    auto [pos, ec] = std::from_chars(fields.data(), end, value);
    if (ec != std::errc{}) return false;
    if (last) return pos == end;
    if (pos == end || *pos != '\t') return false;
    fields.remove_prefix(pos - fields.data() + 1);
    return true;
}
} // namespace

Hour currentHour() {
    using namespace std::chrono;
    return duration_cast<hours>(system_clock::now().time_since_epoch()).count();
}

Preferences::Prefix::Prefix(const Context &context) {
    if (!context.empty()) last = identifier(context.back());
    if (context.size() >= 2) previous = identifier(context[context.size() - 2]);
}

void Preferences::setHalfLife(int days) {
    halfLife_ = 24 * std::clamp(days, 1, 180);
}

double Preferences::strength(const Entry &entry, Hour now) const {
    auto age = std::max<Hour>(0, now - entry.updated);
    return entry.weight * std::exp2(-double(age) / halfLife_);
}

void Preferences::load(std::istream &in, Hour legacyHour, Hour now) {
    entries_.clear();
    for (std::string line; entries_.size() < maxEntries && std::getline(in, line);) {
        if (line.size() > 160) continue;
        auto sep = line.find('\t');
        if (sep == std::string::npos) continue;
        auto code = line.substr(0, sep);
        auto next = line.find('\t', sep + 1);
        auto word = line.substr(sep + 1, next == std::string::npos ? next : next - sep - 1);
        if (!validPair(code, word)) continue;
        // 0.2.x only stored code and word. Its file mtime stays stable across
        // restarts until the first successful save writes explicit ages.
        Entry entry{word, Prefix({}), legacyHour, unit};
        if (next != std::string::npos) {
            auto fields = std::string_view(line).substr(next + 1);
            if (!readNumber(fields, entry.updated) || !readNumber(fields, entry.weight) ||
                !readNumber(fields, entry.prefix.last) ||
                !readNumber(fields, entry.prefix.previous, true) ||
                entry.updated < 0 || !entry.weight || entry.weight > maxWeight ||
                (!entry.prefix.last && entry.prefix.previous)) continue;
        }
        entry.updated = std::clamp(entry.updated, Hour(0), now);
        auto [begin, end] = entries_.equal_range(code);
        if (std::distance(begin, end) >= int(perCode) ||
            std::any_of(begin, end, [&](const auto &p) {
                return p.second.prefix == entry.prefix && p.second.word == word;
            })) continue;
        entries_.emplace(code, std::move(entry));
    }
}

void Preferences::save(std::ostream &out, Hour now) {
    std::erase_if(entries_, [&](const auto &p) { return strength(p.second, now) < expired; });
    for (const auto &[code, e] : entries_) {
        out << code << '\t' << e.word << '\t' << e.updated << '\t' << e.weight
            << '\t' << e.prefix.last << '\t' << e.prefix.previous << '\n';
    }
}

Preferences::Records::const_iterator Preferences::winner(const std::string &code,
                                                           Prefix prefix, Hour now) const {
    auto [begin, end] = entries_.equal_range(code);
    auto result = entries_.end();
    int bestMatch = 0;
    double bestScore = 0;
    for (auto it = begin; it != end; ++it) {
        const auto &e = it->second;
        // Never apply a correction from an unrelated last word. A single
        // matching suffix is weaker than matching both preceding commits.
        if (e.prefix.last && e.prefix.last != prefix.last) continue;
        double weight = strength(e, now);
        if (weight < visible) continue;
        int match = 1;
        if (weight >= active) {
            if (e.prefix == prefix) match = 4;
            else if (e.prefix.last) match = e.prefix.previous ? 2 : 3;
        }
        // Recent choices get a short boost independent of the long-term half-life.
        auto age = std::max<Hour>(0, now - e.updated);
        double score = weight + 0.5 * unit * std::exp2(-double(age) / 24);
        if (match > bestMatch || (match == bestMatch && score > bestScore)) {
            result = it;
            bestMatch = match;
            bestScore = score;
        }
    }
    return result;
}

std::optional<Preference> Preferences::best(const std::string &code, const Context &context,
                                            Hour now) const {
    Prefix prefix(context);
    auto it = winner(code, prefix, now);
    if (it == entries_.end()) return {};
    const auto &e = it->second;
    // "网页 / 的" and "数据库 / 的" have the same suffix. If the older
    // commit differs, suggest the word without displacing libime's first.
    bool conflict = e.prefix.previous && e.prefix.previous != prefix.previous;
    bool generic = !e.prefix.last && !context.empty() && context.back() != e.word;
    return Preference{e.word, conflict || generic || strength(e, now) < active};
}

bool Preferences::observe(const std::string &code, const std::string &word,
                          const Context &context, bool deliberate, Hour now) {
    if (!validPair(code, word)) return false;
    Prefix prefix(context);
    if (!deliberate) {
        // Space reinforces an existing prediction (also after a longer
        // prefix), without recording every automatic first result.
        auto it = winner(code, prefix, now);
        if (it == entries_.end() || it->second.word != word ||
            it->second.prefix.last != prefix.last ||
            (it->second.prefix.previous && it->second.prefix != prefix)) return false;
        prefix = it->second.prefix;
    }
    auto [begin, end] = entries_.equal_range(code);
    auto chosen = end;
    for (auto it = begin; it != end; ++it) {
        auto &e = it->second;
        if (e.prefix != prefix) continue;
        if (e.word == word) chosen = it;
        else if (deliberate) e.weight /= 5; // An explicit change can undo a frequent choice.
    }
    if (chosen != end) {
        auto &e = chosen->second;
        double weight = strength(e, now);
        if (!deliberate && weight < active) return false;
        e.weight = std::min(maxWeight, unsigned(std::round(weight)) +
                                       (deliberate ? unit : unit / 5));
        e.updated = now;
        return true;
    }
    if (!deliberate) return false;
    auto weaker = [this, now](const auto &a, const auto &b) {
        return strength(a.second, now) < strength(b.second, now);
    };
    if (std::distance(begin, end) >= int(perCode))
        entries_.erase(std::min_element(begin, end, weaker));
    else if (entries_.size() >= maxEntries)
        entries_.erase(std::min_element(entries_.begin(), entries_.end(), weaker));
    entries_.emplace(code, Entry{word, prefix, now, unit});
    return true;
}

bool Preferences::contains(const std::string &code, const std::string &word) const {
    auto [begin, end] = entries_.equal_range(code);
    return std::any_of(begin, end, [&](const auto &p) { return p.second.word == word; });
}

void Preferences::forget(const std::string &word) {
    auto id = identifier(word);
    std::erase_if(entries_, [&](const auto &pair) {
        const auto &e = pair.second;
        return e.word == word || e.prefix.last == id || e.prefix.previous == id;
    });
}
} // namespace souxin
