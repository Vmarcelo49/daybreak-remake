#pragma once
// What Discord is told about the game: the mode and the fighters. Never a room code, a player's
// name or an address.
#include <string>

#include "battle/weapon_definition.h"
#include "frontend/frontend_state.h"
#include "frontend/screen.h"
#include "platform/discord.h"

inline const char* activityFighter(int character) {
    static constexpr const char* kNames[gameplay::kCharacterCount] = {
        "Rena", "Mion", "Keiichi", "Satoko", "Rika", "Shion", "Tomitake", "Takano",
        "Ooishi", "Akasaka", "Irie", "Chie", "Kasai", "Akane", "Hanyu", "Natsumi",
    };
    return character >= 0 && character < gameplay::kCharacterCount ? kNames[character] : "";
}

// "Rena & Mion vs Keiichi": panels 0 and 1 against 2 and 3.
inline std::string activityFighters(const ui::FrontendState& state) {
    std::string teams[2];
    for (size_t panel = 0; panel < state.slots.size(); ++panel) {
        const std::string name = activityFighter(state.slots[panel].character);
        std::string& team = teams[panel / 2];
        if (!name.empty()) team += (team.empty() ? "" : " & ") + name;
    }
    return teams[0].empty() || teams[1].empty() ? std::string() : teams[0] + " vs " + teams[1];
}

inline plat::Activity activityFor(ui::ScreenId screen, const ui::FrontendState& state) {
    const char* const mode = state.online ? (state.duel ? "Online duel" : "Online match")
                             : state.story.active ? "Story" : state.duel ? "Duel" : "Versus";
    switch (screen) {
        case ui::ScreenId::Select: return {mode, "Choosing fighters"};
        case ui::ScreenId::VsIntro:
        case ui::ScreenId::Battle: return {mode, activityFighters(state)};
        case ui::ScreenId::Result: return {mode, "Results"};
        case ui::ScreenId::StoryTeam: return {"Story", "Choosing a team"};
        case ui::ScreenId::Prologue:
        case ui::ScreenId::StoryAdv:
        case ui::ScreenId::StoryEnding:
        case ui::ScreenId::StaffRoll:
        case ui::ScreenId::GameOver: return {"Story", ""};
        case ui::ScreenId::NetplayLobby: return {"In an online room", ""};
        default: return {"In the menus", ""};
    }
}
