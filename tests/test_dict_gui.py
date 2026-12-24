"""Offline tests of the GTK manager's storage layer, without a display or user bus."""
import os
from pathlib import Path
import runpy
import shutil
import struct
import tempfile
import unittest
from unittest.mock import patch


gui = runpy.run_path(str(Path(__file__).resolve().parents[1] / "tools/souxin-dict-gui"))
Store, entry = gui["Store"], gui["entry"]
PERSONAL, WEEKLY = gui["PERSONAL"], gui["WEEKLY"]


def sample_scel():
    def text(value):
        data = value.encode("utf-16-le")
        return struct.pack("<H", len(data)) + data

    data = bytearray(0x1540)
    data[:8] = b"\x40\x15\0\0DCS\x01"
    struct.pack_into("<II", data, 0x120, 1, 1)
    data += struct.pack("<IH", 2, 0) + text("xing") + struct.pack("<H", 1) + text("qiu")
    data += struct.pack("<HHHH", 1, 4, 0, 1) + text("星球") + struct.pack("<H", 10) + bytes(10)
    return data


class StorageTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        compiler = shutil.which("libime_pinyindict")
        self.assertTrue(compiler, "install libime-bin")
        (self.root / "libime_pinyindict").symlink_to(compiler)
        # Only the real dictionary compiler and these two stubs are on PATH.
        for name, script in {
            "gdbus": 'printf "%s" "$*" > "$HOME/reload"',
            "curl": 'while [ "$1" != "--output" ]; do shift; done\n/bin/cp "$HOME/input.scel" "$2"',
        }.items():
            fake = self.root / name
            fake.write_text("#!/bin/sh\nset -eu\n" + script + "\n", encoding="utf-8")
            fake.chmod(0o700)
        env = patch.dict(os.environ, HOME=tmp.name, XDG_DATA_HOME=tmp.name, PATH=tmp.name,
                         DBUS_SESSION_BUS_ADDRESS="unix:path=/nonexistent")
        env.start()
        self.addCleanup(env.stop)
        self.store = Store()
        self.assertEqual(self.store.root, self.root / "fcitx5/souxin/dictionaries")
        self.source = self.root / "自定义.tsv"
        self.source.write_text("海风\thai feng\t1.25\n", encoding="utf-8")
        self.scel = self.root / "input.scel"
        self.scel.write_bytes(sample_scel())

    def test_add_polyphones_adjust_weight_delete_one_and_last(self):
        self.assertEqual(self.store.words(None), {})
        key = entry("战略", "zhan lüe")
        self.assertEqual(key, entry("战略", "zhan'lue"))
        words = {key: "1.25", entry("行", "hang"): "1", entry("行", "xing"): "0"}
        self.store.save_words(words, None)
        version = self.store.catalog()[PERSONAL]
        self.assertEqual(self.store.words(version), words)
        del words[entry("行", "hang")]
        words[key] = "-1.5"
        self.store.save_words(words, version)
        version = self.store.catalog()[PERSONAL]
        self.assertEqual(self.store.words(version), words)
        with self.assertRaises(ValueError):
            self.store.remove(PERSONAL, version)
        self.store.save_words({}, version)
        self.assertEqual(self.store.catalog(), {})

    def test_invalid_personal_entry_keeps_previous_binary(self):
        words = {entry("星球", "xing qiu"): "2"}
        self.store.save_words(words, None)
        version = self.store.catalog()[PERSONAL]
        for bad in ("#注释", "词\n语", "两字"):
            with self.assertRaises(ValueError):
                entry(bad, "ci")
        words[entry("拼", "pppp")] = "1"
        with self.assertRaisesRegex(ValueError, "pppp"):
            self.store.save_words(words, version)
        self.assertEqual(self.store.words(version), {entry("星球", "xing qiu"): "2"})

    def test_local_import_protects_reserved_names_and_changed_files(self):
        for name in (PERSONAL, WEEKLY, "../escape"):
            with self.assertRaises(ValueError):
                self.store.import_file(self.source, name, "0")
        self.store.import_file(self.source, "气象", "1")
        first = self.store.catalog()["气象"]
        with self.assertRaises(ValueError):
            self.store.import_file(self.scel, "气象", "1")
        self.store.import_file(self.scel, "气象", "1", first)
        with self.assertRaises(ValueError):
            self.store.remove("气象", first)
        self.store.remove("气象", self.store.catalog()["气象"])
        self.assertEqual(self.store.catalog(), {})
        self.assertTrue(self.source.exists() and self.scel.exists())

    def test_update_failures_and_private_reload(self):
        self.store.update("0.5")
        previous = self.store.catalog()[WEEKLY]
        self.assertGreater(previous[2], 0)
        self.scel.write_bytes(b"invalid download")
        with self.assertRaisesRegex(ValueError, "scel"):
            self.store.update("1", previous)
        self.assertEqual(self.store.catalog()[WEEKLY], previous)
        self.assertFalse((self.root / "reload").exists())
        self.store.reload()
        self.assertIn("ReloadAddonConfig souxin", (self.root / "reload").read_text())

    def test_does_not_replace_link_or_target_swapped_while_compiling(self):
        self.store.root.mkdir(parents=True)
        link = self.store.root / "link.dict"
        link.symlink_to(self.source)
        with self.assertRaises(ValueError):
            self.store.import_file(self.scel, "link", "0")
        self.assertTrue(link.is_symlink())

        def race(*args, **kwargs):
            (self.store.root / "local.dict").write_bytes(b"another writer")

        with patch.object(self.store, "cli", side_effect=race):
            with self.assertRaisesRegex(ValueError, "已在别处更改"):
                self.store.import_file(self.scel, "local", "0")
        self.assertEqual((self.store.root / "local.dict").read_bytes(), b"another writer")


if __name__ == "__main__":
    unittest.main()
