#include "cloud.h"
#include "lexicon.h"

#include <algorithm>
#include <fcitx-config/iniparser.h>
#include <fcitx-config/configuration.h>
#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputcontextproperty.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>

namespace souxin {
using namespace fcitx;
namespace {

FCITX_CONFIGURATION(Settings,
    Option<int, IntConstrain> pageSize{this, "PageSize", "每页候选数", 5, IntConstrain(3, 9)};
    Option<bool> learning{this, "Learning", "学习选词和组词", true};
    Option<bool> punctuation{this, "ChinesePunctuation", "中文标点", true};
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
    explicit State(libime::PinyinIME *ime) : ctx(ime) { ctx.setMaxSize(96); }
    libime::PinyinContext ctx;
    Punctuation punctuation;
    CloudRequest request;
    uint64_t revision = 0;
    bool navigated = false;
};

class Candidate final : public CandidateWord {
public:
    using Callback = std::function<void(InputContext *, bool)>;
    Candidate(const Choice &choice, Callback choose)
        : CandidateWord(Text(choice.text)), choose_(std::move(choose)) {
        if (choice.source == Source::Cloud) setComment(Text("☁"));
        if (choice.source == Source::Phrase) setComment(Text("短语"));
    }
    void select(InputContext *ic) const override { pick(ic, true); }
    void pick(InputContext *ic, bool deliberate) const {
        // Selection can replace the panel that owns this candidate.
        auto callback = choose_;
        callback(ic, deliberate);
    }
private:
    Callback choose_;
};

class Engine final : public InputMethodEngine {
public:
    explicit Engine(Instance *instance)
        : instance_(instance), factory_([this](InputContext &) { return new State(lexicon_.ime()); }) {
        readAsIni(config_, configPath);
        instance_->inputContextManager().registerProperty("souxin", &factory_);
        capabilityWatcher_ = instance_->watchEvent<EventType::InputContextCapabilityAboutToChange>(
            EventWatcherPhase::PreInputMethod, [this](CapabilityAboutToChangeEvent &event) {
                const CapabilityFlags fields{CapabilityFlag::PasswordOrSensitive,
                    CapabilityFlag::Disable, CapabilityFlag::Email, CapabilityFlag::Url,
                    CapabilityFlag::Terminal};
                if (!((event.oldFlags() ^ event.newFlags()) & fields)) return;
                auto *ic = event.inputContext();
                auto &s = *ic->propertyFor(&factory_);
                // Some frontends reuse one context for fields with different
                // privacy flags. Drop preedit before Fcitx switches fields.
                if (!s.ctx.empty()) clear(ic, s);
                else {
                    s.ctx.clearContextWords();
                    s.punctuation = {};
                }
            });
    }

    const Configuration *getConfig() const override { return &config_; }
    void setConfig(const RawConfig &raw) override {
        config_.load(raw, true);
        safeSaveAsIni(config_, configPath);
        refresh();
    }
    void reloadConfig() override {
        readAsIni(config_, configPath);
        refresh();
    }
    void save() override { lexicon_.save(); }
    void reset(const InputMethodEntry &, InputContextEvent &event) override {
        auto *ic = event.inputContext();
        clear(ic, *ic->propertyFor(&factory_));
    }

    void keyEvent(const InputMethodEntry &, KeyEvent &event) override {
        if (event.isRelease()) return;
        auto *ic = event.inputContext();
        auto &s = *ic->propertyFor(&factory_);
        if (privateInput(ic)) {
            if (!s.ctx.empty()) clear(ic, s);
            return;
        }
        auto key = event.key();
        if (key.isModifier()) return;
        auto modifiers = key.states() & KeyState::SimpleMask;
        if (modifiers.unset(KeyState::Shift)) return;
        if (handle(ic, s, key)) event.filterAndAccept();
    }

private:
    void refresh() {
        // Never change libime's tries underneath a partial selection. Give
        // already visible candidates their old meaning through commit/reset.
        pendingReload_ = false;
        instance_->inputContextManager().foreach([this](InputContext *ic) {
            auto &s = *ic->propertyFor(&factory_);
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
        s.ctx.clear();
        s.ctx.clearContextWords();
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
            [this, owner, rev = s.revision, choice](InputContext *ic, bool deliberate) {
                if (ic != owner || !ic->hasFocus() || privateInput(ic)) return;
                auto &state = *ic->propertyFor(&factory_);
                if (state.revision != rev || state.ctx.empty()) return;
                const bool learn = *config_.learning && allowPersonalData(ic);
                const bool explicitChoice = deliberate || state.ctx.selectedLength() != 0;
                auto text = lexicon_.choose(state.ctx, choice, learn, explicitChoice);
                if (!text) {
                    render(ic, state);
                    return;
                }
                if (learn && choice.source == Source::Local && text->size() <= 36)
                    state.ctx.setContextWords({*text});
                else
                    state.ctx.clearContextWords();
                commit(ic, state, *text);
            });
    }

    void requestCloud(InputContext *ic, State &s, int slot) {
        const auto &ctx = s.ctx;
        if (!*config_.cloud || !allowPersonalData(ic) || ctx.selectedLength() ||
            ctx.cursor() != ctx.size() || lexicon_.mappings.isPhrasePrefix(ctx.userInput())) return;
        auto valid = [this, ic, &s, revision = s.revision] {
            if (!*config_.cloud || s.revision != revision || s.navigated ||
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

    void render(InputContext *ic, State &s) {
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
            auto choices = lexicon_.choices(s.ctx, allowPersonalData(ic));
            if (!choices.empty()) {
                auto list = std::make_unique<CommonCandidateList>();
                list->setPageSize(*config_.pageSize);
                list->setLabels({"1. ", "2. ", "3. ", "4. ", "5. ", "6. ", "7. ", "8. ", "9. "});
                list->setCursorPositionAfterPaging(CursorPositionAfterPaging::ResetToFirst);
                for (const auto &choice : choices) list->append(makeCandidate(ic, s, choice));
                list->setGlobalCursorIndex(0);
                panel.setCandidateList(std::move(list));
                // A slower network response must not displace an exact
                // dictionary match that we deliberately reserved at #2.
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
        if ((ch >= 'a' && ch <= 'z') ||
            (ch == '\'' && composing && ctx.cursor() > ctx.selectedLength() &&
             ctx.userInput()[ctx.cursor() - 1] != '\'')) {
            s.punctuation.afterDigit = false;
            if (ctx.size() == ctx.maxSize()) {
                auto raw = ctx.selectedSentence() + ctx.userInput().substr(ctx.selectedLength());
                raw.insert(ctx.selectedSentence().size() + ctx.cursor() - ctx.selectedLength(),
                           1, static_cast<char>(ch));
                ctx.clearContextWords();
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
                ctx.clearContextWords();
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
        if (ch >= 0x21 && ch <= 0x7e)
            return punctuation(ic, s, static_cast<char>(ch), false);
        s.punctuation.afterDigit = false;
        ctx.clearContextWords();
        return false;
    }

    bool punctuation(InputContext *ic, State &s, char ch, bool force) {
        s.ctx.clearContextWords();
        auto output = s.punctuation.convert(ch, lexicon_.mappings, *config_.punctuation, *config_.decimal);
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

FCITX_ADDON_FACTORY_V2_BACKWARDS(souxin, souxin::Factory)
