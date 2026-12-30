#!/usr/bin/env python3
"""Pin that every frame which draws `render::DebugPrims` passes opens its pass budget.

Issue #108: `DebugPrims` numbers a frame's passes, one vertex region and one uniform slot each
(issue #61), and `beginFrame()` resets the count. The live loop never called it, so Hanyuu's time
stop, one inverted pass per view per frame, ran out of slots and ended the game.

A source guard, because the live loop needs a window and a swapchain and every render test goes
through `--out`. The rule: one function, `drawViewPrims`, records the app's passes, for the window
and the capture alike, and it opens the budget once, before its loop over the views.

Needs no game data, no GPU and no build output.
"""
import re
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
COMPOSITOR = Path("src") / "app" / "render_capture.inc"

PASS_RE = re.compile(r"\b\w*[pP]rims\s*(?:->|\.)\s*(?:invertView|drawCubes|draw)\s*\(")
RESET_RE = re.compile(r"\b\w*[pP]rims\s*(?:->|\.)\s*beginFrame\s*\(\s*\)")
FUNCTION_RE = re.compile(r"\bbool\s+drawViewPrims\s*\(")
LOOP_RE = re.compile(r"\bfor\s*\(")


def code(path):
    """The file with its comments blanked, so braces and calls in prose do not count."""
    text = path.read_text(encoding="utf-8", errors="replace")
    return re.sub(r"//[^\n]*|/\*.*?\*/", lambda m: re.sub(r"[^\n]", " ", m.group()), text, flags=re.S)


def body_of(text, marker):
    """(open, close) of the braces of the function `marker` finds, or None."""
    found = marker.search(text)
    if not found:
        return None
    open_at = text.find("{", found.end())
    depth = 0
    for i in range(open_at, len(text)):
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        if depth == 0:
            return open_at, i
    return None


def check_tree(root):
    """Every violation in `root`'s sources, as human-readable lines."""
    problems = []
    body = body_of(code(root / COMPOSITOR), FUNCTION_RE)
    if body is None:
        return ["%s: drawViewPrims not found; update this guard" % COMPOSITOR.as_posix()]
    for path in sorted((root / "src").rglob("*")):
        # The renderer's own file defines these entry points; it is not a caller.
        if path.suffix not in (".cpp", ".inc", ".hpp", ".h") or path.name.startswith("debug_prims."):
            continue
        for found in PASS_RE.finditer(code(path)):
            if path == root / COMPOSITOR and body[0] < found.start() < body[1]:
                continue
            problems.append("%s records a debug-prims pass outside drawViewPrims" %
                            path.relative_to(root).as_posix())
    inside = code(root / COMPOSITOR)[body[0]:body[1]]
    resets = [m.start() for m in RESET_RE.finditer(inside)]
    loop = LOOP_RE.search(inside)
    if len(resets) != 1:
        problems.append("drawViewPrims must call beginFrame() exactly once (found %d)" % len(resets))
    elif not loop or resets[0] > loop.start():
        problems.append("drawViewPrims must call beginFrame() before its loop over the views")
    return problems


class LivePrimsBudgetTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        shutil.copytree(ROOT / "src" / "app", self.root / "src" / "app")

    def tearDown(self):
        self.tmp.cleanup()

    def edit(self, old, new):
        path = self.root / COMPOSITOR
        text = path.read_text(encoding="utf-8")
        self.assertIn(old, text, "fixture precondition")
        path.write_text(text.replace(old, new, 1), encoding="utf-8")

    def test_the_real_tree_opens_every_frame_budget(self):
        self.assertEqual(check_tree(ROOT), [])

    def test_no_reset_is_the_issue_108_regression(self):
        self.edit("prims.beginFrame();", "")
        self.assertTrue(any("exactly once (found 0)" in p for p in check_tree(self.root)))

    def test_a_reset_inside_the_view_loop_is_not_enough(self):
        self.edit("prims.beginFrame();", "")
        self.edit("options.viewport = view.rect;", "options.viewport = view.rect;\n        prims.beginFrame();")
        self.assertTrue(any("before its loop" in p for p in check_tree(self.root)))

    def test_a_pass_anywhere_else_is_named(self):
        (self.root / "src" / "app" / "extra.inc").write_text(
            "void drawExtra(App& app) {\n    app->debugPrims.invertView(target, rect, error);\n}\n",
            encoding="utf-8")
        self.assertTrue(any("src/app/extra.inc records" in p for p in check_tree(self.root)))


if __name__ == "__main__":
    if not (ROOT / COMPOSITOR).exists():
        sys.exit("live_prims_budget_test: run from a checkout (%s missing)" % COMPOSITOR)
    unittest.main(verbosity=2)
