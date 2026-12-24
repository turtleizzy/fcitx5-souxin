#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

#include <fcitx-utils/event.h>
#include <fcitx/addonmanager.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>

namespace {
using namespace fcitx;

void require(bool ok, const std::string &message) {
    if (!ok) {
        throw std::runtime_error(message);
    }
}

// Deliver events through Fcitx itself. Only the application's end of the
// protocol is a test double, so candidate callbacks and commits are real.
class Client final : public InputContext {
public:
    explicit Client(Instance &instance)
        : InputContext(instance.inputContextManager(), "souxin-test") {
        created();
    }
    ~Client() override { destroy(); }
    const char *frontend() const override { return "souxin-test"; }

    bool send(KeySym sym, KeyStates states = KeyStates{}) {
        Key key(sym, states);
        KeyEvent press(this, key);
        bool handled = keyEvent(press);
        KeyEvent release(this, key, true);
        keyEvent(release);
        return handled;
    }

    void press(KeySym sym) { require(send(sym), "unhandled key: " + Key(sym).toString()); }
    void type(std::string_view ascii) {
        for (char c : ascii) {
            press(static_cast<KeySym>(c));
        }
    }

    std::string candidate(int index) {
        auto list = inputPanel().candidateList();
        require(list && list->size() > index, "missing candidate " + std::to_string(index));
        return list->candidate(index).text().toString();
    }

    void expectCommit(const std::string &expected) {
        require(committed_ == expected,
                "expected commit [" + expected + "], got [" + committed_ + "]");
        committed_.clear();
    }
    void expectIdle() {
        auto &panel = inputPanel();
        auto list = panel.candidateList();
        require(panel.clientPreedit().empty() && panel.preedit().empty() &&
                    (!list || list->empty()),
                "unexpected preedit or candidates");
    }

private:
    void commitStringImpl(const std::string &text) override { committed_ += text; }
    void deleteSurroundingTextImpl(int, unsigned int) override {}
    void forwardKeyImpl(const ForwardKeyEvent &) override {}
    void updatePreeditImpl() override {}
    std::string committed_;
};

void testDefault(Instance &instance, Client &client) {
    client.type("nihao");
    require(client.candidate(0) == "你好", "expected 你好 as first candidate");
    client.expectCommit("");
    client.press(FcitxKey_space);
    client.expectCommit("你好");
    client.expectIdle();
    client.press(FcitxKey_comma);
    client.expectCommit("，");

    client.type("nihao");
    client.press(FcitxKey_period);
    client.expectCommit("你好。");
    require(!client.send(FcitxKey_3) && !client.send(FcitxKey_period),
            "decimal input should pass through");
    client.expectCommit("");
    client.press(FcitxKey_period);
    client.expectCommit("。");

    // The default page has only five positions, so 9 is a literal digit.
    client.type("nihao9");
    client.expectCommit("你好9");
    client.expectIdle();
    require(!client.send(FcitxKey_period), "lost decimal after unassigned digit");

    client.setCapabilityFlags(CapabilityFlag::Preedit);
    client.type("niho");
    require(!client.inputPanel().clientPreedit().empty(), "no client preedit");
    client.press(FcitxKey_Left);
    client.press(FcitxKey_a);
    client.press(FcitxKey_End);
    client.press(FcitxKey_space);
    client.expectCommit("你好");
    client.type("xi'an");
    auto list = client.inputPanel().candidateList();
    require(client.candidate(0) == "西安", "explicit syllable boundary ignored");
    list->candidate(0).select(&client);
    client.expectCommit("西安");
    // A delayed click on the old panel cannot select a new composition.
    client.type("ni");
    list->candidate(0).select(&client);
    client.expectCommit("");
    client.press(FcitxKey_Escape);
    client.type("nihao");
    for (int i = 0; i < 3; ++i) client.press(FcitxKey_Left);
    client.press(FcitxKey_1);
    client.expectCommit("");
    require(client.candidate(0) == "好", "lost remainder after partial selection");
    client.press(FcitxKey_space);
    client.expectCommit("你好");
    // Cancelling a segment should restore normal Space behavior. The runner
    // checks that this automatic choice wasn't saved as a pinned correction.
    client.type("tianqi");
    client.press(FcitxKey_Left);
    client.press(FcitxKey_Left);
    client.press(FcitxKey_1);
    client.expectCommit("");
    client.press(FcitxKey_BackSpace);
    client.press(FcitxKey_End);
    client.press(FcitxKey_space);
    client.expectCommit("天气");
    client.setCapabilityFlags(CapabilityFlag::NoFlag);

    client.type("linuxx");
    client.press(FcitxKey_BackSpace);
    client.press(FcitxKey_Return);
    client.expectCommit("linux");
    client.type("ni");
    client.press(FcitxKey_Escape);
    client.expectIdle();
    client.expectCommit("");

    client.type("shi");
    auto first = client.candidate(0);
    client.press(FcitxKey_Page_Down);
    require(client.candidate(0) != first, "PageDown did not advance");
    auto second = client.candidate(1);
    client.press(FcitxKey_Page_Up);
    require(client.candidate(0) == first, "PageUp did not return to first page");
    client.press(FcitxKey_Page_Down);
    client.press(FcitxKey_2);
    client.expectCommit(second);
    client.expectIdle();
    client.type("shi");
    client.press(FcitxKey_space);
    client.expectCommit(second);
    instance.save();

    client.setCapabilityFlags({CapabilityFlag::Preedit, CapabilityFlag::Terminal});
    client.type("nihao");
    client.setCapabilityFlags(CapabilityFlag::Preedit);
    client.expectIdle();
    client.type("nihao");
    client.setCapabilityFlags({CapabilityFlag::Sensitive, CapabilityFlag::Preedit});
    client.expectIdle();
    client.focusOut();
    client.expectCommit("");
    client.focusIn();
    client.setCapabilityFlags(CapabilityFlag::Preedit);
    client.type(std::string(97, 'a'));
    client.expectCommit(std::string(97, 'a'));
    client.expectIdle();

    require(!client.send(FcitxKey_c, KeyState::Ctrl), "Ctrl+C was swallowed");
    for (auto flag : {CapabilityFlag::Password, CapabilityFlag::Sensitive}) {
        client.setCapabilityFlags(flag);
        require(instance.inputMethod(&client) == "souxin", "privacy test bypassed the engine");
        require(!client.send(FcitxKey_n), "private field consumed a letter");
        require(!client.send(FcitxKey_comma), "private field consumed punctuation");
        client.expectCommit("");
        client.expectIdle();
    }
}

void dumpCandidates(Client &client) {
    // One row per input. Never select anything, so earlier queries cannot
    // teach the engine or supply context to later queries.
    for (std::string code; std::getline(std::cin, code);) {
        client.type(code);
        auto list = client.inputPanel().candidateList();
        if (list) {
            for (int i = 0; i < 5 && i < list->size(); ++i) {
                if (i)
                    std::cout << '\t';
                std::cout << list->candidate(i).text().toString();
            }
        }
        std::cout << '\n';
        client.reset();
        client.expectIdle();
        client.expectCommit("");
    }
}

void testCustom(Instance &instance, Client &client) {
    client.type("nihao");
    require(client.candidate(1) == "备用文本" && client.candidate(2) == "你好",
            "duplicate local candidate shifted an earlier shortcut");
    client.press(FcitxKey_2);
    client.expectCommit("备用文本");
    client.type("xi'an");
    require(client.candidate(0) == "西安" && client.candidate(1) == "溪鞍",
            "imported pronunciation with an explicit boundary was not promoted");
    client.press(FcitxKey_2);
    client.expectCommit("溪鞍");
    client.press(FcitxKey_comma);
    client.expectCommit("、");
    require(client.send(FcitxKey_quotedbl, KeyState::Shift), "missing opening quote");
    client.expectCommit("『");
    client.type("zdy");
    client.press(FcitxKey_space);
    client.expectCommit("自定义短语");
    require(client.send(FcitxKey_quotedbl, KeyState::Shift), "missing closing quote");
    client.expectCommit("』");
    client.type("dz");
    client.press(FcitxKey_2);
    client.expectCommit("备用地址");
    client.type("souxinshuangqiao");
    client.press(FcitxKey_space);
    client.expectCommit("搜新霜桥");

    // A new dictionary cannot invalidate an in-flight set of choices.
    client.type("zdy");
    auto settings = std::filesystem::path(std::getenv("XDG_CONFIG_HOME")) / "fcitx5/souxin";
    std::ofstream(settings / "phrases.tsv") << "zdy\t重新载入\n";
    instance.reloadAddonConfig("souxin");
    client.press(FcitxKey_space);
    client.expectCommit("自定义短语");
    client.type("zdy");
    client.press(FcitxKey_space);
    client.expectCommit("重新载入");
}

void testCloud(Instance &instance, Client &client, std::string_view scenario) {
    auto &loop = instance.eventLoop();
    if (scenario == "terminal") {
        client.setCapabilityFlags(CapabilityFlag::Terminal);
    } else if (scenario == "email") {
        client.setCapabilityFlags(CapabilityFlag::Email);
    } else if (scenario == "url") {
        client.setCapabilityFlags(CapabilityFlag::Url);
    }

    const bool replay = scenario == "probe";
    std::string code = scenario == "short" ? "nihao" : "woaizhongguo";
    if (scenario == "shortcut-prefix") code = "woaizhong";
    if (scenario == "imported") code = "qianwen";
    std::string target, expected = "我爱钟果";
    if (replay) {
        std::getline(std::cin, code);
        std::getline(std::cin, target);
        require(std::cin && code.size() >= 6 && code.size() <= 64 &&
                    code.find_first_not_of("abcdefghijklmnopqrstuvwxyz") == std::string::npos,
                "invalid probe input");
    }
    client.type(code);
    if (scenario == "privacy-change") client.setCapabilityFlags(CapabilityFlag::Sensitive);
    if (scenario == "focus-loss") client.focusOut();
    const bool dropped = scenario == "privacy-change" || scenario == "focus-loss";
    if (scenario == "page") {
        client.press(FcitxKey_Page_Down);
        client.press(FcitxKey_Page_Up);
    }
    auto first = dropped ? std::string{} : client.candidate(0);
    auto second = dropped ? std::string{} : client.candidate(1);
    std::string offline[5];
    if (replay) {
        auto list = client.inputPanel().candidateList();
        for (int i = 0; i < 5 && i < list->size(); ++i)
            offline[i] = client.candidate(i);
    }
    if (scenario == "shortcut") {
        require(first == "离线短语", "missing private shortcut");
    }
    bool cancelled = false;
    std::unique_ptr<EventSourceIO> trigger;
    if (scenario == "stale") {
        // The fake server signals only after reading the request. Hold its
        // reply until Escape has been delivered, regardless of machine speed.
        trigger = loop.addIOEvent(0, IOEventFlag::In, [&](auto *, int, auto) {
            if (std::cin.get() == 'x') {
                cancelled = client.send(FcitxKey_Escape);
                std::cout << "cancelled" << std::endl;
            }
            return false;
        });
    }

    // Let Fcitx timers and the addon's asynchronous callbacks run.
    auto delay = replay || scenario == "cloud" || scenario == "stale" || scenario == "timeout"
                     ? 1200000 : 350000;
    auto timer = loop.addTimeEvent(CLOCK_MONOTONIC, now(CLOCK_MONOTONIC) + delay, 10000,
                                   [&](auto *, uint64_t) {
                                       loop.exit();
                                       return false;
                                   });
    loop.exec();
    client.expectCommit("");
    if (dropped) {
        client.expectIdle();
        return;
    }
    if (scenario == "stale") {
        require(cancelled, "did not cancel pending cloud request");
        client.expectIdle();
        return;
    }
    require(client.candidate(0) == first, "cloud reordered the first candidate");
    if (scenario == "multiple") {
        require(client.candidate(1) == "我爱钟果" && client.candidate(2) == second &&
                client.candidate(3) == "我爱钟国" && client.candidate(4) == "我爱忠果",
                "multi-candidate merge lost an alternative");
        client.press(FcitxKey_5);
        client.expectCommit("我爱忠果");
        client.expectIdle();
        // The event loop has exited. Check learning on a fresh instance.
        instance.save();
        return;
    }
    if (scenario == "imported") {
        require(second == "千问" && client.candidate(1) == second &&
                client.candidate(2) == "倩文", "cloud displaced an exact dictionary match");
        client.press(FcitxKey_2);
        client.expectCommit("千问");
        return;
    }
    if (scenario == "shortcut-prefix") {
        client.type("guo");
        client.press(FcitxKey_space);
        client.expectCommit("离线短语");
        return;
    }
    if (scenario == "duplicate") {
        require(first == "我爱中国", "fixture did not match offline candidate");
    }
    if (replay) {
        require(bool(std::getline(std::cin, expected)), "missing expected response");
        require(first == target, "local first candidate differs from target: " + first);
        auto list = client.inputPanel().candidateList();
        int selected = -1;
        std::cout << "本地候选";
        for (int i = 0; i < 5 && !offline[i].empty(); ++i)
            std::cout << "  " << i + 1 << ". " << offline[i];
        std::cout << "\n合并之后";
        for (int i = 0; i < 5 && i < list->size(); ++i) {
            auto mark = list->candidate(i).comment().toString();
            std::cout << "  " << i + 1 << ". " << client.candidate(i) << mark;
            if (client.candidate(i) == expected && mark == "☁") selected = i;
        }
        std::cout << '\n';
        if (std::getenv("SOUXIN_PROBE_TOP5")) {
            for (const auto &word : offline)
                require(word != expected, "cloud target was already in local top five");
            require(selected > 0, "missing cloud-marked target in top five");
        } else {
            require(selected == 1, "missing cloud-marked second candidate");
        }
        client.press(static_cast<KeySym>(FcitxKey_1 + selected));
        client.expectCommit(expected);
        client.expectIdle();
        std::cout << "按 " << selected + 1 << " 上屏  " << expected << '\n';
        return;
    }
    if (scenario == "cloud") {
        require(client.candidate(1) == expected, "missing cloud candidate");
        auto mark = client.inputPanel().candidateList()->candidate(1).comment().toString();
        require(mark == "☁", "second candidate does not carry the cloud marker");
        client.press(FcitxKey_2);
        client.expectCommit(expected);
        client.expectIdle();
    } else {
        require(client.candidate(1) == second, "unexpected cloud candidate");
        client.press(FcitxKey_space);
        client.expectCommit(first);
    }
}
} // namespace

int main(int argc, char *argv[]) try {
    require(argc == 2 && std::getenv("SOUXIN_TEST_HOME"),
            "run through tests/run_fcitx.py in an isolated profile");
    std::string_view scenario(argv[1]);
    bool builtin = scenario == "rank-pinyin";
    const char *name = builtin ? "pinyin" : "souxin";
    char disable[] = "--disable=all";
    char enable[] = "--enable=souxin";
    char pinyin[] = "--enable=pinyin,punctuation";
    char *args[]{argv[0], disable, builtin ? pinyin : enable, nullptr};
    Instance instance(3, args);
    instance.addonManager().registerDefaultLoader(nullptr);
    instance.initialize();
    Client client(instance);
    client.focusIn();
    instance.setCurrentInputMethod(&client, name, true);
    require(instance.inputMethod(&client) == name && instance.inputMethodEngine(&client),
            "failed to load the requested addon");
    if (scenario == "default") {
        testDefault(instance, client);
    } else if (scenario == "persisted") {
        std::string learned;
        std::getline(std::cin, learned);
        client.type("shi");
        client.press(FcitxKey_space);
        client.expectCommit(learned);
    } else if (scenario == "custom") {
        testCustom(instance, client);
    } else if (scenario == "rank-souxin" || builtin) {
        dumpCandidates(client);
    } else {
        testCloud(instance, client, scenario);
    }
    client.focusOut();
    if (scenario.starts_with("rank-"))
        return 0;
    std::cout << "Fcitx integration passed (" << scenario << ")\n";
    return 0;
} catch (const std::exception &e) {
    std::cerr << "Fcitx integration failed: " << e.what() << '\n';
    return 1;
}
