import subprocess
import tempfile
import unittest
from pathlib import Path

from sync_bambu_assets import sync_assets


class SyncBambuAssetsTests(unittest.TestCase):
    def setUp(self):
        self.temporary_directory = tempfile.TemporaryDirectory()
        self.repo = Path(self.temporary_directory.name)
        self.source = self.repo / "bambu-control" / "assets"
        self.target = self.repo / "bambu-control-5" / "assets"
        self.source.mkdir(parents=True)
        self.target.mkdir(parents=True)
        (self.source / "shared.png").write_bytes(b"old shared version")
        (self.source / "delete me.bin").write_bytes(b"source-owned")
        (self.target / "shared.png").write_bytes(b"old shared version")
        (self.target / "delete me.bin").write_bytes(b"source-owned")
        (self.target / "variant-only.png").write_bytes(b"keep this")
        (self.repo / "bambu-control-5" / "README.md").write_text("unrelated")

        self._git("init", "--quiet")
        self._git("config", "user.name", "Asset Sync Test")
        self._git("config", "user.email", "asset-sync@example.invalid")
        self._commit_all("initial assets")
        self.before = self._git("rev-parse", "HEAD")

    def tearDown(self):
        self.temporary_directory.cleanup()

    def _git(self, *args):
        result = subprocess.run(
            ["git", *args],
            cwd=self.repo,
            check=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        return result.stdout.strip()

    def _commit_all(self, message):
        self._git("add", "-A")
        self._git("commit", "-m", message)

    def test_copies_additions_and_updates_and_propagates_deletions(self):
        (self.source / "shared.png").write_bytes(b"new shared version")
        (self.source / "delete me.bin").unlink()
        nested = self.source / "nested" / "new asset.png"
        nested.parent.mkdir()
        nested.write_bytes(b"new asset")
        self._commit_all("change source assets")
        after = self._git("rev-parse", "HEAD")

        changed = sync_assets(self.repo, self.before, after)

        self.assertEqual(set(changed), {"shared.png", "delete me.bin", "nested/new asset.png"})
        self.assertEqual((self.target / "shared.png").read_bytes(), b"new shared version")
        self.assertFalse((self.target / "delete me.bin").exists())
        self.assertEqual((self.target / "nested" / "new asset.png").read_bytes(), b"new asset")
        self.assertEqual((self.target / "variant-only.png").read_bytes(), b"keep this")
        self.assertEqual((self.repo / "bambu-control-5" / "README.md").read_text(), "unrelated")

    def test_empty_tree_base_copies_all_assets_without_removing_variant_files(self):
        changed = sync_assets(self.repo, "0" * 40, self.before)

        self.assertEqual(set(changed), {"shared.png", "delete me.bin"})
        self.assertEqual((self.target / "shared.png").read_bytes(), b"old shared version")
        self.assertEqual((self.target / "variant-only.png").read_bytes(), b"keep this")

    def test_identical_revisions_do_not_change_target(self):
        before = (self.target / "shared.png").read_bytes()

        self.assertEqual(sync_assets(self.repo, self.before, self.before), [])
        self.assertEqual((self.target / "shared.png").read_bytes(), before)


if __name__ == "__main__":
    unittest.main()
