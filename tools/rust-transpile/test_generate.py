"""Regression tests for the generator's destructive output step."""
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import generate


class OutputPathTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.repo = Path(temp.name).resolve() / "repo"
        self.repo.mkdir()
        override = patch.object(generate, "REPO", self.repo)
        override.start()
        self.addCleanup(override.stop)

    def test_generated_and_new_outputs(self):
        for out in (self.repo / "rust", self.repo.parent / "custom"):
            self.assertEqual(generate.validate_out_path(out), out)
            out.mkdir()
            self.assertEqual(generate.validate_out_path(out), out)
            (out / "main.rs").write_text(generate.GENERATED_HEADER + "fn main() {}")
            self.assertEqual(generate.validate_out_path(out), out)

    def test_unsafe_outputs(self):
        docs = self.repo / "docs"
        docs.mkdir()
        (docs / "main.rs").write_text("fn main() {}")
        alias = self.repo / "alias"
        alias.symlink_to(self.repo / "src", target_is_directory=True)
        for out in (self.repo, *self.repo.parents, docs, alias, alias / "nested",
                    self.repo / "src", self.repo / "tools" / "nested",
                    self.repo / "include", self.repo / ".git"):
            with self.subTest(out=out), self.assertRaises(SystemExit):
                generate.validate_out_path(out)


if __name__ == "__main__":
    unittest.main()
