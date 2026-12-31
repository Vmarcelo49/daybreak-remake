#pragma once
// frontend/update_notice.h — what the title says about an update (issue #100, step 4).
//
// Device-free on purpose: the title draws it, and the frontend test reads it without a GPU.
// A failed check, UpToDate and an untrusted signature show nothing, so those never reach
// this type at all.
#include <cstdint>
#include <string>

namespace ui {

enum class UpdateNoticeKind : std::uint8_t {
    None,
    Available,    // the title goes straight to the update screen
    ManualOnly,   // the manifest is a newer format: Open release page
    Unavailable,  // this build has no HTTP client (no libcurl): Open release page
    Updated,      // the relaunched build says "Updated to Y"
};

struct UpdateNotice {
    UpdateNoticeKind kind = UpdateNoticeKind::None;
    std::string version;     // Available, Updated
    std::string notes;       // the release page URL

    bool active() const { return kind != UpdateNoticeKind::None; }
};

// Whether the notice offers its one choice, "Open release page".
bool updateNoticeHasLink(const UpdateNotice& notice);
// The notice's line, in the active language.
std::string updateNoticeLine(const UpdateNotice& notice);

}  // namespace ui
