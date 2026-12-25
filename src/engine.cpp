#include "cloud.h"
#include "lexicon.h"

#include <algorithm>
#include <utility>
#include <fcitx-config/iniparser.h>
#include <fcitx-config/configuration.h>
#include <fcitx/action.h>
#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/globalconfig.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputcontextproperty.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <fcitx/statusarea.h>
#include <fcitx/userinterfacemanager.h>

namespace souxin {
using namespace fcitx;
namespace {

FCITX_CONFIGURATION(Settings,
    ExternalOption dictionaryEditor{this, "DictionaryManager", "个人词条和细胞词库",
                                    SOUXIN_BINDIR "/souxin-dict-gui"};
    ExternalOption punctuationEditor{this, "PunctuationEditor", "标点符号管理",
                                     SOUXIN_BINDIR "/souxin-punctuation"};
    Option<int, IntConstrain> pageSize{this, "PageSize", "每页候选数", 5, IntConstrain(3, 9)};
    Option<bool> learning{this, "Learning", "学习选词和组词", true};
    Option<int, IntConstrain> halfLife{this, "PreferenceHalfLifeDays", "选词偏好半衰期（天）",
                                         30, IntConstrain(1, 180)};
    Option<bool> shift{this, "LeftShiftSwitch", "轻按左 Shift 切换中英文（全局快捷键优先）", true};
    Option<bool> fullWidth{this, "FullWidth", "默认使用全角字符", false};
    KeyListOption widthKeys{this, "FullWidthKeys", "切换全半角",
        {Key(FcitxKey_space, KeyState::Shift)}, KeyListConstrain()};
    Option<bool> punctuation{this, "ChinesePunctuation", "中文模式默认使用中文标点", true};
    KeyListOption punctuationKeys{this, "PunctuationKeys", "切换中英文标点",
        {Key(FcitxKey_period, KeyState::Ctrl)}, KeyListConstrain()};
    Option<bool> decimal{this, "SmartDecimal", "数字后保留英文小数点", true};
    Option<bool> cloud{this, "EnableCloud", "向搜狗发送当前拼音获取云候选（实验性，需启动 souxin-cloud）", false};
    Option<int, IntConstrain> cloudCount{this, "CloudCount", "最多显示几条云候选", 3, IntConstrain(1, 3)};
)

constexpr char configPath[] = "conf/souxin.conf";
constexpr auto panelUI = UserInterfaceComponent::InputPanel;

bool privateInput(InputContext *ic) {
    return ic->capabilityFlags().testAny(
        CapabilityFlags{CapabilityFlag::PasswordOrSensitive, CapabilityFlag::Disable});
}

bool allowPersonalData(InputContext *ic) {
    return !privateInput(ic) && !ic->capabilityFlags().testAny(
        CapabilityFlags{CapabilityFlag::Terminal, CapabilityFlag::Email, CapabilityFlag::Url});
}

struct State final : InputContextProperty {
    State(libime::PinyinIME *ime, const Settings &settings)
        : ctx(ime), fullWidth(*settings.fullWidth), chinesePunctuation(*settings.punctuation) {
        ctx.setMaxSize(96);
    }
    void updateContext(const std::string &word = {}) {
        if (word.empty()) {
            context.clear();
        } else {
            if (context.size() == 2) context.erase(context.begin());
            context.push_back(word);
        }
#ifndef SOUXIN_LEGACY_LIBIME
        if (context.empty()) ctx.clearContextWords();
        else ctx.setContextWords(context);
#endif
    }
    libime::PinyinContext ctx;
    Preferences::Context context;
    Punctuation punctuation;
    CloudRequest request;
    uint64_t revision = 0;
    bool navigated = false;
    uint64_t shiftPressed = 0;
    bool english = false;
    bool fullWidth;
    bool chinesePunctuation;
};

// Keep the hotkey and status-area command on the same per-context state.
class ModeAction final : public Action {
public:
    using Flag = bool State::*;
    using Handler = std::function<void(InputContext *, Flag)>;
    ModeAction(Flag flag, const char *off, const char *on, const char *offIcon, const char *onIcon)
        : flag_(flag), texts_{off, on}, icons_{offIcon, onIcon} { setCheckable(true); }
    bool isChecked(InputContext *ic) const override {
        auto *state = ic ? ic->propertyAs<State>("souxin") : nullptr;
        return state && state->*flag_;
    }
    std::string shortText(InputContext *ic) const override { return texts_[isChecked(ic)]; }
    std::string icon(InputContext *ic) const override { return icons_[isChecked(ic)]; }
    void activate(InputContext *ic) override { if (ic) toggle(ic, flag_); }
    Handler toggle;

private:
    Flag flag_;
    const char *texts_[2];
    const char *icons_[2];
};

bool globalShortcut(const GlobalConfig &config, const Key &key) {
    return key.checkKeyList(config.triggerKeys()) || key.checkKeyList(config.altTriggerKeys()) ||
           key.checkKeyList(config.activateKeys()) || key.checkKeyList(config.deactivateKeys()) ||
           key.checkKeyList(config.enumerateForwardKeys()) || key.checkKeyList(config.enumerateBackwardKeys()) ||
           key.checkKeyList(config.enumerateGroupForwardKeys()) ||
           key.checkKeyList(config.enumerateGroupBackwardKeys()) ||
           key.checkKeyList(config.togglePreeditKeys());
}

class Candidate final : public CandidateWord {
public:
    using Callback = std::function<void(InputContext *, Choice, bool)>;
    Candidate(const Choice &choice, Callback choose)
        : CandidateWord(Text(choice.text)), choice_(choice), choose_(std::move(choose)) {
        const char *mark = choice.source == Source::Cloud ? "☁" :
                           choice.source == Source::Phrase ? "短语" : nullptr;
        if (!mark) return;
#ifdef SOUXIN_LEGACY_FCITX
        // Fcitx 5.1.7 lacks candidate comments. Keep the number label and
        // decorate only the display string, never the committed choice.
        setText(Text(choice.text + " " + mark));
#else
        setComment(Text(mark));
#endif
    }
    void select(InputContext *ic) const override { pick(ic, true); }
    void pick(InputContext *ic, bool deliberate) const {
        // Selection can replace the panel that owns this candidate.
        auto callback = choose_;
        callback(ic, choice_, deliberate);
    }
    const Choice &choice() const { return choice_; }
private:
    Choice choice_;
    Callback choose_;
};

#ifndef SOUXIN_LEGACY_FCITX
class ForgetAction final : public ActionableCandidateList {
public:
    static constexpr int id = 1;
    using Callback = std::function<bool(const Choice &, bool)>;
    ForgetAction(const CandidateList &list, Callback callback)
        : list_(list), callback_(std::move(callback)) {}
    bool hasAction(const CandidateWord &word) const override {
        auto *item = dynamic_cast<const Candidate *>(&word);
        return item && callback_(item->choice(), false);
    }
    std::vector<CandidateAction> candidateActions(const CandidateWord &word) const override {
        if (!hasAction(word)) return {};
        CandidateAction action;
        action.setId(id);
        action.setText("忘记此词的学习记录");
        return {action};
    }
    void triggerAction(const CandidateWord &word, int action) override {
        auto *item = dynamic_cast<const Candidate *>(&word);
        if (action != id || !item) return;
        // An open menu may outlive its page.
        for (int i = 0; i < list_.size(); ++i) {
            if (&list_.candidate(i) != item) continue;
            auto callback = callback_;
            callback(item->choice(), true);
            return;
        }
    }
private:
    const CandidateList &list_;
    Callback callback_;
};
#endif

class Engine final : public InputMethodEngineV2 {
public:
    explicit Engine(Instance *instance)
        : instance_(instance), factory_([this](InputContext &) {
            return new State(lexicon_.ime(), config_);
        }) {
        readAsIni(config_, configPath);
        lexicon_.setHalfLife(*config_.halfLife);
        instance_->inputContextManager().registerProperty("souxin", &factory_);
        auto addAction = [this](ModeAction &action, const char *name) {
            action.toggle = [this](InputContext *ic, ModeAction::Flag flag) { toggle(ic, flag); };
            action.registerAction(name, &instance_->userInterfaceManager());
        };
        addAction(language_, "souxin-language");
        addAction(width_, "souxin-width");
        addAction(punctuation_, "souxin-punctuation");
        updateHotkeys();
        capabilityWatcher_ = instance_->watchEvent(
            EventType::InputContextCapabilityAboutToChange, EventWatcherPhase::PreInputMethod,
            [this](Event &raw) {
                auto &event = static_cast<CapabilityAboutToChangeEvent &>(raw);
                const CapabilityFlags fields{CapabilityFlag::PasswordOrSensitive,
                    CapabilityFlag::Disable, CapabilityFlag::Email, CapabilityFlag::Url,
                    CapabilityFlag::Terminal};
                if (!((event.oldFlags() ^ event.newFlags()) & fields)) return;
                auto *ic = event.inputContext();
                auto &s = *ic->propertyFor(&factory_);
                s.shiftPressed = 0;
                // Some frontends reuse one context for fields with different
                // privacy flags. Drop preedit before Fcitx switches fields.
                if (!s.ctx.empty()) clear(ic, s);
                else {
                    s.updateContext();
                    s.punctuation = {};
                }
            });
    }

    const Configuration *getConfig() const override { return &config_; }
    void setConfig(const RawConfig &raw) override {
        reconfigure([&] {
            config_.load(raw, true);
            safeSaveAsIni(config_, configPath);
        });
    }
    void reloadConfig() override {
        reconfigure([&] { readAsIni(config_, configPath); });
    }
    void save() override { lexicon_.save(); }
    void activate(const InputMethodEntry &, InputContextEvent &event) override {
        auto &area = event.inputContext()->statusArea();
        area.addAction(StatusGroup::InputMethod, &language_);
        area.addAction(StatusGroup::InputMethod, &width_);
        area.addAction(StatusGroup::InputMethod, &punctuation_);
    }
    std::string subModeLabelImpl(const InputMethodEntry &, InputContext &ic) override {
        return ic.propertyFor(&factory_)->english ? "英" : "新";
    }
    std::string subModeIconImpl(const InputMethodEntry &, InputContext &ic) override {
        return language_.icon(&ic);
    }
    std::string subMode(const InputMethodEntry &, InputContext &ic) override {
        return modeText(&ic);
    }
    void reset(const InputMethodEntry &, InputContextEvent &event) override {
        auto *ic = event.inputContext();
        clear(ic, *ic->propertyFor(&factory_));
    }

    void keyEvent(const InputMethodEntry &, KeyEvent &event) override {
        auto *ic = event.inputContext();
        auto &s = *ic->propertyFor(&factory_);
        auto pressed = std::exchange(s.shiftPressed, 0);
        if (privateInput(ic)) {
            if (!s.ctx.empty()) clear(ic, s);
            return;
        }
        auto key = event.key();
        const auto &global = instance_->globalConfig();
        if (key.sym() == FcitxKey_Shift_L && *config_.shift &&
            !(key.states() & KeyState::SimpleMask).unset(KeyState::Shift) &&
            !globalShortcut(global, key)) {
            // Forward both halves of the modifier to the application. Any
            // intervening key event, including another modifier, disarms it.
            if (event.isRelease()) {
#ifdef SOUXIN_LEGACY_FCITX
                // Before 5.1.12 there was no global timeout for modifier taps.
                if (pressed && now(CLOCK_MONOTONIC) - pressed <= 250000) language_.activate(ic);
#else
                if (pressed && global.checkModifierOnlyKeyTimeout(pressed)) language_.activate(ic);
#endif
            } else if (!event.rawKey().states().test(KeyState::Repeat)) {
                s.shiftPressed = now(CLOCK_MONOTONIC);
            }
            return;
        }
        if (event.isRelease() || key.isModifier()) return;
        auto raw = event.rawKey();
        Key shortcut(raw.sym(), raw.states() & KeyState::SimpleMask, raw.code());
        bool widthKey = shortcut.checkKeyList(*config_.widthKeys);
        if (widthKey || (!s.english && shortcut.checkKeyList(*config_.punctuationKeys))) {
            if (globalShortcut(global, key)) return;
            if (!raw.states().test(KeyState::Repeat))
                (widthKey ? width_ : punctuation_).activate(ic);
            event.filterAndAccept();
            return;
        }
        auto modifiers = key.states() & KeyState::SimpleMask;
        if (modifiers == KeyState::Ctrl && !s.ctx.empty() &&
            key.sym() >= FcitxKey_1 && key.sym() <= FcitxKey_9) {
            if (globalShortcut(global, key)) return;
            int index = key.sym() - FcitxKey_1;
            auto list = ic->inputPanel().candidateList();
            if (!list || index >= list->size()) return;
            auto *item = dynamic_cast<const Candidate *>(&list->candidate(index));
            if (item && forget(ic, s, item->choice(), !raw.states().test(KeyState::Repeat)))
                event.filterAndAccept();
            return;
        }
        if (modifiers.unset(KeyState::Shift) || key.check(FcitxKey_space, KeyState::Shift)) {
            // A shortcut such as paste or undo can change the text under us.
            s.updateContext();
            return;
        }
        if (s.english && !s.fullWidth) return;
        if (handle(ic, s, key)) event.filterAndAccept();
    }

private:
    // Ctrl+digit also works on Fcitx versions without a candidate menu.
    bool forget(InputContext *ic, State &s, const Choice &item, bool apply) {
        if (!ic->hasFocus() || !*config_.learning || !allowPersonalData(ic) ||
            instance_->inputMethod(ic) != "souxin" || !lexicon_.canForget(s.ctx, item))
            return false;
        if (apply) {
            s.updateContext();
            lexicon_.forget(s.ctx, item);
            render(ic, s, false);
        }
        return true;
    }

    void updateHotkeys() {
#ifndef SOUXIN_LEGACY_FCITX
        const Key left(FcitxKey_Shift_L);
        language_.setHotkey(*config_.shift && !globalShortcut(instance_->globalConfig(), left)
                            ? KeyList{left} : KeyList{});
        width_.setHotkey(*config_.widthKeys);
        punctuation_.setHotkey(*config_.punctuationKeys);
#endif
    }

    std::string modeText(InputContext *ic) const {
        auto text = language_.shortText(ic) + " · " + width_.shortText(ic);
        if (!language_.isChecked(ic)) text += " · " + punctuation_.shortText(ic);
        return text;
    }

    void toggle(InputContext *ic, ModeAction::Flag flag) {
        if (!ic->hasFocus() || privateInput(ic) || instance_->inputMethod(ic) != "souxin") return;
        auto &s = *ic->propertyFor(&factory_);
        s.shiftPressed = 0;
        s.*flag = !(s.*flag);
        s.punctuation = {};
        if (flag == &State::english) {
            s.updateContext();
            if (!s.ctx.empty()) commit(ic, s, s.ctx.selectedSentence() +
                s.ctx.userInput().substr(s.ctx.selectedLength()));
        }
        ic->updateUserInterface(UserInterfaceComponent::StatusArea);
        if (s.ctx.empty() && instance_->globalConfig().showInputMethodInformation()) {
#ifdef SOUXIN_LEGACY_FCITX
            instance_->showInputMethodInformation(ic);
#else
            instance_->showCustomInputMethodInformation(ic, modeText(ic));
#endif
        }
    }

    void reconfigure(auto apply) {
        const bool width = *config_.fullWidth, punct = *config_.punctuation;
        const bool learning = *config_.learning;
        apply();
        lexicon_.setHalfLife(*config_.halfLife);
        if (learning != *config_.learning) {
            instance_->inputContextManager().foreach([this](InputContext *ic) {
                ic->propertyFor(&factory_)->updateContext();
                return true;
            });
        }
        updateHotkeys();
        refresh(width != *config_.fullWidth, punct != *config_.punctuation);
    }

    void refresh(bool resetWidth = false, bool resetPunctuation = false) {
        // Never change libime's tries underneath a partial selection. Give
        // already visible candidates their old meaning through commit/reset.
        pendingReload_ = false;
        instance_->inputContextManager().foreach([=, this](InputContext *ic) {
            auto &s = *ic->propertyFor(&factory_);
            if (resetWidth) s.fullWidth = *config_.fullWidth;
            if (resetPunctuation) s.chinesePunctuation = *config_.punctuation;
            if (resetWidth || resetPunctuation) {
                s.punctuation = {};
                ic->updateUserInterface(UserInterfaceComponent::StatusArea);
            }
            if (!s.ctx.empty()) {
                pendingReload_ = true;
                s.request.cancel();
            } else {
                s.punctuation = {};
            }
            return true;
        });
        if (!pendingReload_) lexicon_.reload();
    }

    void clear(InputContext *ic, State &s) {
        s.shiftPressed = 0;
        s.ctx.clear();
        s.updateContext();
        s.punctuation = {};
        render(ic, s);
    }

    void commit(InputContext *ic, State &s, const std::string &text) {
        s.ctx.clear();
        render(ic, s);
        if (!text.empty()) ic->commitString(text);
    }

    std::unique_ptr<Candidate> makeCandidate(InputContext *owner, State &s,
                                               const Choice &choice) {
        return std::make_unique<Candidate>(choice,
            [this, owner, rev = s.revision](InputContext *ic, Choice choice, bool deliberate) {
                if (ic != owner || !ic->hasFocus() || privateInput(ic)) return;
                auto &state = *ic->propertyFor(&factory_);
                if (state.revision != rev || state.ctx.empty()) return;
                const bool learn = *config_.learning && allowPersonalData(ic);
                const bool explicitChoice = deliberate || state.ctx.selectedLength() != 0;
                auto text = lexicon_.choose(state.ctx, choice, learn, explicitChoice,
                                            state.context);
                if (!text) {
                    render(ic, state);
                    return;
                }
                if (learn && choice.source == Source::Local && text->size() <= 36)
                    state.updateContext(*text);
                else
                    state.updateContext();
                commit(ic, state, *text);
            });
    }

    void requestCloud(InputContext *ic, State &s, int slot) {
        const auto &ctx = s.ctx;
        if (!*config_.cloud || s.english || !allowPersonalData(ic) || ctx.selectedLength() ||
            ctx.cursor() != ctx.size() || lexicon_.mappings.isPhrasePrefix(ctx.userInput())) return;
        auto valid = [this, ic, &s, revision = s.revision] {
            if (!*config_.cloud || s.english || s.revision != revision || s.navigated ||
                !ic->hasFocus() || !allowPersonalData(ic) || instance_->inputMethod(ic) != "souxin")
                return false;
            auto list = ic->inputPanel().candidateList();
            return list && list->toModifiable() && list->cursorIndex() == 0 &&
                   list->toPageable() && !list->toPageable()->usedNextBefore();
        };
        s.request.schedule(instance_->eventLoop(), ctx.userInput(), valid,
            [this, ic, &s, valid, slot](std::vector<std::string> words) {
                if (!valid()) return;
                auto list = ic->inputPanel().candidateList();
                auto *items = list->toModifiable();
                // Leave the first local choice and one local alternative in
                // the top three. Keep existing callbacks on duplicate words.
                bool changed = false;
                for (int n = 0; n < *config_.cloudCount && n < int(words.size()); ++n) {
                    int place = std::min(items->totalSize(), n == 0 ? slot : n + 2);
                    int i = 0;
                    while (i < items->totalSize() &&
                           items->candidateFromAll(i).text().toString() != words[n]) ++i;
                    if (i == items->totalSize()) {
                        items->insert(place, makeCandidate(ic, s, {words[n], Source::Cloud}));
                        changed = true;
                    } else if (i > place) {
                        items->move(i, place);
                        changed = true;
                    }
                }
                if (changed) ic->updateUserInterface(panelUI);
            });
    }

    void render(InputContext *ic, State &s, bool queryCloud = true) {
        s.request.cancel();
        ++s.revision;
        s.navigated = false;
        auto &panel = ic->inputPanel();
        panel.reset();
        if (!s.ctx.empty()) {
            auto [str, cursor] = s.ctx.preeditWithCursor();
            Text preedit(str, TextFormatFlag::Underline);
            preedit.setCursor(static_cast<int>(cursor));
            if (ic->capabilityFlags().test(CapabilityFlag::Preedit))
                panel.setClientPreedit(preedit);
            else
                panel.setPreedit(preedit);
            auto choices = lexicon_.choices(s.ctx, allowPersonalData(ic), s.context);
#ifdef SOUXIN_LEGACY_LIBIME
            // libime 1.1.5 can rank 天气 above 天 at tian|qi. Prefer matches
            // ending by the cursor, retaining their original selection indices.
            if (s.ctx.cursor() > s.ctx.selectedLength() && s.ctx.cursor() < s.ctx.size()) {
                const auto &local = s.ctx.candidatesToCursor();
                auto end = s.ctx.cursor() - s.ctx.selectedLength();
                std::stable_partition(choices.begin(), choices.end(), [&](const Choice &item) {
                    return item.source == Source::Local &&
                           local[item.index].sentence().back()->to()->index() <= end;
                });
            }
#endif
            if (!choices.empty()) {
                auto list = std::make_unique<CommonCandidateList>();
                list->setPageSize(*config_.pageSize);
                list->setLabels({"1. ", "2. ", "3. ", "4. ", "5. ", "6. ", "7. ", "8. ", "9. "});
                list->setCursorPositionAfterPaging(CursorPositionAfterPaging::ResetToFirst);
                for (const auto &choice : choices) list->append(makeCandidate(ic, s, choice));
                list->setGlobalCursorIndex(0);
#ifndef SOUXIN_LEGACY_FCITX
                if (*config_.learning && allowPersonalData(ic)) {
                    list->setActionableImpl(std::make_unique<ForgetAction>(*list,
                        [this, owner = ic->watch(), rev = s.revision](const Choice &item, bool apply) {
                            auto *ic = owner.get();
                            if (!ic) return false;
                            auto &s = *ic->propertyFor(&factory_);
                            return s.revision == rev && forget(ic, s, item, apply);
                        }));
                }
#endif
                panel.setCandidateList(std::move(list));
                // A slower network response must not displace an exact
                // dictionary match that we deliberately reserved at #2.
                if (queryCloud)
                    requestCloud(ic, s, choices.size() >= 2 && choices[1].imported ? 2 : 1);
            }
        } else {
            if (pendingReload_) refresh();
        }
        ic->updatePreedit();
        ic->updateUserInterface(panelUI);
    }

    bool navigate(InputContext *ic, State &s, KeySym key) {
        auto list = ic->inputPanel().candidateList();
        if (!list) return false;
        auto *page = list->toPageable();
        auto *move = list->toCursorMovable();
        switch (key) {
        case FcitxKey_Page_Up: case FcitxKey_minus:
            if (page && page->hasPrev()) page->prev();
            break;
        case FcitxKey_Page_Down: case FcitxKey_equal:
            if (page && page->hasNext()) page->next();
            break;
        case FcitxKey_Up:
            if (move) move->prevCandidate();
            break;
        case FcitxKey_Down:
            if (move) move->nextCandidate();
            break;
        default: return false;
        }
        s.navigated = true;
        s.request.cancel();
        ic->updateUserInterface(panelUI);
        return true;
    }

    bool pick(InputContext *ic, State &s, int index) {
        auto list = ic->inputPanel().candidateList();
        if (!list || list->empty()) {
            if (index >= 0) return false;
            s.updateContext();
            commit(ic, s, s.ctx.selectedSentence() + s.ctx.userInput().substr(s.ctx.selectedLength()));
            return true;
        }
        bool deliberate = index >= 0 || s.navigated;
        if (index < 0) index = std::max(list->cursorIndex(), 0);
        if (index >= list->size()) return false;
        const auto &word = list->candidate(index);
        if (auto *c = dynamic_cast<const Candidate *>(&word)) c->pick(ic, deliberate);
        else word.select(ic);
        return true;
    }

    bool handle(InputContext *ic, State &s, Key key) {
        auto &ctx = s.ctx;
        auto sym = key.sym();
        auto ch = Key::keySymToUnicode(sym);
        bool composing = !ctx.empty();
        if ((!s.english && ch >= 'a' && ch <= 'z') ||
            (ch == '\'' && composing && ctx.cursor() > ctx.selectedLength() &&
             ctx.userInput()[ctx.cursor() - 1] != '\'')) {
            s.punctuation.afterDigit = false;
            if (ctx.size() == ctx.maxSize()) {
                auto raw = ctx.selectedSentence() + ctx.userInput().substr(ctx.selectedLength());
                raw.insert(ctx.selectedSentence().size() + ctx.cursor() - ctx.selectedLength(),
                           1, static_cast<char>(ch));
                s.updateContext();
                commit(ic, s, raw);
                return true;
            }
            if (!ctx.type(ch)) return false;
            render(ic, s);
            return true;
        }

        if (composing) {
            if (navigate(ic, s, sym)) return true;
            // Unassigned digits follow the same path as a literal 0.
            if (ch >= '1' && ch <= '9' && pick(ic, s, static_cast<int>(ch - '1'))) return true;
            switch (sym) {
            case FcitxKey_space: pick(ic, s, -1); return true;
            case FcitxKey_Escape: clear(ic, s); return true;
            case FcitxKey_Return: case FcitxKey_KP_Enter: {
                std::string raw = ctx.selectedSentence() + ctx.userInput().substr(ctx.selectedLength());
                s.updateContext();
                commit(ic, s, raw);
                return true;
            }
            case FcitxKey_BackSpace:
                if (ctx.selectedLength()) ctx.cancel();
                else ctx.backspace();
                break;
            case FcitxKey_Delete: ctx.del(); break;
            case FcitxKey_Left:
                if (ctx.cursor() > ctx.selectedLength()) ctx.setCursor(ctx.cursor() - 1);
                else if (ctx.selectedLength()) ctx.cancel();
                break;
            case FcitxKey_Right:
                if (ctx.cursor() < ctx.size()) ctx.setCursor(ctx.cursor() + 1);
                break;
            case FcitxKey_Home: ctx.setCursor(ctx.selectedLength()); break;
            case FcitxKey_End: ctx.setCursor(ctx.size()); break;
            default:
                if (ch < 0x21 || ch > 0x7e) return false;
                // Never lose an unconverted tail when punctuation follows a prefix.
                pick(ic, s, -1);
                if (!ctx.empty()) {
                    auto tail = ctx.selectedSentence() + ctx.userInput().substr(ctx.selectedLength());
                    commit(ic, s, tail);
                }
                return punctuation(ic, s, static_cast<char>(ch), true);
            }
            render(ic, s);
            return true;
        }
        if (ch >= 0x20 && ch <= 0x7e)
            return punctuation(ic, s, static_cast<char>(ch), false);
        s.punctuation.afterDigit = false;
        s.updateContext();
        return false;
    }

    bool punctuation(InputContext *ic, State &s, char ch, bool force) {
        s.updateContext();
        auto output = s.punctuation.convert(ch, lexicon_.mappings, !s.english && s.chinesePunctuation,
                                            *config_.decimal, s.fullWidth);
        s.punctuation.afterDigit = ch >= '0' && ch <= '9';
        if (!force && output == std::string(1, ch)) return false;
        ic->commitString(output);
        return true;
    }

    Instance *instance_;
    Settings config_;
    Lexicon lexicon_;
    bool pendingReload_ = false;
    FactoryFor<State> factory_;
    ModeAction language_{&State::english, "中文", "英文", "fcitx-souxin", "input-keyboard"};
    ModeAction width_{&State::fullWidth, "半角", "全角",
                      "fcitx-fullwidth-inactive", "fcitx-fullwidth-active"};
    ModeAction punctuation_{&State::chinesePunctuation, "英文标点", "中文标点",
                            "fcitx-punc-inactive", "fcitx-punc-active"};
    std::unique_ptr<HandlerTableEntry<EventHandler>> capabilityWatcher_;
};
} // namespace

class Factory final : public AddonFactory {
public:
    AddonInstance *create(AddonManager *manager) override {
        try {
            return new Engine(manager->instance());
        } catch (const std::exception &e) {
            FCITX_ERROR() << "souxin: " << e.what();
            return nullptr;
        }
    }
};
} // namespace souxin

#ifdef FCITX_ADDON_FACTORY_V2_BACKWARDS
FCITX_ADDON_FACTORY_V2_BACKWARDS(souxin, souxin::Factory)
#else
FCITX_ADDON_FACTORY(souxin::Factory)
#endif
