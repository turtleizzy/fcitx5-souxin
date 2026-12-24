#pragma once

#include <cstdint>
#include <iosfwd>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace souxin {

// Wall-clock hours make decay survive restarts without recording exact key times.
using Hour = int64_t;
Hour currentHour();

struct Preference {
    std::string word;
    bool alternative; // A generic choice should not displace a contextual first result.
};

class Preferences {
public:
    using Context = std::vector<std::string>; // Oldest to newest, at most two commits.

    void setHalfLife(int days);
    void load(std::istream &in, Hour legacyHour, Hour now);
    void save(std::ostream &out, Hour now);
    std::optional<Preference> best(const std::string &code, const Context &context,
                                   Hour now) const;
    bool observe(const std::string &code, const std::string &word, const Context &context,
                 bool deliberate, Hour now);
    bool contains(const std::string &code, const std::string &word) const;
    void forget(const std::string &word);

private:
    struct Prefix {
        uint64_t last = 0, previous = 0;
        explicit Prefix(const Context &context);
        bool operator==(const Prefix &) const = default;
    };
    struct Entry {
        std::string word;
        Prefix prefix;
        Hour updated;
        unsigned weight;
    };
    double strength(const Entry &entry, Hour now) const;
    using Records = std::multimap<std::string, Entry>;
    Records::const_iterator winner(const std::string &code, Prefix prefix, Hour now) const;
    Records entries_;
    int halfLife_ = 30 * 24;
};

} // namespace souxin
