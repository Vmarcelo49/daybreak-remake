#include "frontend/screen_online.h"

#include <algorithm>
#include <cstdio>
#include <random>

#include "assets/asset_source.h"
#include "frontend/frontend_settings.h"
#include "frontend/menu_panel.h"
#include "frontend/text_edit.h"

namespace ui {

namespace {

const std::uint64_t kNoGameData = 0;

std::uint64_t installHash() {
    const std::string& install = fnd::assets::assetSource().installDir();
    return install.empty() ? kNoGameData : net::game_data_hash(install);
}

constexpr char kNameLetters[] = " ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_";
constexpr char kNumbers[] = "0123456789";
constexpr char kAddressLetters[] = "0123456789.:";
constexpr char kCodeLetters[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";  // server/protocol.go's alphabet

// The rendezvous server the settings name, or a zero port.
net::Address settingsServer() {
    net::Address server;
    if (!net::parse_address(frontendSettings().netServer, server) || server.ip == 0) return {};
    return server;
}

}  // namespace

// Issue #106: the seat's player is only knowable in the selection's own word for it — each slot's
// controller before the hand-off turns it into this machine's perspective.
void onlineHandoff(std::array<FrontendSlot, 4>& slots, net::MatchPlan& plan, int localPeer) {
    for (size_t panel = 0; panel < slots.size(); ++panel) {
        const FrontendSlot& before = slots[panel];
        plan.slots[panel] = {before.character, before.weapon, before.costume,
                             static_cast<unsigned>(before.hypermode),
                             before.controller < 4 ? before.controller : -1};
        slots[panel].onlineHandoff(localPeer);
    }
}

void onlineMatchNumbers(std::uint32_t& token, std::uint32_t& seed) {
    std::random_device random;
    token = random();
    seed = random();
}

bool beginOnlineHost(FrontendState& state, int port, bool announce, std::string& error) {
    auto context = std::make_shared<OnlineContext>();
    if (!context->socket.open(static_cast<std::uint16_t>(port), error)) return false;
    net::MatchPlan plan;
    onlineMatchNumbers(plan.token, plan.seed);
    plan.duel = state.onlineDuel;
    context->lobby = std::make_unique<net::Lobby>(net::Lobby::host(context->socket, plan, installHash(), announce ? settingsServer() : net::Address{}));
    state.online = std::move(context);
    return true;
}

bool beginOnlineJoin(FrontendState& state, const std::string& address, std::string& error) {
    net::Address host;
    if (!net::parse_address(address, host)) {
        error = "That address cannot be read.";
        return false;
    }
    auto context = std::make_shared<OnlineContext>();
    if (!context->socket.open(0, error)) return false;
    context->lobby = std::make_unique<net::Lobby>(net::Lobby::join(context->socket, host, installHash()));
    state.online = std::move(context);
    return true;
}

bool beginOnlineCode(FrontendState& state, const std::string& code, std::string& error) {
    const net::Address server = settingsServer();
    if (server.port == 0) {
        error = "A room code needs a server. Set one below.";
        return false;
    }
    auto context = std::make_shared<OnlineContext>();
    if (!context->socket.open(0, error)) return false;
    context->lobby = std::make_unique<net::Lobby>(net::Lobby::join_code(context->socket, server, code, installHash()));
    state.online = std::move(context);
    return true;
}

namespace {

class OnlineMenuScreen : public PanelScreen {
public:
    OnlineMenuScreen(SpriteRenderer& batch, FrontendState& state, std::string& error)
        : state_(state), code_(state.onlineCode), row_(state.onlineMenuRow) {
        if (uploadBackground(batch, "data/config/0001", {{240, 8, 320, 56}, {340, 250, 420, 150}}, background_, error)) loadFace(batch, error);
        auto& settings = frontendSettings();
        name_ = settings.playerName;
        address_ = settings.netLastHost;
        server_ = settings.netServer;
        port_ = std::to_string(settings.netPort);
        // A match left from its pause key, or one that never connected, comes straight here: the
        // lobby that zeroes the count is skipped, and offline screens would still wait for peers.
        if (state_.online) state_.online->lobby->leave();
        state_.online.reset();
        state_.onlineHumans = 0;
    }
    bool loaded() const { return face_.atlasTexture() >= 0; }
    const char* name() const override { return "netplay"; }
    int takeSound() override { const int cue = sound_; sound_ = -1; return cue; }

    bool wantsText() const override { return edit_.active(); }

    ScreenId update(const ScreenInput& in) override {
        if (in.cancel || in.text.escape) sound_ = 1;
        else if (in.confirm || in.text.enter) sound_ = 0;
        else if (in.up || in.down || in.left || in.right) sound_ = 2;

        ++blink_;
        if (edit_.active()) return updateEdit(in);

        auto& settings = frontendSettings();
        if (in.cancel) return leaveToTitle();
        if (in.up) row_ = (row_ + kRows - 1) % kRows;
        else if (in.down) row_ = (row_ + 1) % kRows;
        if ((Row)row_ == Row::Delay && (in.left || in.right))
            settings.netInputDelay = std::clamp(settings.netInputDelay + (in.right ? 1 : -1), 0, 8);
        if ((Row)row_ == Row::Host && (in.left || in.right)) state_.onlineDuel = !state_.onlineDuel;
        if (!in.confirm) return ScreenId::NetplayMenu;

        std::string failure;
        switch ((Row)row_) {
        case Row::Host:
            if (beginOnlineHost(state_, settings.netPort, true, failure)) return ScreenId::NetplayLobby;
            state_.onlineMessage = failure;
            break;
        case Row::Code: beginEdit(code_, kCodeLetters, net::kRoomCodeLength); break;
        case Row::Join: beginEdit(address_, kAddressLetters, 21); break;
        case Row::Server: beginEdit(server_, kAddressLetters, 21); break;
        case Row::Name: beginEdit(name_, kNameLetters, net::kMaxNameLength); break;
        case Row::Port: beginEdit(port_, kNumbers, 5); break;
        case Row::Delay: break;
        case Row::Back: return leaveToTitle();
        }
        return ScreenId::NetplayMenu;
    }

    void draw(SpriteRenderer& batch) const override {
        batch.pushSprite(background_, {0, 0, 800, 600}, 0, 0, 0, 0);
        frame(batch, {"通信対戦", "ONLINE"}, 40, 540);
        const auto& settings = frontendSettings();
        char delay[32];
        std::snprintf(delay, sizeof delay, "%d", settings.netInputDelay);
        const Words names[kRows] = {{"部屋を作る", "HOST A ROOM"}, {"コードで入る", "JOIN BY CODE"}, {"住所で入る", "JOIN BY ADDRESS"},
                                    {"名前", "NAME"}, {"ポート", "PORT"}, {"入力遅延", "INPUT DELAY"}, {"サーバー", "SERVER"}, {"戻る", "BACK"}};
        const std::string* values[kRows] = {nullptr, &code_, &address_, &name_, &port_, nullptr, &server_, nullptr};
        for (int i = 0; i < kRows; ++i) {
            const float y = 112.f + 36.f * i;
            const bool selected = i == row_;
            if (selected) batch.pushSolid({116, y - 6.f, 568, 34}, kHighlight);
            label(batch, say(names[i]), 134, y, 20.f, selected ? kWhite : kPale);
            if (values[i]) drawText(batch, *values[i], y, selected);
            else if ((Row)i == Row::Delay) choice(batch, delay, y, selected);
            else if ((Row)i == Row::Host) choice(batch, matchFormatName(state_.onlineDuel), y, selected);
        }
        if (!state_.onlineMessage.empty()) centred(batch, state_.onlineMessage.c_str(), 400, 508, 18.f, kGold);
        help(batch, edit_.active() ? say({"入力してください。Enterで決定、Escで取消、Backspaceで削除", "Type it. Enter confirms, Esc cancels, Backspace deletes. On a pad, up and down."})
                                   : say({"コードにはサーバーが必要です。住所はポートも含みます", "A room code needs a server. Without one, the host may have to forward their port."}));
    }

private:
    enum class Row { Host, Code, Join, Name, Port, Delay, Server, Back };
    static constexpr int kRows = 8;

    ScreenId leaveToTitle() {
        row_ = 0;
        state_.onlineMessage.clear();
        return ScreenId::Title;
    }

    void beginEdit(std::string& value, const char* letters, size_t maxLength) {
        edit_.begin(value, letters, maxLength);
        state_.onlineMessage.clear();
        blink_ = 0;
    }

    ScreenId updateEdit(const ScreenInput& in) {
        if (!in.text.typed.empty() || in.up || in.down || in.left || in.right) blink_ = 0;
        edit_.apply(in.text);
        if (in.left || in.right) edit_.move(in.right ? 1 : -1);
        if (in.up || in.down) edit_.turn(in.up ? 1 : -1);
        if (in.cancel || in.text.escape) edit_.cancel();
        else if (in.confirm || in.text.enter) return finishEdit();
        return ScreenId::NetplayMenu;
    }

    // Joining is what JOIN BY CODE and JOIN BY ADDRESS are for, so their Enter does it. A line that
    // cannot be used stays open with the reason, since the text is what the player has to fix.
    ScreenId finishEdit() {
        auto& settings = frontendSettings();
        const Row row = (Row)row_;
        const std::string value = edit_.value();
        net::Address address;
        const bool readable = net::parse_address(value, address);
        if (row == Row::Code && value.size() != net::kRoomCodeLength) {
            state_.onlineMessage = say({"部屋のコードは4文字です。", "A room code has 4 letters."});
            return ScreenId::NetplayMenu;
        }
        if ((row == Row::Join || (row == Row::Server && !value.empty())) && !readable) {
            state_.onlineMessage = say({"IP:ポート の形で入力してください。", "Write an address as IP:PORT."});
            return ScreenId::NetplayMenu;
        }
        edit_.finish();

        std::string failure;
        switch (row) {
        case Row::Code:
            if (beginOnlineCode(state_, code_, failure)) return ScreenId::NetplayLobby;
            state_.onlineMessage = failure;
            break;
        case Row::Join:
            settings.netLastHost = address_;
            if (beginOnlineJoin(state_, address_, failure)) return ScreenId::NetplayLobby;
            state_.onlineMessage = failure;
            break;
        case Row::Server:
            if (server_.empty()) server_ = settings::kDefaultServer;
            settings.netServer = server_;
            break;
        case Row::Name: settings.playerName = name_; break;
        case Row::Port:
            settings.netPort = std::clamp(std::atoi(port_.c_str()), 1, 65535);
            port_ = std::to_string(settings.netPort);
            break;
        default: break;
        }
        return ScreenId::NetplayMenu;
    }

    void drawText(SpriteRenderer& batch, const std::string& value, float y, bool selected) const {
        const float x = 400.f;
        label(batch, value.c_str(), x, y, 20.f, selected ? kWhite : kPale);
        if (edit_.active() && edit_.text == &value && blink_ / 30 % 2 == 0) {
            const float before = widthOf(value.substr(0, edit_.cursor).c_str(), 20.f);
            batch.pushSolid({x + before, y - 2.f, 2.f, 24.f}, kGold);
        }
    }

    FrontendState& state_;
    std::string& code_;
    int& row_;
    std::string name_, address_, port_, server_;
    TextEdit edit_;
    int sound_ = -1, blink_ = 0;
};

const char* refusalWords(net::Refusal refusal) {
    switch (refusal) {
        case net::Refusal::WrongVersion: return say({"相手とゲームのバージョンが違います。", net::refusal_text(refusal)});
        case net::Refusal::WrongGameData: return say({"相手とゲームデータが違います。", net::refusal_text(refusal)});
        case net::Refusal::RoomFull: return say({"部屋が満員か、対戦が始まっています。", net::refusal_text(refusal)});
        case net::Refusal::HostLeft: return say({"ホストが部屋を閉じました。", net::refusal_text(refusal)});
        case net::Refusal::NoSuchRoom: return say({"そのコードの部屋はありません。", net::refusal_text(refusal)});
        case net::Refusal::TooManyTries: return say({"試行回数が多すぎます。1分ほど待ってください。", net::refusal_text(refusal)});
        case net::Refusal::None: break;
    }
    return "";
}

// Who is here and whether they are ready. Everything about the match is chosen on the selection
// screen, which starts by itself once everyone is ready.
class OnlineLobbyScreen : public PanelScreen {
public:
    OnlineLobbyScreen(SpriteRenderer& batch, FrontendState& state, std::string& error) : state_(state) {
        if (uploadBackground(batch, "data/config/0001", {{240, 8, 320, 56}, {340, 250, 420, 150}}, background_, error)) loadFace(batch, error);
        if (!state_.online) {
            error = "the online lobby has no room";
            return;
        }
        choice_.name = frontendSettings().playerName;
        state_.online->lobby->set_choice(choice_);
        state_.online->inMatch = false;
        state_.onlineHumans = 0;
    }
    bool loaded() const { return face_.atlasTexture() >= 0; }
    const char* name() const override { return "netplaylobby"; }
    int takeSound() override { const int cue = sound_; sound_ = -1; return cue; }

    ScreenId update(const ScreenInput& in) override {
        net::Lobby& lobby = *state_.online->lobby;
        ++ticks_;
        if (lobby.refused() != net::Refusal::None) return close(refusalWords(lobby.refused()));
        if (lobby.host_lost()) return close(lostWords(lobby));
        // The lobby takes back a start that someone left, and every ready sign with it.
        if (lobby.is_host() && !lobby.plan().ready[0]) choice_.ready = false;
        if (lobby.is_host() && lobby.can_start()) lobby.start();
        if (lobby.ready()) return begin_selection();

        if (in.cancel) sound_ = 1;
        else if (in.confirm) sound_ = 0;
        else if (in.up || in.down) sound_ = 2;

        if (lobby.join_stage() != net::JoinStage::Joined) {
            if (in.cancel || in.confirm) return leave();
            return ScreenId::NetplayLobby;
        }
        if (in.cancel) return leave();
        if (in.up || in.down) row_ = 1 - row_;
        if (in.confirm) {
            if (row_ == 1) return leave();
            choice_.ready = !choice_.ready;
            lobby.set_choice(choice_);
            state_.onlineMessage.clear();
        }
        return ScreenId::NetplayLobby;
    }

    void draw(SpriteRenderer& batch) const override {
        batch.pushSprite(background_, {0, 0, 800, 600}, 0, 0, 0, 0);
        frame(batch, {"通信対戦 ロビー", "ONLINE LOBBY"}, 40, 540);
        const net::Lobby& lobby = *state_.online->lobby;
        const net::MatchPlan& plan = lobby.plan();
        if (lobby.join_stage() != net::JoinStage::Joined) {
            drawJoining(batch, lobby);
            return;
        }
        if (!lobby.room_code().empty()) {
            const std::string code = std::string(say({"部屋のコード  ", "ROOM CODE  "})) + lobby.room_code();
            centred(batch, code.c_str(), 400, 460, 28.f, kGold);
        } else if (lobby.uses_server()) {
            const std::string waiting = std::string(say({"部屋のコードを取得しています", "Getting a room code"})) + dots();
            centred(batch, ticks_ < kCodeWaitTicks ? waiting.c_str()
                                                   : say({"サーバーから応答がありません。住所で入ることはできます", "The server did not answer. Others can still join by address."}),
                    400, 460, 18.f, kPale);
        }
        // The host chose the format, so a joiner reads it here first.
        label(batch, matchFormatName(plan.duel), 600, 56.f, 20.f, kPale);
        for (int peer = 0; peer < plan.capacity(); ++peer) {
            const float y = 124.f + 46.f * (float)peer;
            if (peer >= plan.peerCount) {
                label(batch, say({"空き", "EMPTY"}), 134, y, 20.f, kTrack);
                continue;
            }
            const UiColor color = peer == lobby.local_peer() ? kWhite : kPale;
            label(batch, plan.names[(size_t)peer].c_str(), 134, y, 20.f, color);
            if (plan.ready[(size_t)peer]) label(batch, say({"準備完了", "READY"}), 400, y, 20.f, kGold);
            if (peer > 0) {
                char ping[24];
                std::snprintf(ping, sizeof ping, "%d ms", (int)plan.pingMs[(size_t)peer]);
                label(batch, ping, 560, y, 20.f, kPale);
            }
        }
        batch.pushSolid({130, 322, 540, 2}, kGold);
        drawRow(batch, 0, choice_.ready ? say({"準備完了を取消", "NOT READY"}) : say({"準備完了", "READY"}));
        drawRow(batch, 1, say({"部屋を出る", "LEAVE"}));
        const std::string problem = lobby.link_problem();
        if (!problem.empty()) help(batch, problem.c_str());
        else if (!state_.onlineMessage.empty()) help(batch, state_.onlineMessage.c_str());
        else if (plan.peerCount < 2) help(batch, say({"相手を待っています", "Waiting for another player."}));
        else help(batch, say({"全員の準備が完了すると始まります。IPアドレスは他の人に見えます", "It starts when everyone is ready. Other players can see your IP address."}));
    }

private:
    static constexpr int kCodeWaitTicks = 300;

    std::string dots() const { return std::string((size_t)(1 + ticks_ / 20 % 3), '.'); }

    void drawJoining(SpriteRenderer& batch, const net::Lobby& lobby) const {
        const bool asking = lobby.join_stage() == net::JoinStage::AskingServer;
        const std::string status = asking ? std::string(say({"部屋を探しています  ", "Looking for room "})) + state_.onlineCode + dots()
                                          : std::string(say({"相手に接続しています", "Connecting to the host"})) + dots();
        centred(batch, status.c_str(), 400, 210, 24.f, kGold);
        batch.pushSolid({116, 344, 568, 34}, kHighlight);
        centred(batch, say({"取消", "CANCEL"}), 400, 350, 20.f, kWhite);
        help(batch, say({"しばらくお待ちください。決定で取消します", "This takes up to 20 seconds. Confirm cancels."}));
    }

    const char* lostWords(const net::Lobby& lobby) const {
        switch (lobby.join_stage()) {
            case net::JoinStage::AskingServer: return say({"サーバーから応答がありません。", "The server did not answer."});
            case net::JoinStage::ReachingHost:
                return lobby.uses_server() ? say({"部屋はありますが、相手から応答がありません。", "Room found, but the host did not answer."})
                                           : say({"その住所から応答がありません。", "Nobody answered at that address."});
            case net::JoinStage::Joined: break;
        }
        return say({"部屋から応答がありません。", "The room stopped answering."});
    }

    void drawRow(SpriteRenderer& batch, int row, const char* value) const {
        const float y = 350.f + 46.f * (float)row;
        const bool selected = row == row_;
        if (selected) batch.pushSolid({116, y - 6.f, 568, 34}, kHighlight);
        centred(batch, value, 400, y, 20.f, selected ? kWhite : kPale);
    }

    // The selection is the same on every machine from here: same starting state, same inputs.
    ScreenId begin_selection() {
        OnlineContext& online = *state_.online;
        online.matchPlan = online.lobby->plan_for_match();
        online.localPeer = online.lobby->local_peer();
        online.resultAlone = false;
        online.inMatch = true;
        online.handedOff = false;
        state_.onlineHumans = online.matchPlan.peerCount;
        state_.duel = online.matchPlan.duel;
        state_.randomState = online.matchPlan.seed;
        state_.timeLimit = 0;
        state_.health = state_.gauge = state_.blueBalloon = state_.redBalloon = 100;
        state_.penaltyDecided = {};
        state_.onlineMessage.clear();
        return ScreenId::Select;
    }
    ScreenId leave() {
        state_.online->lobby->leave();
        state_.onlineMessage.clear();
        return ScreenId::NetplayMenu;
    }
    ScreenId close(const char* why) {
        // The screen keeps updating through the fade out.
        if (state_.onlineMessage != why) std::printf("[online] %s\n", why);
        state_.onlineMessage = why;
        return ScreenId::NetplayMenu;
    }

    FrontendState& state_;
    net::LocalChoice choice_;
    int row_ = 0, sound_ = -1, ticks_ = 0;
};

template <class ScreenType>
std::unique_ptr<Screen> makePanel(SpriteRenderer& batch, FrontendState& state, std::string& error) {
    auto screen = std::make_unique<ScreenType>(batch, state, error);
    if (!screen->loaded()) return nullptr;
    return screen;
}

}  // namespace

std::unique_ptr<Screen> makeOnlineMenuScreen(SpriteRenderer& batch, FrontendState& state, std::string& error) {
    return makePanel<OnlineMenuScreen>(batch, state, error);
}

std::unique_ptr<Screen> makeOnlineLobbyScreen(SpriteRenderer& batch, FrontendState& state, std::string& error) {
    return makePanel<OnlineLobbyScreen>(batch, state, error);
}

}  // namespace ui
