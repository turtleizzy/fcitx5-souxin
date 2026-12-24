#!/usr/bin/env python3
"""Exercise the CLI with real libime compilation in an isolated XDG directory."""

import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest


CLI = Path(__file__).resolve().parents[1] / "tools/souxin-dict"


def synthetic_scel():
    """Small SCEL with nonconsecutive IDs, two homophones and a Latin initial."""
    def field(value):
        return struct.pack("<H", len(value)) + value

    def text(value):
        return field(value.encode("utf-16le"))

    data = bytearray(0x1540)
    data[:8] = b"\x40\x15\0\0\xd2mS\x01"
    struct.pack_into("<II", data, 0x120, 2, 3)
    data += struct.pack("<I", 4)
    for index, syllable in [(9, "jie"), (22, "gou"), (64, "X"), (7, "guang")]:
        data += struct.pack("<H", index) + text(syllable)
    data += struct.pack("<HHHH", 2, 4, 9, 22)
    data += text("结构") + field(b"\xff" * 10)
    data += text("解构") + field(b"\x00" * 12)
    data += struct.pack("<HHHH", 1, 4, 64, 7)
    data += text("X光") + field(b"\x01" * 10)
    return data


def synthetic_ecs():
    data = synthetic_scel()
    data[4:8] = b"ECS\x01"
    start = len(data)
    struct.pack_into("<III", data, 0x5c, 1, start, 3)
    struct.pack_into("<III", data, 0x68, 0, start + 3, 0)
    struct.pack_into("<III", data, 0x74, 1, start + 3, 4)
    data += b"abc1234"
    return data


class DictionaryTest(unittest.TestCase):
    def setUp(self):
        sandbox = tempfile.TemporaryDirectory()
        self.addCleanup(sandbox.cleanup)
        self.root = Path(sandbox.name)
        self.default = self.root / "fcitx5/souxin/dictionaries"
        self.tsv = self.root / "自定义.tsv"
        self.scel = self.root / "示例【测试】.scel"
        self.env = dict(os.environ, XDG_DATA_HOME=str(self.root))

    def cli(self, *args, ok=True):
        result = subprocess.run(
            [CLI, *args], capture_output=True, text=True, timeout=20,
            env=self.env,
        )
        if ok:
            self.assertEqual(result.returncode, 0, result.stderr)
        else:
            self.assertNotEqual(result.returncode, 0)
            self.assertNotIn("Traceback", result.stderr)
        return result

    def dump(self, path):
        output = subprocess.check_output(["libime_pinyindict", "-d", path, "-"], text=True)
        return set(output.splitlines())

    def test_text_aliases_polyphones_and_duplicate_weight(self):
        self.tsv.write_text(
            "\ufeff# 测试多音字、同音字和别名\r\n\r\n"
            "重庆\tchong qing\t2.25\n重庆\tchong'qing\t-1.5\n"
            "重庆\tzhong qing\n战略\tzhan lue\n战略\tzhan lüe\t1\n",
            encoding="utf-8",
        )
        self.cli("import", self.tsv, "--boost", "0.5")
        target = self.default / "自定义.dict"
        self.assertEqual(self.dump(target), {
            "重庆 chong'qing 2.75", "重庆 zhong'qing 0.5", "战略 zhan'lve 1.5",
        })
        self.assertEqual(target.stat().st_mode & 0o777, 0o600)
        self.tsv.write_text("云海\tyun hai\n", encoding="utf-8")
        self.cli("import", self.tsv)
        self.assertEqual(self.dump(target), {"云海 yun'hai 0"})

    def test_scel_directory_override_and_remove(self):
        self.scel.write_bytes(synthetic_scel())
        args = ["--directory", self.root / "other"]
        result = self.cli(*args, "import", self.scel, "--name", "工程术语", "--boost", "-0.5")
        target = self.root / "other/工程术语.dict"
        expected = {"结构 jie'gou -0.5", "解构 jie'gou -0.5"}
        # Independently compile the Latin entry. Only SCEL may skip it.
        self.tsv.write_text("X光\tX guang\t-0.5\n", encoding="utf-8")
        raw = self.root / "mixed.txt"
        raw.write_text("结构 jie'gou -0.5\nX光 X'guang -0.5\n", encoding="utf-8")
        binary = self.root / "mixed.dict"
        subprocess.run(["libime_pinyindict", raw, binary], check=True, stderr=subprocess.DEVNULL)
        supported = "X光 X'guang -0.5" in self.dump(binary)
        if supported:
            expected.add("X光 X'guang -0.5")
            self.assertNotIn("跳过", result.stdout)
        else:
            self.assertIn("跳过 1 条", result.stdout)
        self.assertEqual(self.dump(target), expected)
        self.cli("--directory", self.root / "text", "import", self.tsv, ok=supported)
        self.assertEqual(self.cli("list").stdout, "")
        self.assertEqual(self.cli(*args, "list").stdout, "工程术语\n")
        self.cli(*args, "remove", "工程术语")
        self.assertFalse(target.exists())
        self.cli(*args, "remove", "工程术语", ok=False)

    def test_bad_text_does_not_replace_existing_dictionary(self):
        self.tsv.write_text("云海\tyun hai\n", encoding="utf-8")
        self.cli("import", self.tsv)
        target = self.default / "自定义.dict"
        original = target.read_bytes()
        for text in ("", "# 没有数据", "无制表符 wu zhi biao fu", "缺音\tque",
                     "多音\tduo'yin'yin", "空音\tkong''yin", "无效\twu xiao\tNaN",
                     "无效\twu xiao\t11", "控制\x00符\tkong zhi zi fu",
                     "有效\tyou xiao\n错误\tqqqq wu\n"):
            with self.subTest(text=text):
                self.tsv.write_text(text, encoding="utf-8")
                self.cli("import", self.tsv, ok=False)
                self.assertEqual(target.read_bytes(), original)
                self.assertEqual(list(self.default.iterdir()), [target])

    def test_scel_rejects_corrupt_data(self):
        data = synthetic_scel()
        bad_groups = data.copy()
        struct.pack_into("<II", bad_groups, 0x120, 2, 4)
        bad_ref = data.copy()
        struct.pack_into("<H", bad_ref, data.index("结构".encode("utf-16le")) - 4, 99)
        for bad in (data[:60], data[:-1], data + b"\0", bytes(32), bad_groups, bad_ref):
            self.scel.write_bytes(bad)
            self.cli("import", self.scel, ok=False)
            self.assertEqual(self.cli("list").stdout, "")

    def test_weekly_update_offline_and_rollback(self):
        # Substitute only the network transport. Compile and verify normally.
        stub = self.root / "curl"
        stub.write_text("""#!/usr/bin/env python3
from pathlib import Path
import sys
assert sys.argv[1] == "--disable"
assert sys.argv[-1] == "https://pinyin.sogou.com/d/dict/download_cell.php"
assert "id=4" in sys.argv and "name=网络流行新词" in sys.argv
for flag in ("--proto", "--proto-redir"):
    assert sys.argv[sys.argv.index(flag) + 1] == "=https"
assert "--max-time" in sys.argv and "--max-filesize" in sys.argv
target = Path(sys.argv[sys.argv.index("--output") + 1])
response = Path(__file__).with_name("response")
if not response.exists():
    sys.exit(28)
target.write_bytes(response.read_bytes())
""", encoding="utf-8")
        stub.chmod(0o700)
        self.env["PATH"] = str(self.root) + os.pathsep + os.environ["PATH"]
        response = self.root / "response"
        data = synthetic_ecs()
        response.write_bytes(data)
        self.cli("update", "--boost", "1.5")
        target = self.default / "sogou-weekly.dict"
        self.assertIn("结构 jie'gou 1.5", self.dump(target))
        original = target.read_bytes()
        bad_offset = data.copy()
        struct.pack_into("<I", bad_offset, 0x60, 10)
        for bad in (b"<!DOCTYPE html>", data[:-1], data + b"\x00", bad_offset):
            response.write_bytes(bad)
            self.cli("update", ok=False)
            self.assertEqual(target.read_bytes(), original)
        response.unlink()
        self.cli("update", ok=False)
        self.assertEqual(target.read_bytes(), original)
        self.assertEqual(list(self.default.iterdir()), [target])

    def test_protect_managed_dictionaries(self):
        self.default.mkdir(parents=True)
        for name in ("souxin-personal", "sogou-weekly"):
            target = self.default / (name + ".dict")
            target.write_bytes(b"existing")
            source = self.root / (name + ".tsv")
            source.write_text("海风\thai feng\n", encoding="utf-8")
            self.cli("import", source, ok=False)
            self.cli("import", source, "--name", name, ok=False)
            if name == "souxin-personal":
                self.cli("remove", name, ok=False)
            self.assertEqual(target.read_bytes(), b"existing")

    def test_invalid_name_and_boost(self):
        self.tsv.write_text("搜新\tsou xin\t1\n", encoding="utf-8")
        for name in ("", "../escape", ".hidden", str(self.root / "escape"), "x\ny"):
            self.cli("import", self.tsv, "--name", name, ok=False)
            self.cli("remove", name, ok=False)
        for boost in ("inf", "nan", "9.5", "-11"):
            self.cli("import", self.tsv, "--boost", boost, ok=False)
        self.assertFalse((self.root / "escape.dict").exists())


if __name__ == "__main__":
    unittest.main()
