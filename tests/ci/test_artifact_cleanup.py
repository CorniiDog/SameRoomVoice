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
            artifact(1, cleanup.SIGNED, 1),
            artifact(2, cleanup.SIGNED, 2),
            artifact(3, "native-dev-app-input", 2),
            artifact(4, "SameRoomVoice-windows-x64", 3),
            artifact(5, "native-dev-app-input", 4),
            artifact(6, "unrelated-artifact", 2),
            artifact(7, "native-dev-app-input", 5),
            artifact(8, cleanup.SIGNED, 6),
            artifact(9, cleanup.SIGNED, 7),
        ]

    def test_before_preserves_latest_success_and_active_runs(self):
        keep, remove = cleanup.plan(self.artifacts, self.runs, 7, 5, False)
        self.assertEqual(keep, 2)
        self.assertEqual({a["id"] for a in remove}, {1, 3, 8, 9})

    def test_after_keeps_replacement_and_removes_consumed_inputs(self):
        self.artifacts.append(artifact(10, cleanup.SIGNED, 5))
        keep, remove = cleanup.plan(self.artifacts, self.runs, 7, 5, True)
        self.assertEqual(keep, 10)
        self.assertEqual({a["id"] for a in remove}, {1, 2, 3, 7, 8, 9})

    def test_diagnostic_package_retention(self):
        self.artifacts.extend([artifact(10, cleanup.DIAGNOSTICS, 1),
                               artifact(11, cleanup.DIAGNOSTICS, 2),
                               artifact(12, cleanup.DIAGNOSTICS, 5),
                               artifact(13, cleanup.SIGNED, 5)])
        _, before = cleanup.plan(self.artifacts, self.runs, 7, 5, False)
        self.assertIn(10, {a["id"] for a in before})
        self.assertNotIn(11, {a["id"] for a in before})
        _, after = cleanup.plan(self.artifacts, self.runs, 7, 5, True)
        self.assertIn(11, {a["id"] for a in after})
        self.assertNotIn(12, {a["id"] for a in after})

    def test_missing_replacement_fails_closed(self):
        with self.assertRaises(RuntimeError):
            cleanup.plan(self.artifacts, self.runs, 7, 5, True)

    def test_expired_and_unknown_runs_untouched(self):
        items = [artifact(1, cleanup.SIGNED, 1, True),
                 artifact(2, cleanup.SIGNED, 99)]
        self.assertEqual(cleanup.plan(items, self.runs, 7, 5, False), (None, []))


if __name__ == "__main__":
    unittest.main()
