#include "preferences.h"

#include <algorithm>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
using namespace souxin;
using Context = Preferences::Context;
constexpr Hour day = 24;
constexpr Hour now = 450000;
const Context web{"网页"};

void require(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}

void ranking() {
    Preferences prefs;
    require(!prefs.observe("lianjie", "连接", web, false, now), "learned automatic default");
    prefs.observe("lianjie", "链接", web, true, now);
    require(!prefs.best("lianjie", {"数据库"}, now), "unrelated context");
    require(!prefs.best("lianjie", {}, now), "context became global");
    prefs.observe("lianjie", "廉洁", {}, true, now);
    prefs.observe("lianjie", "连接", {"数据库"}, true, now);
    prefs.observe("lianjie", "联结", {"打开", "网页"}, true, now);
    auto first = [&](const Context &ctx, Hour at = now) {
        auto pref = prefs.best("lianjie", ctx, at);
        require(pref && !pref->alternative, "expected personal first result");
        return pref->word;
    };
    require(first({}) == "廉洁" && first(web) == "链接" &&
            first({"数据库"}) == "连接" && first({"打开", "网页"}) == "联结",
            "context or global preference masked another");
    require(first({"复制", "网页"}) == "链接", "lost last word backoff");
    auto other = prefs.best("lianjie", {"网络"}, now);
    require(other && other->alternative, "generic correction displaced contextual first");
    require(prefs.observe("lianjie", "链接", {"复制", "网页"}, false, now + 20 * day),
            "failed to reinforce a matched suffix");
    require(first(web, now + 31 * day) == "链接", "regular confirmations did not extend life");
    for (int i = 0; i < 10; ++i)
        prefs.observe("lianjie", "连接", {"数据库"}, true, now);
    prefs.observe("lianjie", "链接", {"数据库"}, true, now);
    require(first({"数据库"}) == "链接", "could not correct a frequent choice");
    prefs.observe("lianjie", "廉洁", {"党员", "的"}, true, now);
    other = prefs.best("lianjie", {"数据库", "的"}, now);
    require(other && other->alternative, "common suffix overrode a different topic");
    prefs.observe("lj", "链接", web, true, now);
    prefs.forget("链接");
    require(!prefs.contains("lj", "链接") && !prefs.contains("lianjie", "链接"),
            "did not forget all spellings");
    prefs.forget("打开");
    require(!prefs.contains("lianjie", "联结"), "older context survived forget");
    prefs.forget("的");
    other = prefs.best("lianjie", {"党员", "的"}, now);
    require(other && other->alternative && first({}) == "廉洁",
            "forget should remove the suffix but preserve the unrelated generic choice");
}

void decay() {
    Preferences prefs;
    prefs.observe("lianjie", "链接", web, true, now);
    auto result = [&](int days) { return prefs.best("lianjie", web, now + days * day); };
    require(result(30) && !result(30)->alternative, "premature decay");
    require(result(31) && result(31)->alternative, "old correction still first");
    require(!result(61), "old correction still promoted");
    prefs.observe("lianjie", "链接", web, true, now);
    require(result(60) && !result(60)->alternative, "ignored frequency");
    prefs.setHalfLife(7);
    require(result(14) && !result(14)->alternative && !result(22), "custom half-life");
    std::ostringstream out;
    prefs.save(out, now + 29 * day);
    prefs.setHalfLife(180);
    require(out.str().empty() && !result(29), "expired preference revived after save");

    // A recent single correction can beat a slightly stronger but older one.
    // A day later the temporary bonus has halved.
    std::istringstream competing("ku\t哭\t449760\t1600\t0\t0\nku\t库\t450000\t1000\t0\t0\n");
    prefs.setHalfLife(30);
    prefs.load(competing, now, now);
    require(prefs.best("ku", {}, now).value().word == "库" &&
            prefs.best("ku", {}, now + day).value().word == "哭", "recent boost not transient");
}

void storage() {
    Preferences prefs;
    std::istringstream input(
        "lianjie\t链接\n"
        "skip\tbad\t1\t1000\t0\n"
        "skip\tbad\t1\t1000\t0\t1\n"
        "skip\tbad\t-1\t1000\t0\t0\n"
        "skip\tbad\t1\t9999999\t0\t0\n"
        "skip\tbad\t1\t1000\t0\t0extra\n"
        "skip\tbad\t12345678901234567890123\t1000\t0\t0\n"
        "skip\tbad\x01\n"
        "clock\t时间\t460000\t1000\t0\t0\n");
    prefs.load(input, now - 20 * day, now);
    require(!prefs.contains("skip", "bad"), "accepted malformed data");
    require(!prefs.best("lianjie", {}, now).value().alternative &&
            prefs.best("lianjie", {}, now + 11 * day).value().alternative,
            "legacy migration lost the original age");
    require(!prefs.best("clock", {}, now + 61 * day), "future timestamp prevented decay");
    require(!prefs.observe("xi''an", "西安", {}, true, now), "invalid syllable boundary");
    prefs.observe("xi'an", "西安", {"打开", "地图"}, true, now);
    std::ostringstream out;
    prefs.save(out, now);
    require(out.str().find("地图") == std::string::npos && out.str().find("打开") == std::string::npos,
            "stored preceding text verbatim");
    std::istringstream saved(out.str());
    prefs.load(saved, now, now);
    require(prefs.best("xi'an", {"打开", "地图"}, now).value().word == "西安" &&
            !prefs.best("xi'an", {}, now), "lost context after restart");
    for (int i = 0; i < 100; ++i)
        prefs.observe("ma", std::to_string(i), {std::to_string(i)}, true, now);
    std::ostringstream bounded;
    prefs.save(bounded, now);
    auto data = bounded.str();
    require(std::count(data.begin(), data.end(), '\n') == 67, "per-code capacity");

    Preferences full;
    for (int i = 0; i < 4096; ++i) {
        std::string code{char('a' + i % 26), char('a' + i / 26 % 26), char('a' + i / 676)};
        full.observe(code, "词", {}, true, i == 0 ? now - day : now);
    }
    full.observe("new", "新", {}, true, now);
    require(!full.contains("aaa", "词") && full.contains("new", "新"),
            "global capacity should evict the weakest entry");
}
} // namespace

int main() try {
    ranking();
    decay();
    storage();
    return 0;
} catch (const std::exception &e) {
    std::cerr << "preferences: " << e.what() << '\n';
    return 1;
}
