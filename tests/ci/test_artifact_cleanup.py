"""Deterministic cleanup policy regression; no network or deletion."""
import importlib.util
from pathlib import Path
import unittest

script = Path(__file__).resolve().parents[2] / "tools" / "cleanup-action-artifacts.py"
spec = importlib.util.spec_from_file_location("cleanup", script)
cleanup = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cleanup)


def artifact(identifier, name, run_id, expired=False):
    return dict(id=identifier, name=name, expired=expired,
                workflow_run=dict(id=run_id), created_at=f"2026-12-05T00:{identifier:02}:00Z")


def run(status, conclusion=None, workflow_id=7, head_branch="main"):
    return dict(status=status, conclusion=conclusion, workflow_id=workflow_id,
                head_branch=head_branch)


class CleanupTests(unittest.TestCase):
    def setUp(self):
        self.runs = {1: run("completed", "success"), 2: run("completed", "success"),
                     3: run("in_progress"), 4: run("completed", "success", 9),
                     5: run("in_progress"), 6: run("completed", "failure"),
                     7: run("completed", "success", head_branch="feature/test")}
        self.artifacts = [
            artifact(1, cleanup.LEGACY_DESKTOP, 1),
            artifact(2, cleanup.LEGACY_DESKTOP, 2),
            artifact(3, cleanup.LEGACY_SIGNED, 2),
            artifact(4, cleanup.WINDOWS, 3),
            artifact(5, cleanup.WINDOWS, 4),
            artifact(6, "unrelated-artifact", 2),
            artifact(7, "native-dev-app-input", 5),
            artifact(8, cleanup.WINDOWS, 6),
            artifact(9, cleanup.WINDOWS, 7),
            artifact(10, "SameRoomVoice-Native-Driver-Lab", 2),
        ]

    def test_before_keeps_previous_download(self):
        keep, remove = cleanup.plan(self.artifacts, self.runs, 7, 5, False)
        self.assertEqual(keep, 2)
        self.assertEqual({a["id"] for a in remove}, {1, 8, 9})

    def test_after_retires_legacy_downloads(self):
        self.artifacts.append(artifact(11, cleanup.WINDOWS, 5))
        keep, remove = cleanup.plan(self.artifacts, self.runs, 7, 5, True)
        self.assertEqual(keep, 11)
        self.assertEqual({a["id"] for a in remove}, {1, 2, 3, 8, 9})

    def test_missing_replacement_fails_closed(self):
        with self.assertRaises(RuntimeError):
            cleanup.plan(self.artifacts, self.runs, 7, 5, True)

    def test_expired_and_unknown_untouched(self):
        items = [artifact(1, cleanup.WINDOWS, 1, True), artifact(2, cleanup.WINDOWS, 99)]
        self.assertEqual(cleanup.plan(items, self.runs, 7, 5, False), (None, []))

    def test_newest_successful_download_preserved(self):
        self.artifacts.append(artifact(11, cleanup.WINDOWS, 2))
        keep, remove = cleanup.plan(self.artifacts, self.runs, 7, 5, False)
        self.assertEqual(keep, 11)
        self.assertIn(2, {a["id"] for a in remove})


if __name__ == "__main__":
    unittest.main()
