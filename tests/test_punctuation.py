"""Storage checks for the punctuation editor, with a temporary XDG config."""
from pathlib import Path
import os
import runpy
import string
import tempfile
import unittest
from unittest.mock import patch


editor = runpy.run_path(str(Path(__file__).resolve().parents[1] / "tools/souxin-punctuation"))
Document = editor["Document"]


class Mappings(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        with patch.dict(os.environ, XDG_CONFIG_HOME=folder.name):
            self.path = editor["user_path"]()
        self.assertEqual(self.path, Path(folder.name) / "fcitx5/souxin/punctuation.tsv")

    def test_defaults_pairs_and_restore(self):
        doc = Document(self.path)
        self.assertCountEqual(doc.keys, string.punctuation)
        self.assertEqual(doc.default('"'), ("“", "”"))
        self.assertEqual(doc.default(","), ("，", ""))
        self.assertEqual(doc.default("/"), ("/", ""))
        doc.save({'"': ("『", "』"), "#": ("井", ""), ",": (",", "")})
        self.assertEqual(self.path.stat().st_mode & 0o777, 0o600)
        doc = Document(self.path)
        self.assertEqual(doc.overrides['"'], ("『", "』"))
        self.assertEqual(doc.overrides[","], (",", ""))
        doc.save({'"': None, ",": None})
        self.assertEqual(Document(self.path).overrides, {"#": ("井", "")})

    def test_preserve_comments_and_only_replace_touched_keys(self):
        self.path.parent.mkdir(parents=True)
        self.path.write_text("\ufeff# my rules\n,\t、\n/\t／\n,\t，\n", encoding="utf-8")
        doc = Document(self.path)
        doc.save({",": ("､", "")})
        self.assertEqual(self.path.read_text(), "# my rules\n/\t／\n,\t､\n")

    def test_reject_unsafe_input_concurrent_changes_and_symlinks(self):
        doc = Document(self.path)
        for invalid in [{"ab": ("a", "")}, {"1": ("a", "")}, {",": ("", "")},
                        {",": ("a\n", "")}, {".": ("a", "x\tb")}]:
            with self.assertRaises(ValueError):
                doc.save(invalid)
        self.assertFalse(self.path.exists())
        doc.save({"/": ("、", "")})
        self.path.write_text("# concurrent edit\n")
        with self.assertRaises(ValueError):
            doc.save({"/": None})
        self.assertEqual(self.path.read_text(), "# concurrent edit\n")
        link = self.path.with_suffix(".link")
        link.symlink_to(self.path)
        with self.assertRaises(ValueError):
            Document(link)


if __name__ == "__main__":
    unittest.main()
