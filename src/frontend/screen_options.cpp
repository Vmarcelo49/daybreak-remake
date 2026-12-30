#include "frontend/screen_options.h"
#include "frontend/frontend_settings.h"
#include "frontend/menu_panel.h"
#include "frontend/title_backdrop.h"
#include "input/input_backend.h"
#include "assets/asset_source.h"
#include "assets/cnv.h"
#include "ui/caption.h"
#include "ui/sheet_locale.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <string>
#include <vector>
#include <SDL3/SDL.h>
namespace ui {
namespace {
// A screen of our own over the original's backgrounds, not a port of FUN_00403470/FUN_00404a50: the
// baked labels mixed faces with the runtime captions. Every word here is one face.
constexpr int kKeyConfigBackRow = fnd::input::ActionCount;

enum class OptionRow { Tab, Toon, Shadow, Post, Fullscreen, Resolution, Vsync, FrameLimit, Language, TitleBackdrop, Updates, Discord, Master, Music, Voice, Sfx, Back, Count };
constexpr int kOptionRowCount = (int)OptionRow::Count;
// The first row picks the tab, and the rows under it are that tab's, with BACK last.
struct OptionTab {
    Words name;
    std::vector<OptionRow> rows;
};
const std::vector<OptionTab> kOptionTabs = {
    {{"映像", "GRAPHICS"}, {OptionRow::Toon, OptionRow::Shadow, OptionRow::Post}},
    {{"画面", "DISPLAY"}, {OptionRow::Fullscreen, OptionRow::Resolution, OptionRow::Vsync, OptionRow::FrameLimit}},
    {{"音量", "SOUND"}, {OptionRow::Master, OptionRow::Music, OptionRow::Voice, OptionRow::Sfx}},
    {{"一般", "GENERAL"}, {OptionRow::Language, OptionRow::TitleBackdrop, OptionRow::Updates, OptionRow::Discord}},
};
constexpr float kTabY = 118.f, kFirstOptionY = 172.f, kOptionPitch = 44.f, kOptionBackY = 368.f;
// The screen-filter row's choices, in cycle order: the render::postPreset names and labels.
constexpr const char* kPostEffects[] = {"off", "on", "soft", "crisp"};
constexpr Words kPostEffectNames[] = {{"無効", "OFF"}, {"アニメ調", "ANIME"}, {"ソフト", "SOFT"}, {"くっきり", "CRISP"}};
constexpr int kPostEffectCount = (int)(sizeof kPostEffects / sizeof kPostEffects[0]);
static_assert(sizeof kPostEffectNames / sizeof kPostEffectNames[0] == kPostEffectCount);
int postEffectIndex(const std::string& name) {
    for (int i = 0; i < kPostEffectCount; ++i)
        if (name == kPostEffects[i]) return i;
    return 0;
}
// The frame-limit row's choices; 0 is no limit. A file may hold any other rate, and the row steps
// from it to the nearest choice.
constexpr int kFrameLimits[] = {0, 60, 75, 90, 100, 120, 144, 165, 180, 240, 360};
constexpr int kFrameLimitCount = (int)(sizeof kFrameLimits / sizeof kFrameLimits[0]);
int cycleFrameLimit(int current, int direction) {
    const int* end = kFrameLimits + kFrameLimitCount;
    const int* at = std::lower_bound(kFrameLimits, end, current);
    int index = (int)(at - kFrameLimits);
    const bool listed = at != end && *at == current;
    if (direction < 0) --index;
    else if (listed) ++index;
    return kFrameLimits[(index + kFrameLimitCount) % kFrameLimitCount];
}
constexpr Words kOptionNames[kOptionRowCount] = {
    {"項目", "TAB"}, {"トゥーンレンダリング", "TOON SHADING"}, {"影の表示", "SHADOWS"}, {"画面フィルター", "SCREEN FILTER"}, {"画面モード", "SCREEN MODE"}, {"解像度", "RESOLUTION"}, {"垂直同期", "VSYNC"}, {"フレームレート上限", "FPS LIMIT"}, {"言語", "LANGUAGE"},
    {"タイトル背景", "TITLE BACKGROUND"}, {"アップデート", "UPDATES"}, {"DISCORD 表示", "DISCORD STATUS"},
    {"全体の音量", "MASTER"}, {"音楽の音量", "MUSIC"}, {"音声の音量", "VOICE"}, {"効果音の音量", "EFFECTS"}, {"終了", "BACK"},
};
constexpr Words kOptionHelp[kOptionRowCount] = {
    {"←→ で設定の種類を切り替えます", "Left and right change the tab."},
    {"←→ でトゥーンレンダリングを切り替えます", "Left and right switch the cartoon outlines and shading."},
    {"←→ で影の表示を切り替えます", "Left and right switch the character shadows."},
    {"←→ で画面フィルターを切り替えます", "Left and right pick a filter: background blur, outlines, glow and colour."},
    {"←→ で画面モードを切り替えます", "Left and right switch the window and fullscreen."},
    {"←→ で解像度を変更します", "Left and right change the resolution."},
    {"←→ で垂直同期を切り替えます", "Left and right switch vsync. Off responds faster, but the picture can tear."},
    {"←→ で描画フレームレートの上限を変更します", "Left and right set the most frames drawn per second. Game speed never changes."},
    {"←→ で言語を切り替えます", "Left and right change the language of the menus and the HUD."},
    {"←→ でタイトル画面の背景を切り替えます", "Left and right switch the title background between the original art and a live stage."},
    {"←→ で起動時のアップデート確認を切り替えます", "Left and right switch the update check at launch."},
    {"←→ で DISCORD への表示を切り替えます", "Left and right switch showing what you play on your Discord profile."},
    {"←→ で全体の音量を調整します", "Left and right set the overall volume."},
    {"←→ で音楽の音量を調整します", "Left and right set the music volume."},
    {"←→ で音声の音量を調整します", "Left and right set the voice volume."},
    {"←→ で効果音の音量を調整します", "Left and right set the effects volume."},
    {"設定を終了します", "Return to the title."},
};
constexpr Words kBindingNames[fnd::input::ActionCount] = {
    {"上", "UP"}, {"下", "DOWN"}, {"左", "LEFT"}, {"右", "RIGHT"}, {"ジャンプ／決定", "JUMP / OK"}, {"格闘／キャンセル", "MELEE / CANCEL"},
    {"射撃", "SHOOT"}, {"ロック切り替え", "LOCK SWITCH"}, {"特殊", "SPECIAL"}, {"ガード", "GUARD"}, {"作戦", "TACTICS"}, {"ポーズ", "PAUSE"},
};

class ConfigScreen : public PanelScreen {
public:
    ConfigScreen(SpriteRenderer& batch, bool keys, std::string& error) : keys_(keys) {
        // Player 1 on a pad opens on their own pad column, not the keys.
        const auto& padType = frontendSettings().padTypeForSlot;
        if (keys && padType && padType(0) >= 0) column_ = 1;
        const bool ok = keys ? uploadBackground(batch, "data/keyconfig/0000", {{240, 8, 320, 56}, {120, 92, 560, 420}}, background_, error)
                             : uploadBackground(batch, "data/config/0001", {{240, 8, 320, 56}, {340, 250, 270, 140}}, background_, error);
        if (ok && loadFace(batch, error)) prepareWords(batch);
    }
    ~ConfigScreen() override { if (keys_) cancelBindingCapture(); }
    bool loaded() const { return face_.atlasTexture() >= 0; }
    int takeSound() override { const int cue=sound_; sound_=-1; return cue; }
    const char* name() const override { return keys_ ? "keyconfig" : "options"; }
    ScreenId update(const ScreenInput& in) override {
        const auto stay = keys_ ? ScreenId::KeyConfig : ScreenId::Options;
        if(in.cancel) sound_=1;
        else if(in.confirm) sound_=0;
        else if(in.up||in.down||in.left||in.right) sound_=2;
        if (keys_ && bindingCaptureActive()) { if (in.cancel) cancelBindingCapture(); return stay; }
        if (in.cancel) return ScreenId::Title;
        const int rows = keys_ ? kKeyConfigBackRow + 1 : (int)kOptionTabs[tab_].rows.size() + 2;
        if (in.up) row_ = (row_ + rows - 1) % rows;
        else if (in.down) row_ = (row_ + 1) % rows;
        if (in.confirm && row_ == rows - 1) return ScreenId::Title;
        auto& settings = frontendSettings();
        if (keys_) {
            if (in.left) column_ = (column_ + kBindingColumns - 1) % kBindingColumns;
            if (in.right) column_ = (column_ + 1) % kBindingColumns;
            if (in.confirm) armBindingCapture(column_,kBindingRowActions[row_]);
        } else if (in.left || in.right || in.confirm) {
            switch (optionAt(row_)) {
            case OptionRow::Tab: {
                const int tabs = (int)kOptionTabs.size();
                tab_ = (tab_ + (in.left ? tabs - 1 : 1)) % tabs;
                break;
            }
            case OptionRow::Toon:
                // The renderer's appearance follows frontendSettings() every frame, so the change
                // is in the next drawn frame, and nothing re-uploads.
                settings.toonRendering = !settings.toonRendering;
                break;
            case OptionRow::Shadow:
                settings.shadowRendering = !settings.shadowRendering;
                break;
            case OptionRow::Post:
                // Live like the toon row: the renderer's appearance follows it next frame.
                settings.postEffect = kPostEffects[(postEffectIndex(settings.postEffect) +
                                                    (in.left ? kPostEffectCount - 1 : 1)) %
                                                   kPostEffectCount];
                break;
            case OptionRow::Fullscreen:
                settings.fullscreen = !settings.fullscreen;
                if (settings.applyFullscreen) settings.applyFullscreen(settings.fullscreen);
                break;
            case OptionRow::Resolution:
                if (settings.resolutionAvailable) settings.cycleResolution(in.left ? -1 : 1);
                break;
            case OptionRow::Vsync:
                settings.vsync = !settings.vsync;
                break;
            case OptionRow::FrameLimit:
                settings.frameLimit = cycleFrameLimit(settings.frameLimit, in.left ? -1 : 1);
                break;
            case OptionRow::Language: {
                // The two languages this build ships. A failed load keeps the current one.
                const std::string next = sheetLanguage().empty() ? "en" : "";
                std::string failure;
                if (setSheetLanguage(next, failure)) settings.language = next.empty() ? "ja" : next;
                else std::fprintf(stderr, "[options] %s\n", failure.c_str());
                break;
            }
            case OptionRow::TitleBackdrop:
                // One step per press, like the resolution row: the title is constructed
                // again the next time it is entered, and that is where the new stage loads.
                if (in.left || in.right)
                    settings.titleBackdrop = cycleTitleBackdrop(settings.titleBackdrop, in.right ? 1 : -1);
                break;
            case OptionRow::Updates:
                // The title reads this when it builds the check, and a running check
                // notices the change and stops (main.cpp).
                settings.updateCheck = !settings.updateCheck;
                break;
            case OptionRow::Discord:
                settings.discordStatus = !settings.discordStatus;
                break;
            case OptionRow::Master:
            case OptionRow::Music:
            case OptionRow::Voice:
            case OptionRow::Sfx: {
                // Volumes act on left/right only.
                if (!in.left && !in.right) break;
                int* sliders[] = {&settings.volumes.master,&settings.volumes.music,&settings.volumes.voice,&settings.volumes.sfx};
                int& volume = *sliders[(int)optionAt(row_) - (int)OptionRow::Master];
                volume = std::clamp(volume + (in.right ? 5 : -5),0,100);
                if (settings.applyVolumes) settings.applyVolumes(settings.volumes);
                break;
            }
            default: break;
            }
        }
        return stay;
    }
    void draw(SpriteRenderer& batch) const override {
        batch.pushSprite(background_,{0,0,800,600},0,0,0,0);
        if (keys_) drawKeyConfig(batch);
        else drawOptions(batch);
    }
private:
    // A glyph seen for the first time can grow the font atlas, and the text already queued in that
    // frame then points at the wrong place. So every word is laid out before the first draw, in
    // Japanese too: the language row switches with the screen open.
    void prepareWords(SpriteRenderer& batch) {
        std::vector<std::string> lines{
            "環境設定有効無効フルスクリーンウィンドウブラウザに合わせる固定なし日本語"
            "操作設定キー終了キーまたはパッドのボタンを押してください／で中止決定で変更←→で列を選択"};
        for (const Words& words : kPostEffectNames) lines.push_back(words.ja);
        for (const OptionTab& tab : kOptionTabs) lines.push_back(tab.name.ja);
        for (const Words& words : kOptionNames) lines.push_back(words.ja);
        for (const Words& words : kOptionHelp) lines.push_back(words.ja);
        for (const Words& words : kBindingNames) lines.push_back(words.ja);
        for (const TitleBackdropChoice& backdrop : kTitleBackdrops) lines.push_back(backdrop.nameJa);
        std::string failure;
        if (!face_.prepare(batch, lines, failure)) std::fprintf(stderr, "[options] %s\n", failure.c_str());
    }
    void slider(SpriteRenderer& batch, int value, float y, bool selected) const {
        constexpr float kLeft = 410.f, kWidth = 200.f;
        batch.pushSolid({kLeft, y + 8.f, kWidth, 8.f}, kTrack);
        batch.pushSolid({kLeft, y + 8.f, kWidth * value / 100.f, 8.f}, selected ? kGold : kPale);
        char percent[16];
        std::snprintf(percent, sizeof percent, "%d%%", value);
        label(batch, percent, kLeft + kWidth + 16.f, y, 20.f, selected ? kWhite : kPale);
    }
    OptionRow optionAt(int row) const {
        const auto& rows = kOptionTabs[tab_].rows;
        if (row == 0) return OptionRow::Tab;
        return row <= (int)rows.size() ? rows[row - 1] : OptionRow::Back;
    }
    static std::string resolutionText() {
        const auto& settings = frontendSettings();
        if (!settings.resolutionAvailable) {
#if defined(__EMSCRIPTEN__)
            return say({"ブラウザに合わせる", "BROWSER SIZE"});
#else
            return say({"固定", "FIXED"});
#endif
        }
        const auto size = settings.resolutionIndex == 0 ? settings.displayResolution
                                                        : settings.resolutions[settings.resolutionIndex];
        return std::to_string(size.width) + " x " + std::to_string(size.height);
    }
    static std::string optionValue(OptionRow row) {
        const auto& settings = frontendSettings();
        const auto toggle = [](bool on) { return say(on ? Words{"有効", "ON"} : Words{"無効", "OFF"}); };
        switch (row) {
        case OptionRow::Toon: return toggle(settings.toonRendering);
        case OptionRow::Shadow: return toggle(settings.shadowRendering);
        case OptionRow::Post: return say(kPostEffectNames[postEffectIndex(settings.postEffect)]);
        case OptionRow::Fullscreen:
            return say(settings.fullscreen ? Words{"フルスクリーン", "FULLSCREEN"} : Words{"ウィンドウ", "WINDOW"});
        case OptionRow::Resolution: return resolutionText();
#if defined(__EMSCRIPTEN__)
        // The browser paces the page, whatever these two say.
        case OptionRow::Vsync:
        case OptionRow::FrameLimit: return say({"ブラウザに合わせる", "BROWSER"});
#else
        case OptionRow::Vsync: return toggle(settings.vsync);
        case OptionRow::FrameLimit:
            return settings.frameLimit ? std::to_string(settings.frameLimit) + " FPS" : say({"なし", "NONE"});
#endif
        case OptionRow::Language: return sheetLanguage().empty() ? "日本語" : "ENGLISH";
        case OptionRow::TitleBackdrop: return titleBackdropLabel(settings.titleBackdrop);
        case OptionRow::Updates: return toggle(settings.updateCheck);
        case OptionRow::Discord: return toggle(settings.discordStatus);
        default: return {};
        }
    }
    void drawTabs(SpriteRenderer& batch, bool selected) const {
        const float width = 568.f / (float)kOptionTabs.size();
        for (int i = 0; i < (int)kOptionTabs.size(); ++i) {
            const float x = 116.f + width * i;
            const bool open = i == tab_;
            if (open) batch.pushSolid({x, kTabY - 5.f, width, 31}, selected ? kHighlight : kTrack);
            centred(batch, say(kOptionTabs[i].name), x + width / 2.f, kTabY, 18.f, open ? (selected ? kWhite : kGold) : kPale);
        }
        batch.pushSolid({130, kTabY + 32.f, 540, 1}, kTrack);
    }
    void drawOptions(SpriteRenderer& batch) const {
        const auto& volumes = frontendSettings().volumes;
        const int levels[] = {volumes.master, volumes.music, volumes.voice, volumes.sfx};
        frame(batch, {"環境設定", "OPTIONS"}, 40, 412);
        drawTabs(batch, row_ == 0);
        const int back = (int)kOptionTabs[tab_].rows.size() + 1;
        for (int i = 1; i <= back; ++i) {
            const OptionRow row = optionAt(i);
            const float y = i == back ? kOptionBackY : kFirstOptionY + kOptionPitch * (i - 1);
            const bool selected = i == row_;
            if (selected) batch.pushSolid({116, y - 5.f, 568, 31}, kHighlight);
            const char* name = say(kOptionNames[(int)row]);
            if (i == back) {
                centred(batch, name, 400, y, 20.f, selected ? kWhite : kPale);
                continue;
            }
            label(batch, name, 134, y, 20.f, selected ? kWhite : kPale);
            if (row >= OptionRow::Master && row <= OptionRow::Sfx)
                slider(batch, levels[(int)row - (int)OptionRow::Master], y, selected);
            else
                choice(batch, optionValue(row).c_str(), y, selected);
        }
        help(batch, say(kOptionHelp[(int)optionAt(row_)]));
    }
    void drawKeyConfig(SpriteRenderer& batch) const {
        const auto& settings = frontendSettings();
        frame(batch, {"操作設定", "CONTROLS"}, 14, 542);
        // The keyboard is one device with one set of keys, wherever it sits; the pad
        // bindings belong to the player slot (input/input_backend.h).
        constexpr float kFirstRow = 104.f, kPitch = 31.f, kColumn = 320.f, kColumnWidth = 72.f;
        const char* const headings[kBindingColumns] = {say({"キー", "KEYS"}), "1P", "2P", "3P", "4P"};
        int padTypes[4];
        for (int p = 0; p < 4; ++p) padTypes[p] = settings.padTypeForSlot ? settings.padTypeForSlot(p) : -1;
        for (int c = 0; c < kBindingColumns; ++c)
            centred(batch, headings[c], kColumn + kColumnWidth * (c + 0.5f), 78, 18.f, column_ == c ? kGold : kPale);
        for (int a = 0; a < fnd::input::ActionCount; ++a) {
            const float y = kFirstRow + a * kPitch;
            const bool selected = a == row_;
            if (selected) {
                batch.pushSolid({116, y - 4.f, 568, 28}, {1.f, 1.f, 1.f, 0.08f});
                batch.pushSolid({kColumn + column_ * kColumnWidth, y - 4.f, kColumnWidth, 28}, kHighlight);
            }
            label(batch, say(kBindingNames[a]), 134, y, 17.f, selected ? kWhite : kPale);
            for (int c = 0; c < kBindingColumns; ++c) {
                const int action = kBindingRowActions[a];
                const std::string name = c == 0 ? keyName(settings.keyboard[action])
                                                : fnd::input::padInputLabel(settings.gamepad[c - 1][action], padTypes[c - 1]);
                centred(batch, name.c_str(), kColumn + kColumnWidth * (c + 0.5f), y + 2.f, 13.f,
                        selected && c == column_ ? kWhite : kPale);
            }
        }
        const float backY = kFirstRow + fnd::input::ActionCount * kPitch + 2.f;
        const bool backSelected = row_ == kKeyConfigBackRow;
        if (backSelected) batch.pushSolid({116, backY - 4.f, 568, 28}, kHighlight);
        centred(batch, say({"終了", "BACK"}), 400, backY, 17.f, backSelected ? kWhite : kPale);
        help(batch, bindingCaptureActive() ? say({"キーまたはパッドのボタンを押してください ／ ESC で中止", "Press a key, pad button or trigger. Esc cancels."})
                                           : say({"決定で変更 ／ ←→ で列を選択", "Confirm to rebind. Left and right pick the column."}));
    }
    static std::string keyName(int code) {
        if (code < 0) return "--";
        const char* name = SDL_GetScancodeName(static_cast<SDL_Scancode>(code));
        return name && *name ? name : "#" + std::to_string(code);
    }
    bool keys_; int sound_=-1; int row_=0,column_=0,tab_=0;
};
std::unique_ptr<Screen> create(SpriteRenderer& b,bool keys,std::string& error) {
    auto result=std::make_unique<ConfigScreen>(b,keys,error); if(!result->loaded()) return {}; return result;
}
}
std::unique_ptr<Screen> makeOptionsScreen(SpriteRenderer& b,std::string& e) { return create(b,false,e); }
std::unique_ptr<Screen> makeKeyConfigScreen(SpriteRenderer& b,std::string& e) { return create(b,true,e); }
}
