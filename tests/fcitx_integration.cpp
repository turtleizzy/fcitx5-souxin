#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

#include <fcitx-utils/event.h>
#include <fcitx/action.h>
#include <fcitx/addonmanager.h>
#include <fcitx/globalconfig.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputmethodentry.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <fcitx/statusarea.h>
#include <fcitx/userinterfacemanager.h>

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

    bool edge(KeySym sym, bool release, KeyStates states = KeyStates{}) {
        KeyEvent event(this, Key(sym, states), release);
        return keyEvent(event);
    }
    void tapShift() {
        edge(FcitxKey_Shift_L, false);
        edge(FcitxKey_Shift_L, true, KeyState::Shift);
    }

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
        auto word = list->candidate(index).text().toString();
#ifdef SOUXIN_LEGACY_FCITX
        auto mark = comment(index);
        if (!mark.empty()) word.resize(word.size() - mark.size() - 1);
#endif
        return word;
    }

    std::string comment(int index) {
        const auto &item = inputPanel().candidateList()->candidate(index);
#ifdef SOUXIN_LEGACY_FCITX
        auto text = item.text().toString();
        if (text.ends_with(" ☁")) return "☁";
        if (text.ends_with(" 短语")) return "短语";
        return {};
#else
        return item.comment().toString();
#endif
    }

    bool canForget(int index) {
#ifdef SOUXIN_LEGACY_FCITX
        // A repeated Ctrl+digit is consumed only for forgettable candidates,
        // without deleting a second word when the key is held down.
        return send(static_cast<KeySym>(FcitxKey_1 + index), {KeyState::Ctrl, KeyState::Repeat});
#else
        auto list = inputPanel().candidateList();
        return list && index < list->size() && list->toActionable() &&
               list->toActionable()->hasAction(list->candidate(index));
#endif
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
                std::cout << client.candidate(i);
            }
        }
        std::cout << '\n';
        client.reset();
        client.expectIdle();
        client.expectCommit("");
    }
}

void reserveShift(Instance &instance, const char *key) {
    RawConfig global;
    global["Hotkey/AltTriggerKeys/0"] = key;
    instance.globalConfig().load(global, true);
    require(Key(key).checkKeyList(instance.globalConfig().altTriggerKeys()),
            "test profile did not apply the global shortcut");
}

void testModes(Instance &instance, Client &client) {
    auto actions = client.statusArea().actions(StatusGroup::InputMethod);
    auto action = [&](const std::string &name) {
        auto *item = instance.userInterfaceManager().lookupAction(name);
        require(item && std::find(actions.begin(), actions.end(), item) != actions.end(),
                "input method status action not attached: " + name);
        return item;
    };
    auto *language = action("souxin-language");
    auto *width = action("souxin-width");
    auto *punctuation = action("souxin-punctuation");
    auto english = [&] { return language->isChecked(&client); };
    auto *engine = instance.inputMethodEngine(&client);
    auto checkIcon = [&](const std::string &expected) {
        require(instance.inputMethodEntry(&client)->icon() == "fcitx-souxin",
                "input method list lost the Souxin icon");
        require(instance.inputMethodIcon(&client) == expected && language->icon(&client) == expected,
                "wrong status icon for language mode");
    };
    checkIcon("fcitx-souxin");
    require(!english() && !width->isChecked(&client) && punctuation->isChecked(&client),
            "unexpected default modes");

    reserveShift(instance, "Shift+Shift_L");
    client.tapShift();
    require(!english(), "left Shift conflicted with the global shortcut");
    reserveShift(instance, "Shift+Shift_R");
    client.edge(FcitxKey_Shift_L, false);
    require(!client.send(FcitxKey_A, KeyState::Shift), "Shift+A was swallowed");
    client.edge(FcitxKey_Shift_L, true, KeyState::Shift);
    client.edge(FcitxKey_Shift_L, false);
    client.send(FcitxKey_Control_L, KeyState::Shift);
    client.edge(FcitxKey_Shift_L, true, KeyState::Shift);
    client.send(FcitxKey_Shift_L, KeyState::Ctrl);
    require(!english(), "modifier chord toggled language");
    client.tapShift();
    require(english() && language->shortText(&client) == "英文" &&
            engine->subModeLabel(*instance.inputMethodEntry(&client), client) == "英",
            "bare left Shift did not switch language");
    checkIcon("input-keyboard");
    for (auto key : {FcitxKey_e, FcitxKey_comma, FcitxKey_space, FcitxKey_Return})
        require(!client.send(key), "English input did not pass through");
    client.expectCommit("");
    client.expectIdle();
    language->activate(&client);
    require(!english(), "language status action had no effect");
    checkIcon("fcitx-souxin");

    client.type("tianqi");
    require(client.send(FcitxKey_period, KeyState::Ctrl), "missing punctuation shortcut");
    require(!punctuation->isChecked(&client), "punctuation status did not update");
    require(client.candidate(0) == "天气", "mode hotkey cleared the composition");
    client.press(FcitxKey_comma);
    client.expectCommit("天气,");
    require(!client.send(FcitxKey_comma), "English comma did not pass through");
    punctuation->activate(&client);
    client.press(FcitxKey_comma);
    client.expectCommit("、");

    client.edge(FcitxKey_Shift_L, false);
    require(client.send(FcitxKey_space, KeyState::Shift), "missing width shortcut");
    client.edge(FcitxKey_Shift_L, true, KeyState::Shift);
    require(!english() && width->isChecked(&client), "width shortcut changed language");
    client.press(FcitxKey_3);
    client.press(FcitxKey_period);
    client.press(FcitxKey_1);
    client.press(FcitxKey_space);
    client.expectCommit("３．１　");
    client.tapShift();
    client.type("hello");
    client.press(FcitxKey_space);
    client.expectCommit("ｈｅｌｌｏ　");
    width->activate(&client);
    client.tapShift();
    client.type("tianqi");
    client.press(FcitxKey_Left);
    client.press(FcitxKey_Left);
    client.press(FcitxKey_1);
    client.tapShift();
    client.expectCommit("天qi");
    client.expectIdle();
    client.tapShift();
    require(!english(), "failed to leave English mode");

    RawConfig options;
    options["LeftShiftSwitch"] = "False";
    options["FullWidth"] = "True";
    options["ChinesePunctuation"] = "False";
    options["FullWidthKeys/0"] = "Control+F9";
    engine->setConfig(options);
    client.tapShift();
    require(!english() && width->isChecked(&client) && !punctuation->isChecked(&client),
            "mode configuration was ignored");
    require(client.send(FcitxKey_F9, KeyState::Ctrl) && !width->isChecked(&client),
            "custom width shortcut did not override the default");
}

void testLearning(Instance &instance, Client &client, std::string_view scenario) {
    const bool terminal = scenario == "terminal-segments";
    const bool learn = terminal || scenario == "learn-segments";
    if (terminal) client.setCapabilityFlags(CapabilityFlag::Terminal);
    const bool locked = scenario == "learning-disabled";
    require(!client.send(FcitxKey_1, KeyState::Ctrl), "swallowed idle Ctrl+1");
    // The abbreviation has no correction pin. It can only benefit from
    // learning the complete word rather than the two component words.
    client.type("sjpg");
    require((client.candidate(0) == "世界苹果") != learn, "unexpected abbreviation result");
    if (learn) {
        client.press(FcitxKey_Escape);
        client.type("shijiepingguo");
        for (int i = 0; i < 7; ++i) client.press(FcitxKey_Left);
        require(client.candidate(0) == "世界", "missing first segment");
        client.press(FcitxKey_1);
        client.expectCommit("");
        require(client.candidate(0) == "苹果", "missing second segment");
        client.press(FcitxKey_space);
        client.expectCommit("世界苹果");
    } else if (locked) {
        require(!client.canForget(0) && !client.send(FcitxKey_1, KeyState::Ctrl),
                "learning disabled but forget still active");
        client.press(FcitxKey_Escape);
    } else {
        require(client.canForget(0), "missing learned candidate action");
        auto old = client.inputPanel().candidateList();
#ifdef SOUXIN_LEGACY_FCITX
        auto triggerStale = [&] { old->candidate(0).select(&client); };
#else
        auto *menu = old->toActionable();
        auto actions = menu->candidateActions(old->candidate(0));
        require(actions.size() == 1, "missing forget action");
        auto triggerStale = [&] { menu->triggerAction(old->candidate(0), actions.front().id()); };
#endif
        client.setCapabilityFlags(CapabilityFlag::Sensitive);
        client.expectIdle();
        triggerStale();
        client.expectCommit("");
        client.setCapabilityFlags(CapabilityFlag::Terminal);
        client.type("sjpg");
        require(!client.canForget(0) && !client.send(FcitxKey_1, KeyState::Ctrl),
                "terminal should not modify learning data");
        client.setCapabilityFlags(CapabilityFlag::NoFlag);
        client.type("sjpg");
        triggerStale();
        client.expectCommit("");
        require(client.candidate(0) == "世界苹果" && client.canForget(0),
                "stale candidate action was applied");
        if (scenario == "forget-key") {
            require(client.send(FcitxKey_1, {KeyState::Ctrl, KeyState::Repeat}) &&
                        client.candidate(0) == "世界苹果", "auto-repeat forgot a word");
            require(client.send(FcitxKey_1, KeyState::Ctrl), "unhandled forget key");
        } else {
#ifdef SOUXIN_LEGACY_FCITX
            // No candidate menu in Fcitx 5.1.7. Exercise the full spelling in
            // addition to the abbreviation tested by the first pass.
            client.press(FcitxKey_Escape);
            client.type("shijiepingguo");
            require(client.candidate(0) == "世界苹果" && client.send(FcitxKey_1, KeyState::Ctrl),
                    "failed to forget the full spelling");
            client.press(FcitxKey_Escape);
            client.type("sjpg");
#else
            auto list = client.inputPanel().candidateList();
            list->toActionable()->triggerAction(list->candidate(0), actions.front().id());
#endif
        }
        client.expectCommit("");
        require(client.candidate(0) != "世界苹果", "forgotten preference still active");
        client.press(FcitxKey_Return);
        client.expectCommit("sjpg");
    }
    instance.save();
}

void testContext(Instance &instance, Client &client, bool train) {
    // Candidate order varies across system dictionaries. Accept a matching
    // prefix with Space, but always use a number or click for the correction.
    auto select = [&](std::string_view code, const std::string &word, bool click = false) {
        client.type(code);
        auto list = client.inputPanel().candidateList();
        int i = 0;
        while (list && i < list->size() && client.candidate(i) != word) ++i;
        require(list && i < list->size(), "context fixture missing " + word);
        if (click) list->candidate(i).select(&client);
        else if (i == 0 && code != "lianjie") client.press(FcitxKey_space);
        else client.press(static_cast<KeySym>(FcitxKey_1 + i));
        client.expectCommit(word);
        client.expectIdle();
    };
    auto page = [&] { select("wangye", "网页"); };
    auto database = [&] { select("shujuku", "数据库"); };
    auto possessive = [&] { select("de", "的"); };
    auto check = [&](const std::string &expected) {
        client.type("lianjie");
        auto first = client.candidate(0);
        require(first == expected, "expected contextual " + expected + ", got " + first);
        client.press(FcitxKey_Escape);
        client.expectIdle();
    };
    auto example = [&](const std::string &word, bool click = false) {
        if (train) {
            select("lianjie", word, click);
            client.reset();
        } else {
            check(word);
        }
    };
    // Reverse the usual collocations after 的. Keeping just the last word,
    // or one global correction, cannot pass all four cases after restart.
    page();
    example("链接", true);
    database();
    example("连接");
    page();
    possessive();
    example("连接");
    database();
    possessive();
    example("链接", true);
    example("联结");
    if (train) {
        instance.save();
        return;
    }

    page();
    client.press(FcitxKey_comma);
    client.expectCommit("，");
    check("联结");
    page();
    client.reset();
    check("联结");
    page();
    require(!client.send(FcitxKey_v, KeyState::Ctrl), "swallowed paste shortcut");
    check("联结");
    page();
    client.setCapabilityFlags(CapabilityFlag::Terminal);
    select("lianjie", "连结");
    client.setCapabilityFlags(CapabilityFlag::NoFlag);
    check("联结");
    page();
    client.setCapabilityFlags(CapabilityFlag::Sensitive);
    client.setCapabilityFlags(CapabilityFlag::NoFlag);
    check("联结");

    auto *engine = instance.inputMethodEngine(&client);
    RawConfig options;
    page();
    options["Learning"] = "False";
    engine->setConfig(options);
    check("联结");
    page();
    check("联结");
    select("lianjie", "连结");
    options["Learning"] = "True";
    engine->setConfig(options);
    check("联结");

    page();
    possessive();
    client.type("lianjie");
    require(client.candidate(0) == "连接" && client.canForget(0) &&
            client.send(FcitxKey_1, KeyState::Ctrl), "cannot forget contextual choice");
    client.expectCommit("");
    client.press(FcitxKey_Escape);
    database();
    possessive();
    check("链接");
    instance.save();
}

void testCustom(Instance &instance, Client &client) {
    client.type("nihao");
    require(client.candidate(1) == "备用文本" && client.candidate(2) == "你好",
            "duplicate local candidate shifted an earlier shortcut");
    require(client.comment(1) == "短语", "shortcut not marked");
    require(!client.canForget(1) && !client.send(FcitxKey_2, KeyState::Ctrl),
            "shortcut offered for deletion");
    client.press(FcitxKey_2);
    client.expectCommit("备用文本");
    client.type("xi'an");
    require(client.candidate(0) == "西安" && client.candidate(1) == "溪鞍",
            "imported pronunciation with an explicit boundary was not promoted");
    require(!client.canForget(1), "unlearned imported entry offered for deletion");
    client.press(FcitxKey_2);
    client.expectCommit("溪鞍");
    client.type("xi'an");
    int imported = client.candidate(0) == "溪鞍" ? 0 : 1;
    require(client.candidate(imported) == "溪鞍" && client.canForget(imported),
            "imported choice did not learn");
    require(client.send(static_cast<KeySym>(FcitxKey_1 + imported), KeyState::Ctrl),
            "did not forget imported preference");
    require(client.candidate(0) == "西安" && client.candidate(1) == "溪鞍" && !client.canForget(1),
            "forget changed imported dictionary or failed to reset preference");
    client.press(FcitxKey_Escape);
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
    testModes(instance, client);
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
    if (scenario == "english") {
        reserveShift(instance, "Shift+Shift_R");
        client.tapShift();
        client.expectCommit(code);
        for (char c : code)
            require(!client.send(static_cast<KeySym>(c)), "English key started a composition");
    }
    if (scenario == "privacy-change") client.setCapabilityFlags(CapabilityFlag::Sensitive);
    if (scenario == "focus-loss") client.focusOut();
    const bool dropped = scenario == "privacy-change" || scenario == "focus-loss" ||
                         scenario == "english";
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
            auto mark = client.comment(i);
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
        auto mark = client.comment(1);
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
        client.type("shi");
        require(client.canForget(0), "system choice did not learn");
#ifndef SOUXIN_LEGACY_FCITX
        auto list = client.inputPanel().candidateList();
        auto *menu = list->toActionable();
        auto &entry = list->candidate(0);
        auto action = menu->candidateActions(entry).front().id();
#endif
        client.press(FcitxKey_Page_Down);
#ifndef SOUXIN_LEGACY_FCITX
        menu->triggerAction(entry, action);
#endif
        require(!client.send(FcitxKey_1, KeyState::Ctrl), "forgot entry from wrong page");
        client.press(FcitxKey_Page_Up);
        require(client.send(FcitxKey_1, KeyState::Ctrl), "failed to forget system preference");
        require(client.candidate(0) == "是", "did not restore system ordering");
        client.press(FcitxKey_Escape);
    } else if (scenario == "terminal-segments" || scenario == "learn-segments" ||
               scenario == "forget-key" || scenario == "forget-menu" ||
               scenario == "learning-disabled") {
#ifdef SOUXIN_LEGACY_FCITX
        if (scenario == "forget-menu") scenario = "forget-full-key";
#endif
        testLearning(instance, client, scenario);
    } else if (scenario == "train-context" || scenario == "check-context") {
        testContext(instance, client, scenario == "train-context");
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
