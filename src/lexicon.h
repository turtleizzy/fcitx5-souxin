#pragma once

#include "preferences.h"
#include "settings.h"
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
};

class Lexicon {
public:
    Lexicon();
    libime::PinyinIME *ime() { return &ime_; }
    void reload();
    void save();
    void setHalfLife(int days) { preferences_.setHalfLife(days); }
    std::vector<Choice> choices(const libime::PinyinContext &ctx, bool personalize,
                                const Preferences::Context &context) const;
    // A completed choice returns text. A partial selection remains in ctx.
    std::optional<std::string> choose(libime::PinyinContext &ctx, const Choice &choice,
                                      bool learn, bool explicitSelection,
                                      const Preferences::Context &context);
    bool canForget(const libime::PinyinContext &ctx, const Choice &choice) const;
    void forget(libime::PinyinContext &ctx, const Choice &choice);
    Mappings mappings;

private:
    bool learnSegments(const libime::PinyinContext &ctx, const std::string &word);
    libime::PinyinIME ime_;
    Preferences preferences_;
    bool dirty_ = false;
};

} // namespace souxin
