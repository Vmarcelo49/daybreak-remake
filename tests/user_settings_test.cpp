// settings persistence host test (issue #19): the parser, the validator, the atomic
// write and the two placement policies — all device-free (no SDL, no window, no pad).
#include "settings/user_settings.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#if !defined(_WIN32)
#include <unistd.h>
#endif

#include "input/gamepad_identity.h"
#include "input/input_sdl3.h"

namespace fs = std::filesystem;

namespace {

// The document's own version, never a literal: a schema bump must not turn this test red.
// The version-dependent checks below mean "current" and "one past current", so v8 nearly
// shipped with this file still asserting v7 and failing.
std::string currentVersionLine() {
    return "version = " + std::to_string(settings::kSchemaVersion) + "\n";
}
std::string futureVersionLine() {
    return "version = " + std::to_string(settings::kSchemaVersion + 1) + "\n";
}

int g_checks = 0;
int g_failures = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::printf("  FAIL %s\n", what.c_str());
    }
}

void checkInt(const std::string& what, long long expected, long long actual) {
    ++g_checks;
    if (expected != actual) {
        ++g_failures;
        std::printf("  FAIL %s: expected %lld, got %lld\n", what.c_str(), expected, actual);
    }
}

void checkStr(const std::string& what, const std::string& expected, const std::string& actual) {
    ++g_checks;
    if (expected != actual) {
        ++g_failures;
        std::printf("  FAIL %s: expected '%s', got '%s'\n", what.c_str(), expected.c_str(),
                    actual.c_str());
    }
}

// A fresh directory per case, so no case can see another's file.
fs::path scratch(const char* name) {
    const fs::path dir = fs::temp_directory_path() / (std::string("dbd19-") + name);
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    return dir;
}

void writeFile(const fs::path& path, const std::string& text) {
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << text;
}

// Parses and reports the verdict, keeping the call sites one line each.
bool parses(const std::string& text, settings::UserSettings& out, std::string& error) {
    settings::LoadReport report;
    return settings::parse(text, out, error, report);
}

}  // namespace

int main() {
    std::printf("\n-- defaults: no config is the same as the shipped bindings\n");
    {
        settings::UserSettings defaults;
        checkInt("keyboard Up default", fnd::input::sdl3::kP1ScancodeByAction[fnd::input::Up],
                 defaults.keyboard[fnd::input::Up]);
        checkInt("every action has a default binding (no unbound stand-in left)",
                 fnd::input::sdl3::kP1ScancodeByAction[fnd::input::Pause],
                 defaults.keyboard[fnd::input::Pause]);
        for (int a = 0; a < fnd::input::ActionCount; ++a)
            check(defaults.keyboard[static_cast<size_t>(a)] ==
                      fnd::input::sdl3::kP1ScancodeByAction[a],
                  "keyboard default for action " + std::to_string(a));
        checkInt("pad1 Guard default", fnd::input::sdl3::kPadButtonByAction[fnd::input::Guard],
                 defaults.gamepad[0][fnd::input::Guard]);
        checkInt("master default", 100, defaults.volumes.master);
        checkInt("music default", 100, defaults.volumes.music);
        checkInt("voice default", 100, defaults.volumes.voice);
        checkInt("sfx default", 100, defaults.volumes.sfx);
        check(!defaults.fullscreen, "fullscreen default is off");
        check(!defaults.toonRendering, "toon rendering default is off (the shipped state)");
        check(defaults.installDir.empty(), "no game folder is remembered before one is opened");
        check(!defaults.shadowRendering,
              "character shadows default is off (what every banked capture was made in)");
        check(defaults.resolution == settings::DisplaySize{0, 0}, "resolution default is desktop");
        check(defaults.padGuid[0].empty() && defaults.padGuid[3].empty(),
              "no controller identity before a pad is seen");
    }

    std::printf("\n-- pad layout (issue #102): new defaults, triggers, the old default row\n");
    {
        settings::UserSettings defaults;
        checkInt("A is jump", 0, defaults.gamepad[0][fnd::input::Jump]);
        checkInt("B is guard", 1, defaults.gamepad[0][fnd::input::Guard]);
        checkInt("X is melee", 2, defaults.gamepad[0][fnd::input::AttackA]);
        checkInt("Y changes target", 3, defaults.gamepad[0][fnd::input::LockSwitch]);
        checkInt("RB shoots", 10, defaults.gamepad[0][fnd::input::Shoot]);
        checkInt("LB is special", 9, defaults.gamepad[0][fnd::input::Special]);
        checkInt("RT is tactics", fnd::input::sdl3::kPadRightTrigger,
                 defaults.gamepad[0][fnd::input::Tactics]);
        checkInt("Start pauses", 6, defaults.gamepad[0][fnd::input::Pause]);
        const std::string text = settings::serialize(defaults);
        const std::string row = "pad2 = ";
        const size_t at = text.find(row);
        check(at != std::string::npos, "the document has a pad2 row");
        if (at != std::string::npos) {
            const size_t end = text.find('\n', at);
            settings::UserSettings parsed;
            std::string error;
            std::string old = text;
            old.replace(at, end - at, row + "11, 12, 13, 14, 2, 0, 3, 1, 10, 4, 9, 6");
            check(parses(old, parsed, error) && parsed.gamepad[1] == defaults.gamepad[1],
                  "a pad row with the old default layout takes the new one: " + error);
            std::string custom = text;
            custom.replace(at, end - at, row + "11, 12, 13, 14, 2, 0, 3, 1, 10, 4, 9, 27");
            check(parses(custom, parsed, error) && parsed.gamepad[1][fnd::input::Pause] == 27,
                  "a rebound row is kept, and the right trigger is a valid code: " + error);
            std::string beyond = text;
            beyond.replace(at, end - at, row + "11, 12, 13, 14, 2, 0, 3, 1, 10, 4, 9, 28");
            parses(beyond, parsed, error);
            checkInt("a code past the right trigger is refused", defaults.gamepad[1][fnd::input::Pause],
                     parsed.gamepad[1][fnd::input::Pause]);
        }
    }

    std::printf("\n-- round trip: serialize -> parse is lossless for the persisted set\n");
    {
        settings::UserSettings original;
        original.fullscreen = true;
        original.resolution = {1280, 720};
        original.volumes = {80, 70, 60, 50};
        original.toonRendering = true;
        original.installDir = "/home/u/Games/Higurashi-Daybreak";
        original.language = "en";
        original.playerName = "RIKA 7";
        original.netPort = 40000;
        original.netInputDelay = 3;
        original.netLastHost = "10.0.0.2:37564";
        original.netServer = "203.0.113.10:37565";
        original.shadowRendering = true;
        original.keyboard[fnd::input::Jump] = 42;
        original.keyboard[fnd::input::Guard] = -1;   // an explicitly unbound action
        original.gamepad[2][fnd::input::Guard] = 7;
        original.padGuid[1] = "030000005e0400008e02000000007801";
        original.padName[1] = "Xbox Wireless Controller";
        settings::UserSettings parsed;
        std::string error;
        check(parses(settings::serialize(original), parsed, error),
              "the port's own output parses: " + error);
        check(parsed == original, "round trip preserves every persisted field");
        check(parses(settings::serialize(settings::UserSettings{}), parsed, error),
              "the default document parses");
        check(parsed == settings::UserSettings{}, "the default document round-trips");
        check(settings::languageForLocale("ja").empty(), "a Japanese system keeps the game's own text");
        check(settings::languageForLocale("pt") == "en" && settings::languageForLocale("") == "en",
              "anywhere else, and an unknown system, is English");
        // The file leaves the default out, so a later build can move the server for everyone.
        const std::string defaults = settings::serialize(settings::UserSettings{});
        check(defaults.find(settings::kDefaultServer) == std::string::npos, "the default server is not written");
        const auto withServer = [&](const std::string& value) {
            std::string text = defaults;
            const std::string key = "\nserver = ";
            return text.insert(text.find(key) + key.size(), value);
        };
        check(parses(withServer("000.000.000.000:37565"), parsed, error) && parsed.netServer == settings::kDefaultServer,
              "0.2.0's zero placeholder means the default server");
        check(parses(withServer("203.0.113.10:37565"), parsed, error) && parsed.netServer == "203.0.113.10:37565",
              "another server is kept");
        // The document must not grow a session-state field by accident: no persisted KEY
        // may name one (the header comment explains why they are absent).
        bool sessionKey = false;
        std::istringstream lines(settings::serialize(original));
        std::string line;
        while (std::getline(lines, line)) {
            if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') continue;
            const size_t equals = line.find('=');
            if (equals == std::string::npos) continue;
            const std::string key = line.substr(0, equals);
            if (key.find("title") != std::string::npos || key.find("result") != std::string::npos ||
                key.find("session") != std::string::npos || key.find("punish") != std::string::npos)
                sessionKey = true;
        }
        check(!sessionKey, "no session state (titles/results) is serialized");
    }

    std::printf("\n-- versioning: only this schema version is applied\n");
    {
        settings::UserSettings out;
        std::string error;
        check(!parses("[display]\nfullscreen = true\n", out, error), "missing version is rejected");
        check(error.find("version") != std::string::npos, "the reason names the version line");
        check(!parses(futureVersionLine() + "[display]\nfullscreen = true\n", out, error),
              "an unsupported version is rejected");
        check(error.find("unsupported config version " +
                         std::to_string(settings::kSchemaVersion + 1)) != std::string::npos,
              "the reason names the version it found");
        // v1-v5 are previous schemas and are MIGRATED, not rejected: issue #10 removed the
        // port-invented heavy binding, issue #21 added the toon toggle, issue #36 added the
        // remembered game folder (v4), and issue #21 row 1 added the shadow toggle (v5).
        check(parses("version = 1\n[display]\nfullscreen = true\n", out, error),
              "the oldest schema still loads");
        check(parses("version = 2\n[display]\nfullscreen = true\n", out, error),
              "the previous schema still loads");
        check(parses("version = 3\n[display]\nfullscreen = true\n", out, error),
              "the schema before this one still loads");
        check(!parses("version = 1.0\n", out, error), "a non-integer version is rejected");
        check(parses("version = 1\nversion = 1\n", out, error),
              "a repeated version line is accepted (last wins)");
        check(!parses("[display]\nversion = 1\n", out, error),
              "version inside a section does not count as the version line");
        // An unknown key is forward compatibility, not corruption; an unknown SECTION is
        // not, because a newer schema ships with a version bump.
        settings::LoadReport report;
        check(!settings::parse("version = 1\n[netplay]\nrollback = 1\n", out, error, report),
              "an unknown section is rejected");
        settings::UserSettings warned;
        check(settings::parse("version = 2\n[audio]\nmaster = 40\nsurround = 1\n", warned, error, report),
              "an unknown key inside a known section is tolerated");
        checkInt("the known key still applied", 40, warned.volumes.master);
        checkInt("one warning for the unknown key", 1, report.warnings);
    }

    std::printf("\n-- malformed files: structure errors reject the whole document\n");
    {
        settings::UserSettings out;
        std::string error;
        const char* cases[] = {
            "this is not a config file at all\n",
            "master = 50\n",                                  // key before any section
            "version = 1\n[display\nfullscreen = true\n",      // unterminated section
            "version = 1\n[display]\nfullscreen\n",            // no '='
            "version = 1\n[display]\n = true\n",               // empty key
            "version = 1\n[netplay]\nrollback = 1\n",         // unknown section
        };
        for (const char* text : cases) {
            out = settings::UserSettings{};
            check(!parses(text, out, error), std::string("rejected: ") + text);
            check(out == settings::UserSettings{}, "a rejected file leaves the defaults alone");
            check(!error.empty(), "a rejection always explains itself");
        }
        // A binary file (the original's config.dat, a truncated download) must not be
        // parsed as text.
        std::string binary = "version = 1\n[audio]\nmaster = 50\n";
        binary.push_back('\0');
        binary += "junk";
        out = settings::UserSettings{};
        check(!parses(binary, out, error), "a NUL byte is rejected");
        check(error.find("NUL") != std::string::npos, "the reason names the NUL byte");
        // The report keeps what the loader already knew: the file was there.
        {
            const fs::path dir = scratch("report");
            const std::string path = (dir / "settings.conf").string();
            writeFile(path, "garbage\n");
            settings::LoadReport report;
            settings::UserSettings ignored;
            check(!settings::load(path, ignored, report), "a present but malformed file fails to load");
            check(report.existed, "the report still says the file existed");
            check(!report.loaded, "and that nothing was applied");
            check(!report.messages.empty(), "with a reason for the console");
        }
        // Truncation: a file cut anywhere must not be applied half-way. Cutting the port's
        // own output mid-line is the realistic case (a killed writer without the atomic
        // rename cannot happen, but a hand-edited file can).
        const std::string full = settings::serialize(settings::UserSettings{});
        bool rejectedSomewhere = false;
        for (size_t cut = 1; cut < full.size(); cut += 37) {
            out = settings::UserSettings{};
            if (!parses(full.substr(0, cut), out, error)) rejectedSomewhere = true;
        }
        check(rejectedSomewhere, "a truncated document is rejected, not applied");
        // Size and line limits: a hostile file cannot make the parser work.
        out = settings::UserSettings{};
        check(!parses("version = 1\n" + std::string(70 * 1024, '#'), out, error),
              "an oversized file is rejected");
        out = settings::UserSettings{};
        check(!parses("version = 1\n[audio]\nmaster = " + std::string(600, '1'), out, error),
              "an oversized line is rejected");
        out = settings::UserSettings{};
        check(!parses("version = 1\n[audio]\n" + std::string(2000, 'k') + " = 1\n", out, error),
              "an oversized key is rejected");
    }

    std::printf("\n-- value errors: that key keeps its default, the rest still applies\n");
    {
        settings::LoadReport report;
        settings::UserSettings out;
        std::string error;
        const std::string text =
            "version = 2\n"
            "[display]\n"
            "fullscreen = maybe\n"
            "resolution = 1280x720\n"
            "[audio]\n"
            "master = 101\n"
            "music = -1\n"
            "voice = abc\n"
            "sfx = 55\n"
            "[bindings]\n"
            "keyboard = 1,2,3\n"
            "pad1 = 1,2,3,4,5,6,7,8,9,10,11,12,26\n"
            "[controllers]\n"
            "pad1_guid = short\n";
        check(settings::parse(text, out, error, report), "a value error does not reject the file: " + error);
        check(!out.fullscreen, "fullscreen kept its default");
        check(out.resolution == settings::DisplaySize{1280, 720}, "a valid value still applies");
        checkInt("master kept its default", 100, out.volumes.master);
        checkInt("music kept its default", 100, out.volumes.music);
        checkInt("voice kept its default", 100, out.volumes.voice);
        checkInt("sfx applied", 55, out.volumes.sfx);
        checkInt("a short keyboard row keeps every default",
                 fnd::input::sdl3::kP1ScancodeByAction[fnd::input::Jump], out.keyboard[fnd::input::Jump]);
        checkInt("an out-of-range pad button keeps every default",
                 fnd::input::sdl3::kPadButtonByAction[fnd::input::Guard], out.gamepad[0][fnd::input::Guard]);
        checkStr("a short GUID is still a usable identity", "short", out.padGuid[0]);
        checkInt("six warnings (5 values + the short row counts once each)", 6, report.warnings);
        // A v1 row is one entry WIDER (the removed heavy binding), so the same text is a
        // short row under v2 and a valid row under v1: the migration is what keeps an
        // existing config loading.
        {
            settings::LoadReport legacyReport;
            settings::UserSettings legacy;
            std::string row;
            for (int a = 0; a < fnd::input::ActionCount; ++a)
                row += (a ? "," : "") + std::to_string(10 + a);
            check(settings::parse("version = 2\n[bindings]\nkeyboard = " + row + "\n",
                                  legacy, error, legacyReport),
                  "the 12-entry row is the current width: " + error);
            std::string stale;
            for (int a = 0; a < 13; ++a) stale += (a ? "," : "") + std::to_string(10 + a);
            // A wrong-width row is a VALUE error (that row keeps its defaults, the rest of
            // the file still applies) — the module's documented rule.
            settings::LoadReport staleReport;
            settings::UserSettings staleOut;
            check(settings::parse("version = 2\n[bindings]\nkeyboard = " + stale + "\n",
                                  staleOut, error, staleReport),
                  "a 13-entry row does not reject the file");
            checkInt("it is one value warning", 1, staleReport.warnings);
            checkInt("and that row kept the defaults",
                     fnd::input::sdl3::kP1ScancodeByAction[fnd::input::Guard],
                     staleOut.keyboard[fnd::input::Guard]);
            settings::LoadReport migrated;
            settings::UserSettings out2;
            // The v1 row carries the removed heavy binding between AttackA and Guard: 13
            // entries, with the sixth being the heavy key.
            std::string v1row;
            for (int a = 0; a < 13; ++a) v1row += (a ? "," : "") + std::to_string(100 + a);
            std::string v1pad;
            for (int a = 0; a < 13; ++a) v1pad += (a ? "," : "") + std::to_string(a % 20);
            const std::string v1 = "version = 1\n[bindings]\nkeyboard = " + v1row +
                                   "\npad1 = " + v1pad + "\n[audio]\nmaster = 70\n";
            check(settings::parse(v1, out2, error, migrated), "a v1 config loads: " + error);
            checkInt("and reports the migration", 1, migrated.warnings);
            checkStr("bindings before the removed one are kept", "100",
                     std::to_string(out2.keyboard[fnd::input::Up]));
            checkStr("the entry AFTER the removed heavy binding shifted down", "106",
                     std::to_string(out2.keyboard[fnd::input::Guard]));
            checkInt("the removed heavy slot is gone: Guard is index 5",
                     (int)fnd::input::Guard, 5);
            checkInt("the last v1 entry lands on the last action", 112,
                     out2.keyboard[fnd::input::Pause]);
            checkInt("the pad row migrated the same way", 6 % 20,
                     out2.gamepad[0][fnd::input::Guard]);
            checkInt("and the rest of the file still applied", 70, out2.volumes.master);
            // Saving after a migration writes the current schema.
            const std::string saved = settings::serialize(out2);
            check(saved.find(currentVersionLine()) != std::string::npos,
                  "a migrated document saves as the current version");
        }
        // Inline comments are not a feature: the value must parse whole.
        report = settings::LoadReport{};
        out = settings::UserSettings{};
        check(settings::parse("version = 1\n[audio]\nmaster = 50 # half\n", out, error, report),
              "a trailing comment is tolerated as a value error");
        checkInt("and the value keeps its default", 100, out.volumes.master);
        // Hostile text in the identity fields.
        report = settings::LoadReport{};
        out = settings::UserSettings{};
        std::string hostile = "version = 1\n[controllers]\npad2_name = ";
        hostile += std::string(200, 'x');
        hostile += "\npad3_guid = ok\n";
        check(settings::parse(hostile, out, error, report), "long text is a value error, not a rejection");
        check(out.padName[1].empty(), "an over-long name is dropped");
        checkStr("a valid sibling still applies", "ok", out.padGuid[2]);
    }

    std::printf("\n-- schema migrations: a v2 file keeps every value and gains the new keys\n");
    {
        // A v2 document as v2 wrote it: display, audio, both binding families and the
        // controller identity, with the 12-entry rows issue #10 settled on.
        std::string keyboard, pad;
        for (int a = 0; a < fnd::input::ActionCount; ++a) {
            keyboard += (a ? "," : "") + std::to_string(10 + a);
            pad += (a ? "," : "") + std::to_string(a % 20);
        }
        const std::string v2 =
            "version = 2\n"
            "[display]\n"
            "fullscreen = true\n"
            "resolution = 1280x720\n"
            "[audio]\n"
            "master = 70\n"
            "music = 60\n"
            "voice = 50\n"
            "sfx = 40\n"
            "[bindings]\n"
            "keyboard = " + keyboard + "\n"
            "pad2 = " + pad + "\n"
            "[controllers]\n"
            "pad2_guid = 030000005e0400008e02000000007801\n";
        settings::UserSettings migrated;
        settings::LoadReport report;
        std::string error;
        check(settings::parse(v2, migrated, error, report), "a v2 document loads: " + error);
        // Nothing is dropped by v2 -> v3 (the toggle did not exist, so it takes its
        // default), which is why this migration is context and not a warning.
        checkInt("a v2 migration drops nothing, so it reports no warning", 0, report.warnings);
        check(!report.messages.empty() &&
                  report.messages[0].find("version 2") != std::string::npos,
              "and says which version it migrated from");
        check(migrated.fullscreen, "the display toggle is kept");
        check(migrated.resolution == settings::DisplaySize{1280, 720}, "the resolution is kept");
        checkInt("master volume kept", 70, migrated.volumes.master);
        checkInt("music volume kept", 60, migrated.volumes.music);
        checkInt("voice volume kept", 50, migrated.volumes.voice);
        checkInt("sfx volume kept", 40, migrated.volumes.sfx);
        checkInt("keyboard row kept, first action", 10, migrated.keyboard[fnd::input::Up]);
        checkInt("keyboard row kept, last action", 21, migrated.keyboard[fnd::input::Pause]);
        checkInt("pad row kept on its own player", 5 % 20, migrated.gamepad[1][fnd::input::Guard]);
        checkStr("controller identity kept", "030000005e0400008e02000000007801",
                 migrated.padGuid[1]);
        check(!migrated.toonRendering, "the v3 toggle takes its default (off) for a v2 file");
        check(migrated.installDir.empty(),
              "the v4 game-folder key takes its default (nothing remembered) for a v2 file");
        check(!migrated.shadowRendering, "and so does the v5 shadow toggle");
        // The next save writes the current schema, and every toggle round-trips from there.
        const std::string saved = settings::serialize(migrated);
        check(saved.find(currentVersionLine()) != std::string::npos,
              "the next save writes the current version");
        check(saved.find("[render]") != std::string::npos && saved.find("toon = false") != std::string::npos,
              "with the toon toggle written at its value");
        check(saved.find("shadows = false") != std::string::npos,
              "and the shadow toggle beside it");
        check(saved.find("install_dir = \n") != std::string::npos,
              "and the game-folder key written empty (unchosen)");
        settings::UserSettings reloaded;
        check(parses(saved, reloaded, error), "the migrated document parses back: " + error);
        check(reloaded == migrated, "and every value survives the migration");
        migrated.toonRendering = true;
        migrated.shadowRendering = true;
        settings::UserSettings on;
        check(parses(settings::serialize(migrated), on, error), "a v5 document with both on parses");
        check(on.toonRendering && on.shadowRendering && on == migrated,
              "both toggles round-trip through the file");
        // A wrong value for a new key is a value error like any other: that key keeps its
        // default and the rest of the file still applies.
        settings::LoadReport bad;
        settings::UserSettings badOut;
        check(settings::parse("version = 5\n[game]\ninstall_dir = /tmp/g\n"
                              "[render]\ntoon = maybe\nshadows = perhaps\n"
                              "[audio]\nmaster = 55\n",
                              badOut, error, bad),
              "bad toggle values do not reject the file");
        check(!badOut.toonRendering && !badOut.shadowRendering, "both kept their defaults");
        checkInt("the rest of the file applied", 55, badOut.volumes.master);
        checkInt("one warning per bad value", 2, bad.warnings);
    }

    // Issue #21 row 1 took the schema to v5 because #36 took v4 for [game] install_dir
    // while this row was in flight, so the shadow toggle must migrate from *both* older
    // versions additively — a file written before the toggle existed means "off", and
    // nothing else in it may move.
    std::printf("\n-- v3 and v4 documents migrate to v5, additively\n");
    {
        settings::UserSettings out;
        settings::LoadReport report;
        std::string error;
        check(settings::parse("version = 3\n[render]\ntoon = true\n[audio]\nmaster = 61\n",
                              out, error, report),
              "a v3 document loads: " + error);
        check(out.toonRendering, "its toon value is kept");
        check(!out.shadowRendering, "and the v5 toggle takes its default (off)");
        checkInt("with no warning", 0, report.warnings);
        check(!report.messages.empty() &&
                  report.messages[0].find("version 3") != std::string::npos,
              "and the report says which version it migrated from");

        settings::UserSettings v4;
        settings::LoadReport report4;
        check(settings::parse("version = 4\n[render]\ntoon = true\n[audio]\nmaster = 62\n",
                              v4, error, report4),
              "a v4 document loads: " + error);
        check(v4.toonRendering && !v4.shadowRendering, "a v4 file keeps its toon and gains off");
        checkInt("with no warning", 0, report4.warnings);
        check(!report4.messages.empty() &&
                  report4.messages[0].find("version 4") != std::string::npos,
              "and reports v4");

        // A version this build does not know is still refused, so the migration chain
        // cannot silently accept a future document.
        settings::UserSettings future;
        settings::LoadReport futureReport;
        check(!settings::parse(futureVersionLine() + "[render]\ntoon = true\n", future,
                               error, futureReport),
              "a document one version ahead is refused");
    }

    // Issue #98 took the schema to v8 with [title] backdrop. A v7 file must keep every
    // value and mean "the original title art", which is what a v7 build showed.
    std::printf("\n-- issue #98: a v7 file keeps everything and means the original title art\n");
    {
        settings::UserSettings out;
        settings::LoadReport report;
        std::string error;
        check(settings::parse("version = 7\n[render]\ntoon = true\nshadows = true\n"
                              "[audio]\nmaster = 63\n",
                              out, error, report),
              "a v7 document loads: " + error);
        check(out.toonRendering && out.shadowRendering, "both toggles are kept");
        checkInt("the rest of the file applied", 63, out.volumes.master);
        checkStr("and the title backdrop is the shipped default", "stage03", out.titleBackdrop);
        checkInt("with no warning", 0, report.warnings);
        check(!report.messages.empty() && report.messages[0].find("version 7") != std::string::npos,
              "and the report says which version it migrated from");
        // The new key survives a save and a reload.
        out.titleBackdrop = "stage03";
        settings::UserSettings back;
        check(parses(settings::serialize(out), back, error),
              "the title backdrop round-trips: " + error);
        checkStr("the stage comes back exactly", "stage03", back.titleBackdrop);
        check(back == out, "and nothing else moves");
    }

    // Issue #100 took the schema to v9 with [update]. A v8 file must keep every value and
    // mean "check on, nothing skipped", which is what a v8 build did.
    std::printf("\n-- issue #100: a v8 file keeps everything and checks for updates\n");
    {
        settings::UserSettings out;
        settings::LoadReport report;
        std::string error;
        check(settings::parse("version = 8\n[render]\ntoon = true\n[title]\nbackdrop = stage13\n"
                              "[audio]\nmaster = 71\n",
                              out, error, report),
              "a v8 document loads: " + error);
        check(out.toonRendering, "the toon toggle is kept");
        checkStr("the title backdrop is kept", "stage13", out.titleBackdrop);
        checkInt("the rest of the file applied", 71, out.volumes.master);
        check(out.updateCheck, "update checks default to on");
        check(out.updateSkipVersion.empty(), "nothing is skipped");
        checkInt("with no warning", 0, report.warnings);
        check(!report.messages.empty() && report.messages[0].find("version 8") != std::string::npos,
              "and the report says which version it migrated from");
        out.updateCheck = false;
        out.updateSkipVersion = "1.2.3";
        settings::UserSettings back;
        check(parses(settings::serialize(out), back, error),
              "the update settings round-trip: " + error);
        check(!back.updateCheck, "check = off comes back");
        checkStr("the skipped version comes back", "1.2.3", back.updateSkipVersion);
        check(back == out, "and nothing else moves");
        check(settings::serialize(out).find("check = off") != std::string::npos,
              "serialize writes the row's value");
        settings::UserSettings bad;
        settings::LoadReport badReport;
        check(settings::parse(currentVersionLine() + "[game]\ninstall_dir =\n"
                              "[update]\nskip_version = 1.2\n", bad, error,
                              badReport),
              "a malformed skip_version is a value error, not a rejected file: " + error);
        check(bad.updateSkipVersion.empty(), "and nothing is skipped");
        checkInt("with one warning", 1, badReport.warnings);
    }

    // v10 added [render] post, the screen-filter row. A v9 file keeps everything and shows
    // no filter, which is what a v9 build drew.
    std::printf("\n-- v10: a v9 file keeps everything and the screen filter is off\n");
    {
        settings::UserSettings out;
        settings::LoadReport report;
        std::string error;
        check(settings::parse("version = 9\n[render]\ntoon = true\n[update]\ncheck = off\n",
                              out, error, report),
              "a v9 document loads: " + error);
        check(out.toonRendering && !out.updateCheck, "its values are kept");
        checkStr("the filter defaults to off", "off", out.postEffect);
        checkInt("with no warning", 0, report.warnings);
        check(!report.messages.empty() && report.messages[0].find("version 9") != std::string::npos,
              "and the report says which version it migrated from");
        for (const char* name : {"on", "soft", "crisp", "off"}) {
            out.postEffect = name;
            settings::UserSettings back;
            check(parses(settings::serialize(out), back, error),
                  std::string("post = ") + name + " round-trips: " + error);
            checkStr("the filter comes back", name, back.postEffect);
            check(back == out, "and nothing else moves");
        }
        settings::UserSettings bad;
        settings::LoadReport badReport;
        check(settings::parse(currentVersionLine() + "[game]\ninstall_dir =\n"
                              "[render]\npost = sepia\n", bad, error, badReport),
              "an unknown filter is a value error, not a rejected file: " + error);
        checkStr("and the filter stays off", "off", bad.postEffect);
        checkInt("with one warning", 1, badReport.warnings);
    }

    // v11 added [display] vsync and frame_limit. A v10 file runs as v10 did.
    std::printf("\n-- v11: a v10 file keeps everything, with vsync on and no frame limit\n");
    {
        settings::UserSettings out;
        settings::LoadReport report;
        std::string error;
        check(settings::parse("version = 10\n[display]\nfullscreen = true\n[render]\npost = soft\n",
                              out, error, report),
              "a v10 document loads: " + error);
        check(out.fullscreen && out.postEffect == "soft", "its values are kept");
        check(out.vsync, "vsync defaults to on");
        check(out.discordStatus, "the Discord status defaults to on");
        checkInt("no frame limit", 0, out.frameLimit);
        checkInt("with no warning", 0, report.warnings);
        out.vsync = false;
        out.discordStatus = false;
        for (const int limit : {settings::kMinFrameLimit, 97, settings::kMaxFrameLimit, 0}) {
            out.frameLimit = limit;
            settings::UserSettings back;
            check(parses(settings::serialize(out), back, error), "the frame limit round-trips: " + error);
            check(back == out && !back.vsync, "and nothing else moves");
        }
        for (const char* value : {"5", "0", "-60", "5000", "fast"}) {
            settings::UserSettings bad;
            settings::LoadReport badReport;
            check(settings::parse(currentVersionLine() + "[game]\ninstall_dir =\n[display]\nframe_limit = " +
                                  value + "\n", bad, error, badReport),
                  "a bad frame limit is a value error, not a rejected file: " + error);
            checkInt("and there is no limit", 0, bad.frameLimit);
            checkInt("with one warning", 1, badReport.warnings);
        }
    }

    std::printf("\n-- issue #36: a v3 file keeps every value and gains the game folder key\n");
    {
        // A v3 document as v3 wrote it — including the toon toggle ON, which is the value a
        // careless migration would reset. Its 12-entry rows are the current width.
        std::string keyboard, pad;
        for (int a = 0; a < fnd::input::ActionCount; ++a) {
            keyboard += (a ? "," : "") + std::to_string(40 + a);
            pad += (a ? "," : "") + std::to_string(a % 20);
        }
        const std::string v3 =
            "version = 3\n"
            "[display]\n"
            "fullscreen = true\n"
            "resolution = 1920x1080\n"
            "[render]\n"
            "toon = true\n"
            "[audio]\n"
            "master = 11\n"
            "music = 22\n"
            "voice = 33\n"
            "sfx = 44\n"
            "[bindings]\n"
            "keyboard = " + keyboard + "\n"
            "pad3 = " + pad + "\n"
            "[controllers]\n"
            "pad3_guid = 030000005e0400008e02000000007801\n";
        settings::UserSettings migrated;
        settings::LoadReport report;
        std::string error;
        check(settings::parse(v3, migrated, error, report), "a v3 document loads: " + error);
        // Nothing is dropped by v3 -> v4 (the folder key did not exist), so this migration
        // is context, not a warning — the same rule #21's v2 migration follows.
        checkInt("a v3 migration drops nothing, so it reports no warning", 0, report.warnings);
        check(!report.messages.empty() &&
                  report.messages[0].find("version 3") != std::string::npos,
              "and says which version it migrated from");
        check(migrated.toonRendering, "the v3 toggle is kept, not reset by the migration");
        check(migrated.fullscreen && migrated.resolution == settings::DisplaySize{1920, 1080},
              "the display half is kept");
        checkInt("master volume kept", 11, migrated.volumes.master);
        checkInt("music volume kept", 22, migrated.volumes.music);
        checkInt("voice volume kept", 33, migrated.volumes.voice);
        checkInt("sfx volume kept", 44, migrated.volumes.sfx);
        checkInt("keyboard row kept, first action", 40, migrated.keyboard[fnd::input::Up]);
        checkInt("keyboard row kept, last action", 51, migrated.keyboard[fnd::input::Pause]);
        checkInt("pad row kept on its own player", 5 % 20, migrated.gamepad[2][fnd::input::Guard]);
        checkStr("controller identity kept", "030000005e0400008e02000000007801",
                 migrated.padGuid[2]);
        check(migrated.installDir.empty(),
              "and the new game-folder key takes its default (nothing remembered)");
        settings::UserSettings reloaded;
        check(parses(settings::serialize(migrated), reloaded, error),
              "the migrated document parses back: " + error);
        check(reloaded == migrated, "every value survives the migration");
    }

    std::printf("\n-- issue #36: what a stored game folder may be\n");
    {
        settings::LoadReport report;
        settings::UserSettings out;
        std::string error;
        // Empty is the documented "no folder remembered" spelling serialize() writes, so a
        // document with it is current, not a warning.
        check(settings::parse("version = 4\n[game]\ninstall_dir = \n[audio]\nmaster = 55\n",
                              out, error, report),
              "an empty install_dir is the unchosen state: " + error);
        check(out.installDir.empty(), "no folder is remembered");
        checkInt("and it is not a warning", 0, report.warnings);
        checkInt("the rest of the file applied", 55, out.volumes.master);
        // An absolute folder is the one thing that is remembered.
        check(settings::parse("version = 4\n[game]\ninstall_dir = /home/u/Games/Higurashi-Daybreak\n",
                              out, error, report),
              "an absolute folder loads: " + error);
        checkStr("the absolute folder is remembered", "/home/u/Games/Higurashi-Daybreak",
                 out.installDir);
        checkInt("with no warning", 0, report.warnings);
        // A relative one is a value error for THIS key: the folder is not remembered, the
        // rest of the file still applies, and the message says why (precedence falls back
        // rather than failing the launch).
        check(settings::parse("version = 4\n[game]\ninstall_dir = Higurashi-Daybreak\n"
                              "[audio]\nmaster = 66\n", out, error, report),
              "a relative folder does not reject the file: " + error);
        check(out.installDir.empty(), "a relative folder is not remembered");
        checkInt("it is one warning", 1, report.warnings);
        check(!report.messages.empty() &&
                  report.messages[0].find("absolute") != std::string::npos,
              "and the reason names what was wrong");
        checkInt("the rest of the file still applied", 66, out.volumes.master);
        // A folder that does not fit one line is refused for the same reason: the file has
        // to stay readable (the 480-byte budget leaves room for the key inside kMaxLine).
        check(settings::parse("version = 4\n[game]\ninstall_dir = /" + std::string(490, 'x') + "\n",
                              out, error, report),
              "an over-long folder does not reject the file: " + error);
        check(out.installDir.empty(), "an over-long folder is not remembered");
        checkInt("it is one warning too", 1, report.warnings);
        // A CURRENT document without the key at all is a hand-edit or a lossy writer: the
        // one thing it costs (the remembered folder) is worth a warning.
        check(settings::parse(currentVersionLine() + "[display]\nfullscreen = true\n", out,
                              error, report),
              "a current document without the key still loads: " + error);
        check(out.installDir.empty(), "nothing is remembered");
        checkInt("and that is reported", 1, report.warnings);
        // main.cpp's gate and the parser must agree, or a folder a run remembers could
        // never be read back. The gate itself (storableInstallDir) is private to that
        // agreement, so it is pinned through what it produces: a value the writer accepts
        // is a value the reader keeps, and one it refuses is written as the empty
        // (unchosen) spelling rather than as a line the reader would reject.
        settings::UserSettings pathological;
        pathological.installDir = "/" + std::string(600, 'x');
        settings::UserSettings back;
        check(parses(settings::serialize(pathological), back, error),
              "a document holding an over-long folder still parses: " + error);
        check(back.installDir.empty(), "it is written as no folder, not as a broken line");
        check(back == settings::UserSettings{}, "and every other value is the default");
        settings::UserSettings keptFolder;
        keptFolder.installDir = "/home/u/Games/Higurashi-Daybreak";
        settings::UserSettings keptBack;
        check(parses(settings::serialize(keptFolder), keptBack, error),
              "a storable folder round-trips: " + error);
        checkStr("the folder comes back exactly", "/home/u/Games/Higurashi-Daybreak",
                 keptBack.installDir);
    }

    std::printf("\n-- tolerant syntax: whitespace, comments, CRLF, desktop\n");
    {
        settings::UserSettings out;
        std::string error;
        const std::string text =
            "# a hand-edited file\r\n"
            "; another comment style\r\n"
            "version=1\r\n"
            "\r\n"
            "  [display]  \r\n"
            "  resolution = desktop  \r\n"
            "  fullscreen=on\r\n"
            "[audio]\r\n"
            "master=0\r\n"
            "[bindings]\r\n"
            "keyboard = -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1\r\n"
            "[controllers]\r\n"
            "pad4_guid = \r\n";
        check(parses(text, out, error), "a tolerant but valid file parses: " + error);
        check(out.fullscreen, "fullscreen = on");
        check(out.resolution == settings::DisplaySize{0, 0}, "resolution = desktop");
        checkInt("master = 0 (muted, not defaulted)", 0, out.volumes.master);
        checkInt("every action unbound", -1, out.keyboard[fnd::input::Up]);
        check(out.padGuid[3].empty(), "an empty GUID is no identity");
    }

    std::printf("\n-- paths: the XDG rule, including hostile values\n");
    {
        checkStr("absolute XDG wins", "/tmp/xdg/daybreak-decomp",
                 settings::configDirectory("/tmp/xdg", "/home/u"));
        checkStr("empty XDG falls back to HOME", "/home/u/.config/daybreak-decomp",
                 settings::configDirectory("", "/home/u"));
        checkStr("a RELATIVE XDG is invalid (spec) and falls back", "/home/u/.config/daybreak-decomp",
                 settings::configDirectory("relative/dir", "/home/u"));
        checkStr("no HOME either: no directory", "", settings::configDirectory(nullptr, nullptr));
        checkStr("the file inside it", "/tmp/xdg/daybreak-decomp/settings.conf",
                 settings::configFilePath("/tmp/xdg", "/home/u"));
        // A path with spaces is just a path: nothing here splits on whitespace.
        const fs::path spaced = scratch("space dir") / "nested dir";
        const std::string path = (spaced / "settings.conf").string();
        settings::UserSettings document;
        document.volumes.music = 33;
        std::string error;
        check(settings::save(path, document, error), "save into a path with spaces: " + error);
        settings::UserSettings loaded;
        settings::LoadReport report;
        check(settings::load(path, loaded, report), "load it back");
        checkInt("the value survived the spaced path", 33, loaded.volumes.music);
    }

    std::printf("\n-- atomic write: temp file, rename, no leftovers, no clobber on failure\n");
    {
        const fs::path dir = scratch("atomic");
        const std::string path = (dir / "settings.conf").string();
        settings::UserSettings first;
        first.volumes.master = 10;
        std::string error;
        check(settings::save(path, first, error), "first save: " + error);
        check(fs::exists(path), "the target exists");
        check(!fs::exists(path + ".tmp"), "no temp file is left behind");
        settings::UserSettings loaded;
        settings::LoadReport report;
        check(settings::load(path, loaded, report), "the written file loads");
        checkInt("content of the first save", 10, loaded.volumes.master);
        // A stale temp file from a crashed writer is replaced, not appended to.
        writeFile(path + ".tmp", "garbage that must not survive");
        settings::UserSettings second;
        second.volumes.master = 20;
        check(settings::save(path, second, error), "second save over a stale temp: " + error);
        check(!fs::exists(path + ".tmp"), "the stale temp file is gone");
        checkInt("content of the second save", 20, [&] {
            settings::UserSettings again;
            settings::LoadReport againReport;
            settings::load(path, again, againReport);
            return again.volumes.master;
        }());
        // Unwritable destination: the parent is a regular file, so the temp file cannot be
        // created. The previous content must survive untouched.
        const fs::path blockedParent = dir / "not-a-directory";
        writeFile(blockedParent, "x");
        const std::string blocked = (blockedParent / "settings.conf").string();
        settings::UserSettings third;
        third.volumes.master = 30;
        check(!settings::save(blocked, third, error), "an unwritable directory fails");
        check(!error.empty(), "and says why: " + error);
        settings::UserSettings stillThere;
        settings::LoadReport stillReport;
        check(settings::load(path, stillThere, stillReport), "the earlier file is still loadable");
        checkInt("and unchanged", 20, stillThere.volumes.master);
#if !defined(_WIN32)
        // A read-only directory is the same failure through the permission bit. Root
        // bypasses DAC, so this branch only runs unprivileged.
        if (::geteuid() != 0) {
            const fs::path readOnly = scratch("readonly");
            fs::permissions(readOnly, fs::perms::owner_read | fs::perms::owner_exec);
            check(!settings::save((readOnly / "settings.conf").string(), third, error),
                  "a read-only directory fails");
        }
#endif
        // The file is private (0600): it can carry a controller identity.
        std::error_code ec;
        const fs::perms perms = fs::status(path, ec).permissions();
        check((perms & fs::perms::group_all) == fs::perms::none &&
                  (perms & fs::perms::others_all) == fs::perms::none,
              "the config file is owner-only");
        // No config directory at all: load reports first launch, save refuses.
        settings::UserSettings none;
        settings::LoadReport noneReport;
        check(!settings::load("", none, noneReport), "an empty path is a first launch");
        check(!noneReport.existed, "and reports no file");
        check(!settings::save("", none, error), "an empty path cannot be written");
    }

    std::printf("\n-- resolution fallback: a changed display keeps a safe mode\n");
    {
        const std::vector<settings::DisplaySize> available = {{0, 0}, {800, 600}, {1920, 1080}};
        checkInt("stored size found", 2, settings::chooseResolutionIndex(available, {1920, 1080}));
        checkInt("desktop stays desktop", 0, settings::chooseResolutionIndex(available, {0, 0}));
        checkInt("a size this display does not offer falls back to desktop", 0,
                 settings::chooseResolutionIndex(available, {1280, 720}));
        checkInt("negative sizes fall back", 0, settings::chooseResolutionIndex(available, {-8, -8}));
        checkInt("an empty list still yields index 0", 0,
                 settings::chooseResolutionIndex({}, {1920, 1080}));
    }

    std::printf("\n-- player slots: the first press is player 1, a pad that left keeps its slot\n");
    {
        using fnd::input::slotForNewDevice;
        std::array<std::string, 4> reserved{};
        std::array<bool, 4> occupied{};
        checkInt("the first device to press is player 1", 0,
                 slotForNewDevice(reserved, occupied, "padA"));
        checkInt("the keyboard is player 1 too when it presses first", 0,
                 slotForNewDevice(reserved, occupied, ""));
        occupied[0] = true;
        checkInt("the next device takes the lowest free slot", 1,
                 slotForNewDevice(reserved, occupied, ""));
        // Pad A held player 2 and left: player 2 waits for it.
        reserved[1] = "padA";
        checkInt("another device skips the reserved slot", 2,
                 slotForNewDevice(reserved, occupied, "padB"));
        checkInt("the keyboard skips it as well", 2, slotForNewDevice(reserved, occupied, ""));
        checkInt("the pad that left gets its slot back", 1,
                 slotForNewDevice(reserved, occupied, "padA"));
        occupied = {true, false, true, true};
        checkInt("a reserved slot is used when it is the only free one", 1,
                 slotForNewDevice(reserved, occupied, "padC"));
        occupied[1] = true;
        checkInt("all slots taken", -1, slotForNewDevice(reserved, occupied, "padD"));
    }

    std::printf("\nchecks: %d, failures: %d\n", g_checks, g_failures);
    if (g_failures == 0) std::printf("USER_SETTINGS: ok\n");
    return g_failures == 0 ? 0 : 1;
}
