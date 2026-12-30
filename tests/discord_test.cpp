// What Discord is told, and how: the messages, the words for each screen, and a talk with a
// Discord of our own at the end of the pipe.
#include "app/activity.h"
#include "platform/discord.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#ifndef _WIN32
#include <cstdlib>
#include <filesystem>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>
#endif

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) { ++failures; std::printf("FAIL: %s\n", what); }
}

void words() {
    ui::FrontendState state;
    check(activityFor(ui::ScreenId::Title, state).what == "In the menus", "the title");
    check(activityFor(ui::ScreenId::Select, state).detail == "Choosing fighters", "the selection");
    check(activityFor(ui::ScreenId::Battle, state).detail.empty(), "no fighters, no detail");
    state.slots[0].character = 0;
    state.slots[1].character = 1;
    state.slots[2].character = 2;
    const plat::Activity versus = activityFor(ui::ScreenId::Battle, state);
    check(versus.what == "Versus" && versus.detail == "Rena & Mion vs Keiichi", "a versus battle");
    ui::FrontendState duel = state;
    duel.duel = true;
    duel.slots[1] = {};
    const plat::Activity alone = activityFor(ui::ScreenId::Battle, duel);
    check(alone.what == "Duel" && alone.detail == "Rena vs Keiichi", "a duel");
    state.story.active = true;
    check(activityFor(ui::ScreenId::Battle, state).what == "Story", "a story battle");
    state.onlineCode = "WXYZ";
    const plat::Activity room = activityFor(ui::ScreenId::NetplayLobby, state);
    check(room.what == "In an online room" && room.detail.empty(), "a room, without its code");
}

void messages() {
    check(plat::activityMessage(std::nullopt, 7, 1) ==
              R"({"cmd":"SET_ACTIVITY","args":{"pid":7,"activity":null},"nonce":"1"})", "no activity");
    check(plat::activityMessage(plat::Activity{"Versus", "A \"B\" vs C", 5}, 7, 2) ==
              R"({"cmd":"SET_ACTIVITY","args":{"pid":7,"activity":{"timestamps":{"start":5},"details":"Versus","state":"A \"B\" vs C"}},"nonce":"2"})",
          "an activity");
}

#ifndef _WIN32
void talk() {
    char folder[] = "/tmp/daybreak-discord-XXXXXX";
    if (!mkdtemp(folder)) return check(false, "a folder for the pipe");
    setenv("XDG_RUNTIME_DIR", folder, 1);
    const timeval most = {5, 0};
    const int door = socket(AF_UNIX, SOCK_STREAM, 0);
    setsockopt(door, SOL_SOCKET, SO_RCVTIMEO, &most, sizeof most);
    sockaddr_un at = {};
    at.sun_family = AF_UNIX;
    const std::string path = std::string(folder) + "/discord-ipc-0";
    std::memcpy(at.sun_path, path.c_str(), path.size() + 1);
    check(bind(door, reinterpret_cast<const sockaddr*>(&at), sizeof at) == 0 && listen(door, 1) == 0, "the pipe is there");
    {
        plat::Discord discord;
        discord.show(plat::Activity{"Versus", "", 5});
        const int line = accept(door, nullptr, nullptr);
        check(line >= 0, "the game comes to the pipe");
        setsockopt(line, SOL_SOCKET, SO_RCVTIMEO, &most, sizeof most);
        const auto hear = [&](uint32_t& op) {
            uint32_t head[2] = {99, 0};
            std::string body;
            if (recv(line, head, sizeof head, MSG_WAITALL) == static_cast<ssize_t>(sizeof head)) {
                body.resize(head[1]);
                if (recv(line, &body[0], body.size(), MSG_WAITALL) != static_cast<ssize_t>(body.size())) body.clear();
            }
            op = head[0];
            return body;
        };
        const auto say = [&](uint32_t op, const std::string& body) {
            const uint32_t head[2] = {op, static_cast<uint32_t>(body.size())};
            check(send(line, head, sizeof head, 0) == static_cast<ssize_t>(sizeof head) &&
                      send(line, body.data(), body.size(), 0) == static_cast<ssize_t>(body.size()), "Discord speaks");
        };
        uint32_t op = 0;
        check(hear(op).find("\"client_id\":\"1587904684356542527\"") != std::string::npos && op == 0, "it says hello first");
        say(1, R"({"evt":"READY"})");
        check(hear(op).find("\"details\":\"Versus\"") != std::string::npos && op == 1, "and after the answer, what is being played");
        say(3, "abc");
        check(hear(op) == "abc" && op == 4, "a ping is given back");
        discord.show(std::nullopt);
        check(hear(op).find("\"activity\":null") != std::string::npos, "switched off, it is taken away");
        close(line);
    }
    close(door);
    std::filesystem::remove_all(folder);
}
#endif
}  // namespace

int main() {
    words();
    messages();
#ifndef _WIN32
    talk();
#endif
    std::printf("discord_test: %s\n", failures ? "failed" : "ok");
    return failures ? 1 : 0;
}
