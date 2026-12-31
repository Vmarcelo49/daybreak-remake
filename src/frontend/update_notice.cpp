#include "frontend/update_notice.h"

#include "ui/sheet_locale.h"

namespace ui {
namespace {

bool japanese() { return sheetLanguage().empty(); }

}  // namespace

bool updateNoticeHasLink(const UpdateNotice& notice) {
    return notice.kind == UpdateNoticeKind::ManualOnly || notice.kind == UpdateNoticeKind::Unavailable;
}

std::string updateNoticeLine(const UpdateNotice& notice) {
    switch (notice.kind) {
        case UpdateNoticeKind::Available:
            return japanese() ? notice.version + " に更新します"
                              : "Updating to " + notice.version;
        case UpdateNoticeKind::ManualOnly:
            return japanese() ? "この更新は手動でダウンロードしてください"
                              : "This update must be downloaded manually";
        case UpdateNoticeKind::Unavailable:
            return japanese() ? "更新には libcurl が必要です"
                              : "Updates need libcurl";
        case UpdateNoticeKind::Updated:
            return japanese() ? notice.version + " に更新しました"
                              : "Updated to " + notice.version;
        case UpdateNoticeKind::None:
            break;
    }
    return std::string();
}

}  // namespace ui
