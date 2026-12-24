#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace souxin {

struct Phrase {
    int position;
    std::string text;
};
struct Mark {
    std::string first;
    std::string second;
};

struct Mappings {
    std::map<std::string, std::vector<Phrase>> phrases;
    std::unordered_map<char, Mark> marks;

    Mappings();
    void load(const std::filesystem::path &directory);
    bool isPhrasePrefix(const std::string &code) const;

private:
    bool addMark(const std::string &line);
};

struct Punctuation {
    bool afterDigit = false;
    std::unordered_set<char> opened;
    std::string convert(char key, const Mappings &rules, bool chinese, bool smart, bool fullWidth);
};

bool validText(const std::string &str);
bool isCode(const std::string &str);

} // namespace souxin
