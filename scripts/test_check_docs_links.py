"""Regression tests for the documentation link checker."""

import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
from pathlib import Path
from unittest.mock import patch

import check_docs_links as checker


class MarkdownLinksTest(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.guide = self.root / "guide.md"

    def test_examples_do_not_count_as_headings(self):
        self.guide.write_text(
            "# Install\n````sh\n# Install\n```\n# Example\n````\n"
            "  ~~~ini\n# Another example\n  ~~~~\n## Install\n",
            encoding="utf-8",
        )
        self.assertEqual(checker.heading_anchors(self.guide), {"install", "install-1"})

    def test_links_skip_examples_but_still_check_executable_paths(self):
        self.guide.write_text(
            "[Start](#start)\n```sh\n# Start\n[Example](#missing)\nscripts/missing.sh\n```\n",
            encoding="utf-8",
        )
        output = StringIO()
        with patch.object(checker, "REPO", self.root), \
                patch.object(checker, "markdown_files", return_value=[self.guide]), \
                redirect_stdout(output), redirect_stderr(output):
            self.assertEqual(checker.check(), 1)
        self.assertIn("broken heading anchor -> #start", output.getvalue())
        self.assertIn("scripts/missing.sh", output.getvalue())
        self.assertNotIn("#missing", output.getvalue())


if __name__ == "__main__":
    unittest.main()
