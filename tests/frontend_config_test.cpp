#include "frontend/frontend_settings.h"
#include "frontend/frontend_state.h"
#include "frontend/soft_keyboard.h"
#include "frontend/screen_options.h"
#include "frontend/title_backdrop.h"
#include <cstdio>
#include <SDL3/SDL_timer.h>
#define CHECK(x) do { if(!(x)) { std::fprintf(stderr,"failure: %s\n",#x); return 1; } } while(0)
int main() {
    CHECK(ui::kFrontendBattleSlots[0] == 0 && ui::kFrontendBattleSlots[1] == 2);
    auto& settings=ui::frontendSettings(); int changes=0; settings.applyBindings=[&]{++changes;};
    // Column 0 is the keyboard, columns 1..4 the pads of players 1..4 (issue #102). Player 3
    // (slot 2) has a pad; the others have none. The device pressed decides which set changes.
    settings.padTypeForSlot = [](int slot) { return slot == 2 ? 1 : -1; };
    ui::armBindingCapture(0,fnd::input::Jump);
    ui::submitBindingInput(true,0,512); CHECK(ui::bindingCaptureActive());
    ui::submitBindingInput(true,0,6); CHECK(!ui::bindingCaptureActive());
    CHECK(settings.keyboard[fnd::input::Jump]==6); CHECK(settings.keyboard[fnd::input::Shoot]==-1); CHECK(changes==1);
    // A pad pressed on the keys column binds its own player's pad (the owner's report: a
    // pad player could only ever change the keys).
    ui::armBindingCapture(0,fnd::input::Jump); ui::submitBindingInput(false,-1,3);
    CHECK(ui::bindingCaptureActive());   // a pad with no player yet has nothing to change
    ui::submitBindingInput(false,2,9); CHECK(!ui::bindingCaptureActive());
    CHECK(settings.gamepad[2][fnd::input::Jump]==9); CHECK(settings.keyboard[fnd::input::Jump]==6); CHECK(changes==2);
    // A pad column takes its own player's pad, not another player's.
    ui::armBindingCapture(3,fnd::input::Jump); ui::submitBindingInput(false,1,3); CHECK(ui::bindingCaptureActive());
    ui::submitBindingInput(false,2,3); CHECK(settings.gamepad[2][fnd::input::Jump]==3); CHECK(changes==3);
    // A key pressed on a pad column binds the keys.
    ui::armBindingCapture(3,fnd::input::Jump); ui::submitBindingInput(true,0,29);
    CHECK(settings.keyboard[fnd::input::Jump]==29); CHECK(settings.gamepad[2][fnd::input::Jump]==3); CHECK(changes==4);
    // Player 2 has no pad yet, so any pad may set it up, one with no slot included.
    ui::armBindingCapture(2,fnd::input::Jump); ui::submitBindingInput(false,-1,27);
    CHECK(!ui::bindingCaptureActive()); CHECK(settings.gamepad[1][fnd::input::Jump]==27); CHECK(changes==5);
    ui::armBindingCapture(2,fnd::input::Jump); ui::submitBindingInput(false,-1,28);
    CHECK(ui::bindingCaptureActive());   // past the right trigger
    ui::cancelBindingCapture();
    // The confirm that armed the capture arrives as an event stamped before the arming and
    // must not bind itself; a press after it does.
    const uint64_t beforeArming = SDL_GetTicksNS();
    ui::armBindingCapture(3,fnd::input::Shoot);
    ui::submitBindingInput(false,2,0,beforeArming); CHECK(ui::bindingCaptureActive());
    ui::submitBindingInput(false,2,10,SDL_GetTicksNS()); CHECK(!ui::bindingCaptureActive());
    CHECK(settings.gamepad[2][fnd::input::Shoot]==10);
    settings.padTypeForSlot = nullptr;
    bool rowSeen[fnd::input::ActionCount] = {};
    for (auto action : ui::kBindingRowActions) {
        CHECK(!rowSeen[action]);
        rowSeen[action] = true;
    }
    CHECK(ui::kBindingRowActions[4] == fnd::input::Jump);
    CHECK(ui::kBindingRowActions[5] == fnd::input::AttackA);
    CHECK(ui::kBindingRowActions[7] == fnd::input::LockSwitch);
    ui::FrontendSettings display;
    display.resolutions = {{0,0},{800,600},{1920,1080},{3440,1440}};
    display.resolutionIndex = 1;
    int resizeCalls = 0;
    display.applyResolution = [&](const ui::DisplayResolution& size) {
        ++resizeCalls;
        return size.width != 1920;
    };
    CHECK(!display.cycleResolution(1) && resizeCalls == 0);
    display.resolutionAvailable = true;
    CHECK(display.cycleResolution(1) && display.resolutionIndex == 3 && resizeCalls == 2);
    CHECK(display.cycleResolution(1) && display.resolutionIndex == 0);
    CHECK(display.cycleResolution(-1) && display.resolutionIndex == 3);
    display.applyResolution = [&](const ui::DisplayResolution&) { ++resizeCalls; return false; };
    CHECK(!display.cycleResolution(1) && display.resolutionIndex == 3);
    display.resolutions = {{0,0}}; display.resolutionIndex = 0;
    CHECK(!display.cycleResolution(1));
    CHECK(!display.cycleResolution(0));
    ui::SoftKeyboard keyboard; ui::PlayerName name; keyboard.begin(name);
    ui::ScreenInput confirm; confirm.confirm=true;
    for(int i=0;i<10;++i) keyboard.update(confirm); CHECK(keyboard.value().length==8);
    ui::ScreenInput up; up.up=true; keyboard.update(up); CHECK(keyboard.row()==16);
    ui::ScreenInput right; right.right=true; keyboard.update(right); keyboard.update(right);
    keyboard.update(confirm); CHECK(keyboard.value().length==7);
    keyboard.update(right); CHECK(keyboard.update(confirm)==ui::KeyboardResult::Cancelled);
    keyboard.update(right); CHECK(keyboard.update(confirm)==ui::KeyboardResult::Accepted);
    ui::ScreenInput cancel; cancel.cancel=true; CHECK(keyboard.update(cancel)==ui::KeyboardResult::Cancelled);
    ui::PlayerName stale;
    stale.length=1; stale.cells[0]=42; stale.pages[0]=1;
    keyboard.begin(stale);
    keyboard.update(up); keyboard.update(right); keyboard.update(right);
    keyboard.update(confirm);
    CHECK(keyboard.value().length==0 && keyboard.value().pages[0]==0);
    ui::ScreenInput left; left.left=true;
    keyboard.update(left); keyboard.update(confirm);
    CHECK(keyboard.value().length==1 && keyboard.value().pages[0]==0 && keyboard.value().cells[0]==0);

    // --- persistence seam (issue #19): document <-> live settings ---
    settings::UserSettings document;
    document.volumes = {10,20,30,40};
    document.fullscreen = true;
    document.installDir = "/home/u/Games/Higurashi-Daybreak";
    document.keyboard[fnd::input::Jump] = 7;
    document.gamepad[3][fnd::input::Guard] = 9;
    ui::applyUserSettings(settings, document);
    CHECK(settings.volumes.master==10 && settings.volumes.music==20);
    CHECK(settings.volumes.voice==30 && settings.volumes.sfx==40);
    CHECK(settings.fullscreen);
    // The remembered game folder (issue #36) is live state only so that the host's periodic
    // document rebuild (toUserSettings, every frame) cannot erase it: it has to come back
    // out, or the first save after a launch would forget the folder.
    CHECK(settings.installDir == "/home/u/Games/Higurashi-Daybreak");
    CHECK(ui::toUserSettings(settings).installDir == "/home/u/Games/Higurashi-Daybreak");
    CHECK(settings.keyboard[fnd::input::Jump]==7);
    CHECK(settings.gamepad[3][fnd::input::Guard]==9);
    // The stored resolution is the user's CHOICE, never the window's current pixel size:
    // a startup pixel-size event or a drag moves the index without changing the file.
    settings.resolutions = {{0,0},{1280,720},{1920,1080}};
    settings.resolutionChoice = {1280,720};
    settings.resolutionIndex = 0;   // the window is at the desktop size right now
    const settings::UserSettings saved = ui::toUserSettings(settings);
    CHECK(saved.resolution.width==1280 && saved.resolution.height==720);
    settings.resolutionChoice = {0,0};
    CHECK(ui::toUserSettings(settings).resolution == settings::DisplaySize{});
    // Cycling the row IS a choice, and it is the only thing that moves the preference.
    settings.resolutionChoice = {0,0};
    settings.resolutionIndex = 0;
    settings.resolutionAvailable = true;
    settings.applyResolution = [](const ui::DisplayResolution&) { return true; };
    CHECK(settings.cycleResolution(1) && settings.resolutionIndex == 1);
    CHECK(ui::toUserSettings(settings).resolution.width == 1280);
    settings.resolutionIndex = 3;   // an OS resize must not become the preference
    CHECK(ui::toUserSettings(settings).resolution.width == 1280);
    // A restart: the file's bytes come back into a fresh live state.
    std::string error; settings::LoadReport report;
    settings::UserSettings reloaded;
    CHECK(settings::parse(settings::serialize(saved), reloaded, error, report));
    CHECK(reloaded == saved);
    // Issue #10's schema migration reaches the live state: a v1 document (13-entry rows,
    // with the removed heavy binding) loads, drops that entry, and every other binding
    // lands on the right action.
    {
        std::string v1 = "version = 1\n[bindings]\nkeyboard = ";
        for (int a = 0; a < 13; ++a) v1 += (a ? "," : "") + std::to_string(200 + a);
        v1 += "\n";
        settings::UserSettings migrated;
        std::string migrationError;
        settings::LoadReport migrationReport;
        CHECK(settings::parse(v1, migrated, migrationError, migrationReport));
        CHECK(migrationReport.warnings == 1);
        ui::FrontendSettings fromV1;
        ui::applyUserSettings(fromV1, migrated);
        CHECK(fromV1.keyboard[fnd::input::Up] == 200);
        CHECK(fromV1.keyboard[fnd::input::AttackA] == 204);
        CHECK(fromV1.keyboard[fnd::input::Guard] == 206);   // the heavy entry was dropped
        CHECK(fromV1.keyboard[fnd::input::Pause] == 212);
        CHECK(ui::kBindingRowActions[4] == fnd::input::Jump);
        CHECK(sizeof(ui::kBindingRowActions) / sizeof(ui::kBindingRowActions[0]) ==
              (size_t)fnd::input::ActionCount);
        bool seen[fnd::input::ActionCount] = {};
        for (auto action : ui::kBindingRowActions) {
            CHECK(!seen[action]);
            seen[action] = true;
        }
        for (int a = 0; a < fnd::input::ActionCount; ++a) CHECK(seen[a]);
    }
    // Issue #21's v2 -> v3 migration reaches the live state too: a v2 document carrying
    // volumes and bindings loads with every value intact, and the toon toggle lands at its
    // default (off) until the row flips it. The flip is live state — what the renderer
    // reads each frame — and what toUserSettings() persists, so a restart restores it.
    {
        std::string v2Keyboard, v2Pad;
        for (int a = 0; a < fnd::input::ActionCount; ++a) {
            v2Keyboard += (a ? "," : "") + std::to_string(300 + a);
            v2Pad += (a ? "," : "") + std::to_string(a % 20);
        }
        const std::string v2 = "version = 2\n[display]\nfullscreen = true\n"
                               "[audio]\nmaster = 15\nmusic = 25\nvoice = 35\nsfx = 45\n"
                               "[bindings]\nkeyboard = " + v2Keyboard + "\npad1 = " + v2Pad + "\n";
        settings::UserSettings migrated;
        std::string migrationError;
        settings::LoadReport migrationReport;
        CHECK(settings::parse(v2, migrated, migrationError, migrationReport));
        CHECK(migrationReport.warnings == 0);   // v2 -> v3 drops nothing
        ui::FrontendSettings fromV2;
        ui::applyUserSettings(fromV2, migrated);
        CHECK(fromV2.volumes.master == 15 && fromV2.volumes.music == 25);
        CHECK(fromV2.volumes.voice == 35 && fromV2.volumes.sfx == 45);
        CHECK(fromV2.fullscreen);
        CHECK(fromV2.keyboard[fnd::input::Up] == 300);
        CHECK(fromV2.keyboard[fnd::input::Guard] == 305);
        CHECK(fromV2.keyboard[fnd::input::Pause] == 311);
        CHECK(fromV2.gamepad[0][fnd::input::Guard] == 5 % 20);
        CHECK(!fromV2.toonRendering);   // the v3 key defaults off for a v2 file
        fromV2.toonRendering = true;    // the Options row's flip
        const settings::UserSettings withToon = ui::toUserSettings(fromV2);
        CHECK(withToon.toonRendering);
        CHECK(withToon.volumes.master == 15 && withToon.keyboard[fnd::input::Guard] == 305);
        settings::UserSettings reparsed;
        std::string restartError;
        settings::LoadReport restartReport;
        CHECK(settings::parse(settings::serialize(withToon), reparsed, restartError, restartReport));
        CHECK(reparsed == withToon);
        ui::FrontendSettings afterRestart;
        ui::applyUserSettings(afterRestart, reparsed);
        CHECK(afterRestart.toonRendering);
        CHECK(afterRestart.volumes.sfx == 45 && afterRestart.keyboard[fnd::input::Pause] == 311);
    }
    // Issue #98's title backdrop: the setting reaches the live state, the Options row cycles
    // it, a value the file cannot mean keeps the original art, and a v7 file loads with the
    // original art (which is what a v7 build showed).
    {
        ui::FrontendSettings chosen;
        chosen.titleBackdrop = "stage03";
        const settings::UserSettings document98 = ui::toUserSettings(chosen);
        CHECK(document98.titleBackdrop == "stage03");
        const std::string text98 = settings::serialize(document98);
        CHECK(text98.find("[title]") != std::string::npos);
        CHECK(text98.find("backdrop = stage03") != std::string::npos);
        settings::UserSettings back98;
        std::string error98;
        settings::LoadReport report98;
        CHECK(settings::parse(text98, back98, error98, report98));
        CHECK(back98.titleBackdrop == "stage03");
        ui::FrontendSettings live98;
        ui::applyUserSettings(live98, back98);
        CHECK(live98.titleBackdrop == "stage03");

        // The admitted values: empty (the original art), or a stage directory.
        CHECK(settings::storableTitleBackdrop(""));
        CHECK(settings::storableTitleBackdrop("stage03"));
        CHECK(!settings::storableTitleBackdrop("stage3"));
        CHECK(!settings::storableTitleBackdrop("stage03x"));
        CHECK(!settings::storableTitleBackdrop("../data"));
        CHECK(!settings::storableTitleBackdrop("/absolute"));

        // The shipped default is the composed shrine by day, so a fresh document and a
        // migrated one both land on it; ORIGINAL (empty) is a choice, not the default.
        CHECK(ui::FrontendSettings{}.titleBackdrop == "stage03");
        CHECK(settings::UserSettings{}.titleBackdrop == "stage03");
        // The Options row cycles the table and wraps; a stage the list does not carry snaps
        // onto it, so one press always reaches a labelled choice.
        CHECK(ui::titleBackdropIndex("stage03") == 1);
        CHECK(ui::titleBackdropIndex("stage99") < 0);
        CHECK(ui::cycleTitleBackdrop("", 1) == "stage03");
        CHECK(ui::cycleTitleBackdrop("", -1) == "stage13");
        CHECK(ui::cycleTitleBackdrop("stage13", 1) == "");
        CHECK(ui::cycleTitleBackdrop("stage99", 1) == "");
        CHECK(ui::cycleTitleBackdrop("stage99", -1) == "stage13");
        CHECK(ui::titleBackdropLabel("stage13") != "stage13");   // a labelled choice
        CHECK(ui::titleBackdropLabel("stage99") == "stage99");   // unlisted: the directory
        CHECK(ui::titleBackdropIndex("stage06") < 0);            // the upper shrine is not curated

        // A value that is not a stage directory warns and leaves the original art; "off" is
        // the documented spelling of the same thing and is not a warning.
        settings::UserSettings rejected98;
        std::string rejectedError98;
        settings::LoadReport rejectedReport98;
        CHECK(settings::parse("version = 8\n[game]\ninstall_dir =\n[title]\nbackdrop = ../../etc\n",
                              rejected98, rejectedError98, rejectedReport98));
        CHECK(rejectedReport98.warnings == 1 && rejected98.titleBackdrop == "stage03");   // keeps the default
        settings::UserSettings off98;
        std::string offError98;
        settings::LoadReport offReport98;
        CHECK(settings::parse("version = 8\n[game]\ninstall_dir =\n[title]\nbackdrop = off\n",
                              off98, offError98, offReport98));
        CHECK(offReport98.warnings == 0 && off98.titleBackdrop.empty());

        // v7 -> v8 drops nothing and defaults the backdrop to the original art.
        settings::UserSettings fromV7;
        std::string fromV7Error;
        settings::LoadReport fromV7Report;
        CHECK(settings::parse("version = 7\n[game]\ninstall_dir =\n[render]\ntoon = true\n",
                              fromV7, fromV7Error, fromV7Report));
        CHECK(fromV7Report.warnings == 0);
        CHECK(fromV7.toonRendering && fromV7.titleBackdrop == "stage03");   // the shipped default
    }
    // The screen-filter row's setting reaches the live state and comes back out of it.
    {
        settings::UserSettings document;
        document.postEffect = "soft";
        ui::FrontendSettings live;
        ui::applyUserSettings(live, document);
        CHECK(live.postEffect == "soft");
        live.postEffect = "crisp";   // the Options row's step
        CHECK(ui::toUserSettings(live).postEffect == "crisp");
    }
    // So do the vsync and frame-limit rows.
    {
        settings::UserSettings document;
        document.vsync = false;
        document.frameLimit = 144;
        document.discordStatus = false;
        ui::FrontendSettings live;
        ui::applyUserSettings(live, document);
        CHECK(!live.vsync && live.frameLimit == 144 && !live.discordStatus);
        CHECK(!ui::toUserSettings(live).discordStatus);
        CHECK(!ui::toUserSettings(live).vsync && ui::toUserSettings(live).frameLimit == 144);
    }
    ui::FrontendSettings fresh;
    fresh.resolutions = settings.resolutions;
    fresh.resolutionIndex = 2;   // what the new display happened to default to
    ui::applyUserSettings(fresh, reloaded);
    CHECK(fresh.volumes.master==10 && fresh.volumes.sfx==40);
    CHECK(fresh.keyboard[fnd::input::Jump]==7 && fresh.gamepad[3][fnd::input::Guard]==9);
    CHECK(fresh.fullscreen);
    CHECK(fresh.installDir == "/home/u/Games/Higurashi-Daybreak");   // a restart keeps the folder
    return 0;
}
