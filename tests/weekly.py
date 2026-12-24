#!/usr/bin/env python3
"""Measure how often the *imported* words can be selected directly, offline."""
import argparse
import concurrent.futures
import hashlib
from pathlib import Path
import re
import subprocess
import tempfile

from compare import query


def run_group(build, cases, name, dictionaries):
    rows = query(build, cases, name, dictionaries)
    return [sum(target in row[:n] for (target, code), row in zip(cases, rows))
            for n in (1, 2, 5)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dictionary", type=Path)
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    args = parser.parse_args()
    build = args.build_dir.resolve()
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "words.txt"
        subprocess.run(["libime_pinyindict", "-d", args.dictionary, path], check=True)
        words = path.read_text(encoding="utf-8").splitlines()
    cases = []
    for line in words:
        word, pinyin, _ = line.split()
        code = pinyin.replace("'", "")
        if re.fullmatch("[a-z]{1,96}", code):
            cases.append((word, code))
    print("词库 SHA256", hashlib.sha256(args.dictionary.read_bytes()).hexdigest())
    print("总条数", len(words), "连续全拼样本", len(cases))
    with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:
        runs = {
            "pinyin": pool.submit(run_group, build, cases, "pinyin", []),
            "souxin": pool.submit(run_group, build, cases, "souxin", []),
            "souxin+dict": pool.submit(run_group, build, cases, "souxin", [args.dictionary]),
        }
        print("引擎", "首选", "前二", "前五", sep="\t")
        for label, job in runs.items():
            print(label, *job.result(), sep="\t", flush=True)


if __name__ == "__main__":
    main()
