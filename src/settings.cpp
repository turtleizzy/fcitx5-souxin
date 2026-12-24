#include "settings.h"
#include "defaults.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <fcitx-utils/log.h>
#include <fcitx-utils/utf8.h>

namespace souxin {

bool validText(const std::string &s) {
    return !s.empty() && s.size() <= 4096 && fcitx::utf8::validate(s) &&
           std::none_of(s.begin(), s.end(), [](unsigned char c) {
               return c < 0x20 || c == 0x7f;
           });
}

bool Mappings::isPhrasePrefix(const std::string &code) const {
    // A pause midway through a shortcut must not send the partial code.
    auto it = phrases.lower_bound(code);
    return it != phrases.end() && it->first.starts_with(code);
}

bool isCode(const std::string &s) {
    return !s.empty() && s.size() <= 96 &&
           s.find_first_not_of("abcdefghijklmnopqrstuvwxyz") == std::string::npos;
}

bool Mappings::addMark(const std::string &line) {
    if (line.size() < 3 || line[1] != '\t' || line[0] < '!' || line[0] > '~' ||
        !std::ispunct(static_cast<unsigned char>(line[0]))) return false;
    auto sep = line.find('\t', 2);
    auto first = line.substr(2, sep - 2);
    auto second = sep == std::string::npos ? "" : line.substr(sep + 1);
    if (!validText(first) || (sep != std::string::npos && !validText(second))) return false;
    marks[line.front()] = {std::move(first), std::move(second)};
    return true;
}

Mappings::Mappings() {
    std::istringstream input(defaultPunctuation);
    for (std::string line; std::getline(input, line);) addMark(line);
}

static void readLines(const std::filesystem::path &path, auto parse) {
    std::ifstream in(path);
    size_t number = 0;
    for (std::string line; std::getline(in, line);) {
        if (++number == 1 && line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3);
        if (line.ends_with('\r')) line.pop_back();
        if (line.empty() || line.starts_with("# ")) continue;
        if (!parse(line)) {
            FCITX_WARN() << "souxin: skipped invalid line " << number << " in "
                         << path.filename().string();
        }
    }
}

void Mappings::load(const std::filesystem::path &dir) {
    *this = Mappings{};
    readLines(dir / "phrases.tsv", [this](const std::string &line) {
        auto sep = line.find_first_of(",\t");
        if (sep == std::string::npos) return false;
        auto key = line.substr(0, sep);
        if (!isCode(key)) return false;
        int position = 1;
        if (line[sep] == ',') {
            if (sep + 2 >= line.size() || line[sep + 2] != '=' ||
                line[sep + 1] < '1' || line[sep + 1] > '9') return false;
            position = line[sep + 1] - '0';
            sep += 2;
        }
        auto value = line.substr(sep + 1);
        if (!validText(value)) return false;
        auto &entries = phrases[key];
        if (std::none_of(entries.begin(), entries.end(),
                         [&](const Phrase &p) { return p.text == value; })) {
            entries.push_back({position, std::move(value)});
        }
        return true;
    });
    for (auto &[key, entries] : phrases) {
        std::stable_sort(entries.begin(), entries.end(), [](const Phrase &a, const Phrase &b) {
            return a.position < b.position;
        });
    }
    readLines(dir / "punctuation.tsv", [this](const std::string &line) {
        return addMark(line);
    });
}

std::string Punctuation::convert(char key, const Mappings &rules, bool chinese, bool smart,
                                 bool fullWidth) {
    bool decimal = smart && afterDigit && key == '.';
    afterDigit = false;
    auto it = rules.marks.find(key);
    if (!chinese || decimal || it == rules.marks.end()) {
        if (fullWidth && key >= ' ' && key <= '~')
            return fcitx::utf8::UCS4ToUTF8(key == ' ' ? 0x3000 : 0xfee0 + key);
        return std::string(1, key);
    }
    // Explicit punctuation mappings stay verbatim, even in full-width mode.
    const auto &mark = it->second;
    if (!mark.second.empty() && !opened.insert(key).second) {
        opened.erase(key);
        return mark.second;
    }
    return mark.first;
}
} // namespace souxin
