// tests/update_notice_test.cpp — the title's update notice and the failure reasons,
// device-free (issue #100, step 4). The title screen needs a GPU; what each notice says and
// the failure mapping are plain functions this test calls directly.
#include "update_test_suites.h"

#include <string>

#include "frontend/screen_update.h"
#include "frontend/update_notice.h"

namespace {

using namespace ui;
using update_test::check;

}  // namespace

int main() {
    // An available update has nothing to choose: the title starts it.
    UpdateNotice notice;
    check(!notice.active(), "no notice by default");
    notice.version = "2.0.0";
    notice.kind = UpdateNoticeKind::Available;
    check(updateNoticeLine(notice).find("2.0.0") != std::string::npos, "the update line names the version");
    check(!updateNoticeHasLink(notice), "an available update offers no choice");
    notice.kind = UpdateNoticeKind::Updated;
    check(updateNoticeLine(notice).find("2.0.0") != std::string::npos, "Updated names the new version");
    check(!updateNoticeHasLink(notice), "Updated offers no choice");
    for (const UpdateNoticeKind kind : {UpdateNoticeKind::ManualOnly, UpdateNoticeKind::Unavailable}) {
        notice.kind = kind;
        check(updateNoticeHasLink(notice), "an update the game cannot install links the release page");
    }

    // The failure categories the screen shows, mapped from the engine's messages.
    {
        check(updateFailureReason("untrusted update manifest: bad signature") ==
                  UpdateFailureReason::NotSigned,
              "an untrusted manifest is 'not signed by us'");
        check(updateFailureReason("not enough free space for the update") ==
                  UpdateFailureReason::NoSpace,
              "the space check maps to 'not enough space'");
        check(updateFailureReason(
                  "refusing to overwrite player-notes.txt: the installed package does not "
                  "own it") == UpdateFailureReason::FileInTheWay,
              "an unowned file maps to 'a file is in the way'");
        check(updateFailureReason("the archive does not match the manifest's sha256") ==
                  UpdateFailureReason::DamagedDownload,
              "a hash mismatch maps to 'the download was damaged'");
        check(updateFailureReason("cannot write /games/.daybreak-update/2.0.0/archive") ==
                  UpdateFailureReason::NotWritable,
              "a write failure maps to 'the game folder isn't writable'");
        check(updateFailureReason("HTTP 404 from the server") ==
                  UpdateFailureReason::NoAnswer,
              "a 404 maps to 'GitHub didn't answer'");
        check(updateFailureReason("could not connect to the server") ==
                  UpdateFailureReason::NoConnection,
              "a connection failure maps to 'no connection'");
        for (const UpdateFailureReason reason :
             {UpdateFailureReason::NoConnection, UpdateFailureReason::NoAnswer,
              UpdateFailureReason::DamagedDownload, UpdateFailureReason::NotSigned,
              UpdateFailureReason::NotWritable, UpdateFailureReason::FileInTheWay,
              UpdateFailureReason::NoSpace}) {
            check(std::string(updateFailureReasonText(reason)).size() > 0,
                  "every failure reason has text");
        }
    }

    return update_test::report("update_notice_test");
}
