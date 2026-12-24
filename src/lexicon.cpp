#include "lexicon.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string_view>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcitx-utils/log.h>
#ifdef SOUXIN_LEGACY_FCITX
#include <sstream>
#include <fcitx-utils/fs.h>
#include <fcitx-utils/standardpath.h>
#else
#include <fcitx-utils/fdstreambuf.h>
#include <fcitx-utils/standardpaths.h>
#endif
#include <fcitx-utils/utf8.h>
#include <libime/core/historybigram.h>
#include <libime/core/userlanguagemodel.h>
#include <libime/pinyin/pinyindictionary.h>
#include <libime/pinyin/pinyinencoder.h>

namespace souxin {
namespace {
using namespace libime;
#ifdef SOUXIN_LEGACY_FCITX
using Paths = fcitx::StandardPath;
using Type = Paths::Type;
#else
using Type = fcitx::StandardPathsType;
using Paths = fcitx::StandardPaths;
#endif
constexpr auto binary = PinyinDictFormat::Binary;

std::filesystem::path userDirectory(Type type) {
    // Older StandardPath returns a string and locate() also searches system
    // directories. Only read private files from the user's own directory.
    return Paths::global().userDirectory(type);
}

std::vector<std::filesystem::path> userDictionaries() {
    auto base = userDirectory(Type::PkgData);
    if (base.empty()) return {};
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    std::filesystem::directory_iterator it(base / "souxin/dictionaries", ec);
    for (; !ec && it != std::filesystem::directory_iterator{}; it.increment(ec)) {
        if (it->path().extension() == ".dict" && it->is_regular_file(ec))
            files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());
    return files;
}

std::optional<float> lookupWord(const auto &dict, size_t index,
                                std::string_view full, std::string_view word) try {
    if constexpr (requires { dict.lookupWord(index, full, word); }) {
        return dict.lookupWord(index, full, word);
    } else {
        // libime 1.1.5 stores each trie key as encoded syllables + '!' + UTF-8.
        // matchWords() would search all dictionaries and lose the source.
        if (full.empty()) return {};
        auto key = PinyinEncoder::encodeFullPinyin(full);
        if (key.empty()) return {};
        key.push_back('!');
        key.insert(key.end(), word.begin(), word.end());
        auto cost = dict.trie(index)->exactMatchSearch(key.data(), key.size());
        if (PinyinTrie::isValid(cost)) return cost;
        return {};
    }
} catch (const std::invalid_argument &) {
    // Both the encoder and the newer lookupWord reject incomplete syllables.
    return {};
}

bool matchesPronunciation(std::string_view code, std::string_view full) {
    // A syllable boundary may be omitted, but one explicitly typed by the
    // user must line up with a boundary in the imported pronunciation.
    for (char c : full) {
        if (!code.empty() && code.front() == c) code.remove_prefix(1);
        else if (c != '\'') return false;
    }
    return code.empty();
}

std::unique_ptr<PinyinDictionary> baseDictionary() {
    auto dictionary = std::make_unique<PinyinDictionary>();
    dictionary->load(TrieDictionary::SystemDict, SOUXIN_BASE_DICT, binary);
    return dictionary;
}

std::unique_ptr<UserLanguageModel> languageModel() {
    auto model = DefaultLanguageModelResolver::instance().languageModelFileForLanguage("zh_CN");
    if (!model) throw std::runtime_error("Missing libime zh_CN.lm");
    return std::make_unique<UserLanguageModel>(model);
}

void readUserFile(const char *name, auto load) {
    auto base = userDirectory(Type::PkgData);
    if (base.empty()) return;
    try {
        std::ifstream file(base / name, std::ios::binary);
        if (file) load(file);
    } catch (const std::exception &) {
        FCITX_WARN() << "souxin: could not load " << name;
    }
}

bool writeUserFile(const char *name, auto serialize) {
    auto base = userDirectory(Type::PkgData);
    if (base.empty()) return false;
    auto target = base / name;
    auto dir = target.parent_path();
    std::filesystem::create_directories(dir);
    if (std::filesystem::is_symlink(dir) || chmod(dir.c_str(), 0700)) return false;
    // Fcitx safeSave may reapply the process umask after the callback. Keep
    // private learning files at 0600 even on desktops using umask 0002.
    auto tmp = target.string() + ".XXXXXX";
    auto fd = fcitx::UnixFD::own(mkostemp(tmp.data(), O_CLOEXEC));
    if (!fd.isValid()) return false;
    try {
#ifdef SOUXIN_LEGACY_FCITX
        // Fcitx before 5.1.13 has no OFDStreamBuf. Keep the original private
        // descriptor open instead of reopening the temporary file by name.
        std::ostringstream file;
#else
        fcitx::OFDStreamBuf buffer(fd.fd());
        std::ostream file(&buffer);
#endif
        file.exceptions(std::ios::failbit | std::ios::badbit);
        serialize(file);
        file.flush();
#ifdef SOUXIN_LEGACY_FCITX
        auto pending = file.view();
        while (!pending.empty()) {
            auto n = fcitx::fs::safeWrite(fd.fd(), pending.data(), pending.size());
            if (n <= 0) throw std::ios_base::failure("write failed");
            pending.remove_prefix(n);
        }
#endif
        if (::rename(tmp.c_str(), target.c_str()) == 0) return true;
    } catch (...) {
        ::unlink(tmp.c_str());
        throw;
    }
    ::unlink(tmp.c_str());
    return false;
}
} // namespace

Lexicon::Lexicon() : ime_(baseDictionary(), languageModel()) {
    using F = libime::PinyinFuzzyFlag;
    PinyinFuzzyFlags flags{F::CommonTypo, F::Inner, F::InnerShort, F::VE_UE, F::PartialFinal};
#ifdef SOUXIN_MIXED_LETTERS
    flags |= F::Letter;
#endif
    ime_.setFuzzyFlags(flags);
    ime_.setNBest(3);
#ifndef SOUXIN_LEGACY_LIBIME
    ime_.setWordCandidateLimit(80);
#endif
    ime_.setScoreFilter(1.5f);
    ime_.setPartialLongWordLimit(0);
    ime_.setPreeditMode(libime::PinyinPreeditMode::Pinyin);
    readUserFile("souxin/user.dict", [this](auto &in) {
        ime_.dict()->load(TrieDictionary::UserDict, in, binary);
    });
    readUserFile("souxin/history", [this](auto &in) { ime_.model()->load(in); });
    readUserFile("souxin/corrections.tsv", [this](auto &in) {
        auto path = userDirectory(Type::PkgData) / "souxin/corrections.tsv";
        struct stat info{};
        auto now = currentHour();
        preferences_.load(in, ::stat(path.c_str(), &info) ? now : info.st_mtime / 3600, now);
    });
    reload();
}

void Lexicon::reload() {
    auto config = userDirectory(Type::PkgConfig);
    if (!config.empty()) mappings.load(config / "souxin");
    auto *dict = ime_.dict();
    dict->removeAll();
    for (const auto &path : userDictionaries()) {
        const auto index = dict->dictSize();
        try {
            std::ifstream in(path, std::ios::binary);
            if (!in) continue;
            dict->addEmptyDict();
            dict->load(index, in, binary);
        } catch (const std::exception &) {
            if (dict->dictSize() > index) dict->removeFrom(index);
            FCITX_WARN() << "souxin: failed to load " << path.filename().string();
        }
    }
}

void Lexicon::save() {
    if (!dirty_) return;
    try {
        if (writeUserFile("souxin/user.dict", [&](auto &out) {
                ime_.dict()->save(TrieDictionary::UserDict, out, binary);
            }) &&
            writeUserFile("souxin/history", [&](auto &out) { ime_.model()->save(out); }) &&
            writeUserFile("souxin/corrections.tsv", [&](auto &out) {
                preferences_.save(out, currentHour());
            })) {
            dirty_ = false;
        }
    } catch (const std::exception &) {
        // Keep dirty_ so a later Fcitx save can retry.
    }
    if (dirty_) FCITX_WARN() << "souxin: failed to save learning data";
}

std::vector<Choice> Lexicon::choices(const PinyinContext &ctx, bool personalize,
                                      const Preferences::Context &context) const {
    std::vector<Choice> result;
    const auto &local = ctx.candidatesToCursor();
    result.reserve(local.size());
    for (size_t i = 0; i < local.size(); ++i) {
        result.push_back({local[i].toString(), Source::Local, i});
    }
    if (ctx.selectedLength() || ctx.cursor() != ctx.size()) return result;

    // Only promote whole-input corrections. Pinning a partial match would
    // turn Space into an unexpected multi-step selection for a full sentence.
    const auto &code = ctx.userInput();
    // Reserve one visible alternative for a complete imported pronunciation.
    // Never promote a fuzzy or prefix hit, a negative weight or a single Hanzi.
    // Matching the trie avoids building a second in-memory copy of every SCEL.
    auto *dict = ime_.dict();
    if (dict->dictSize() > 2 && code.size() >= 4 && !result.empty()) {
        const auto limit = std::min<size_t>(result.size(), 80);
        for (size_t i = 0; i < limit; ++i) {
            if (result[i].text.size() < 6 || local[i].sentence().size() != 1 ||
                local[i].sentence().back()->to()->index() != ctx.size()) continue;
            auto full = ctx.candidateFullPinyin(i);
            if (!matchesPronunciation(code, full)) continue;
            bool imported = false;
            for (size_t d = 2; d < dict->dictSize(); ++d) {
                auto weight = lookupWord(*dict, d, full, result[i].text);
                if (weight && *weight >= 0) {
                    imported = true;
                    break;
                }
            }
            if (imported) {
                result[i].imported = true;
                if (i > 1) std::rotate(result.begin() + 1, result.begin() + i, result.begin() + i + 1);
                break;
            }
        }
    }
    if (personalize) {
        if (auto pref = preferences_.best(code, context, currentHour())) {
            // An unrelated global preference can remain visible behind the
            // first contextual hit and the reserved dictionary alternative.
            size_t position = 0;
            if (pref->alternative && !result.empty())
                position = result.size() > 1 && result[1].imported ? 2 : 1;
            auto match = std::find_if(result.begin(), result.end(),
                                      [&](auto &c) { return c.text == pref->word; });
            auto target = result.begin() + position;
            if (match == result.end()) {
                result.insert(target, {pref->word, Source::Learned});
            } else if (match > target &&
                       local[match->index].sentence().back()->to()->index() == ctx.size()) {
                std::rotate(target, match, match + 1);
            }
        }
    }
    auto shortcuts = mappings.phrases.find(code);
    if (shortcuts == mappings.phrases.end()) return result;
    // Resolve duplicates before inserting anything. Otherwise removing a
    // later shortcut's local twin can shift an earlier shortcut to the left.
    std::erase_if(result, [&](const Choice &choice) {
        return std::any_of(shortcuts->second.begin(), shortcuts->second.end(),
                           [&](const Phrase &phrase) { return choice.text == phrase.text; });
    });
    size_t next = 0;
    for (const auto &phrase : shortcuts->second) {
        auto index = std::min(result.size(), std::max(next, size_t(phrase.position - 1)));
        result.insert(result.begin() + index, {phrase.text, Source::Phrase});
        next = index + 1;
    }
    return result;
}

// libime may learn a sentence as several separate words. When the user
// selected the segments individually, save their complete reading instead.
bool Lexicon::learnSegments(const PinyinContext &ctx, const std::string &word) {
    if (!validText(word)) return false;
    size_t length = 0;
    for (auto ch : fcitx::utf8::MakeUTF8CharRange(word)) {
        if (!(ch >= 0x3400 && ch <= 0x9fff) && !(ch >= 0x20000 && ch <= 0x323af) &&
            ch != 0x3007) return false;
        ++length;
    }
    if (length < 2 || length > 16) return false;
    // Abbreviated input is fine. Only the resolved syllables go into the trie.
    std::string encoded;
    for (const auto &segment : ctx.selectedWordsWithPinyin()) encoded += segment.second;
    if (encoded.size() != 2 * length ||
        !PinyinEncoder::isValidUserPinyin(encoded.data(), encoded.size())) return false;
    auto full = ctx.selectedFullPinyin();
    auto *dict = ime_.dict();
    size_t d = 0;
    while (d < dict->dictSize() && !lookupWord(*dict, d, full, word)) ++d;
    if (d == dict->dictSize()) {
        try {
            dict->addWord(TrieDictionary::UserDict, full, word);
        } catch (const std::invalid_argument &) {
            return false;
        }
    }
#ifdef SOUXIN_HISTORY_WITH_CODE
    ime_.model()->history().addWithCode({{word, encoded}});
#else
    ime_.model()->history().add(std::vector<std::string>{word});
#endif
    return true;
}

bool Lexicon::canForget(const PinyinContext &ctx, const Choice &choice) const {
    if (ctx.selectedLength() || ctx.cursor() != ctx.size()) return false;
    if (choice.source == Source::Learned) return true;
    if (choice.source != Source::Local || choice.index >= ctx.candidatesToCursor().size())
        return false;
    if (preferences_.contains(ctx.userInput(), choice.text) ||
        !ime_.model()->history().isUnknown(choice.text)) return true;
    auto full = ctx.candidateFullPinyin(choice.index);
    return lookupWord(*ime_.dict(), TrieDictionary::UserDict, full, choice.text).has_value();
}

void Lexicon::forget(PinyinContext &ctx, const Choice &choice) {
    if (!canForget(ctx, choice)) return;
    auto code = ctx.userInput();
    std::string full;
    if (choice.source == Source::Local) full = ctx.candidateFullPinyin(choice.index);
    // Re-decode the same composition without a stale lattice or context bias.
    ctx.clear();
#ifndef SOUXIN_LEGACY_LIBIME
    ctx.clearContextWords();
#endif
    if (!full.empty() && lookupWord(*ime_.dict(), TrieDictionary::UserDict, full, choice.text))
        ime_.dict()->removeWord(TrieDictionary::UserDict, full, choice.text);
    ime_.model()->history().forget(choice.text);
    preferences_.forget(choice.text);
    dirty_ = true;
    ctx.type(code);
}

std::optional<std::string> Lexicon::choose(PinyinContext &ctx, const Choice &choice,
                                           bool learn, bool explicitSelection,
                                           const Preferences::Context &context) {
    auto text = choice.text;
    const bool local = choice.source == Source::Local;
    const bool segmented = ctx.selectedLength() != 0;
    if (local) {
        if (choice.index >= ctx.candidatesToCursor().size()) return {};
        ctx.selectCandidatesToCursor(choice.index);
        if (!ctx.selected()) return {};
        text = ctx.selectedSentence();
    }
    if (learn && choice.source != Source::Phrase) {
        const bool tracked = preferences_.observe(ctx.userInput(), text, context,
                                                  explicitSelection, currentHour());
        if (local) {
            // Writing a single-word correction to global libime history too
            // would bypass both its context boundary and its expiration.
            if (segmented) {
                if (!learnSegments(ctx, text)) ctx.learn();
            } else if (ctx.selectedWords().size() != 1 ||
                       (!tracked && !preferences_.contains(ctx.userInput(), text))) {
                ctx.learn();
            }
        }
        if (local || tracked) dirty_ = true;
    }
    ctx.clear();
    return text;
}
} // namespace souxin
