#pragma once

#include "settings.h"
#include <deque>
#include <optional>
#include <libime/pinyin/pinyincontext.h>
#include <libime/pinyin/pinyinime.h>

namespace souxin {

enum class Source { Local, Phrase, Cloud, Learned };
struct Choice {
    std::string text;
    Source source;
    size_t index = 0;
    bool imported = false;
    bool pinned = false;
};

class Lexicon {
public:
    Lexicon();
    libime::PinyinIME *ime() { return &ime_; }
    void reload();
    void save();
    std::vector<Choice> choices(const libime::PinyinContext &ctx, bool personalize) const;
    // A completed choice returns text. A partial selection remains in ctx.
    std::optional<std::string> choose(libime::PinyinContext &ctx, const Choice &choice,
                                      bool learn, bool explicitSelection);
    bool canForget(const libime::PinyinContext &ctx, const Choice &choice) const;
    void forget(libime::PinyinContext &ctx, const Choice &choice);
    Mappings mappings;

private:
    bool learnSegments(const libime::PinyinContext &ctx, const std::string &word);
    void remember(const std::string &code, const std::string &word);
    libime::PinyinIME ime_;
    std::deque<std::pair<std::string, std::string>> corrections_;
    bool dirty_ = false;
};

} // namespace souxin
