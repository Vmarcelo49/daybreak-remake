#pragma once
// Online play's menu and lobby (docs/ONLINE-PLAN.md, step 6). Screens of our own, not ports of the
// original's FUN_00412110 and FUN_00414750, whose protocol this does not speak.
#include <memory>
#include <string>

#include "frontend/frontend_state.h"
#include "frontend/screen.h"
#include "net/lobby.h"

namespace ui {

struct OnlineContext {
    net::UdpSocket socket;
    std::unique_ptr<net::Lobby> lobby;
    net::MatchPlan matchPlan;  // the match being played, fixed when it starts
    // This machine's number in that plan. The lobby renumbers players when one leaves the room.
    std::uint8_t localPeer = 0;
    // Someone left the match, so each machine pages through the result on its own.
    bool resultAlone = false;
    bool inMatch = false;
    // The VS hand-off has run for this match. It must run exactly once, and before the match is
    // built: the build reads the seats it records (issue #106).
    bool handedOff = false;
};

// Opens a room, in the format state.onlineDuel says, or joins one, leaving state.online set. False
// with `error` when the port cannot be bound or the address cannot be read.
// announce asks the settings' server for a room code; --net-host stays off it, so a test never
// reaches the public server.
bool beginOnlineHost(FrontendState& state, int port, bool announce, std::string& error);
bool beginOnlineJoin(FrontendState& state, const std::string& address, std::string& error);
bool beginOnlineCode(FrontendState& state, const std::string& code, std::string& error);
// A fresh random pair for the match's token and seed.
void onlineMatchNumbers(std::uint32_t& token, std::uint32_t& seed);

std::unique_ptr<Screen> makeOnlineMenuScreen(SpriteRenderer& batch, FrontendState& state, std::string& error);
std::unique_ptr<Screen> makeOnlineLobbyScreen(SpriteRenderer& batch, FrontendState& state, std::string& error);

}  // namespace ui
