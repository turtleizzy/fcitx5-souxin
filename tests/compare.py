#!/usr/bin/env python3
"""Compare first and top-five exact matches from fresh, offline Fcitx instances."""

import argparse
from pathlib import Path
import re
import shutil
import subprocess
import sys

from run_fcitx import isolated_profile


def read_cases(source):
    cases = []
    for n, line in enumerate(source.read_text(encoding="utf-8-sig").splitlines(), 1):
        if not line.strip() or line.lstrip().startswith("#"):
            continue
        fields = line.split("\t")
        if len(fields) not in (2, 3) or not fields[0]:
            raise ValueError(f"第 {n} 行需要目标词、Tab、拼音和可选权重")
        code = fields[1].replace(" ", "").replace("ü", "v")
        if len(code) > 96 or not re.fullmatch("[a-z]+(?:'[a-z]+)*", code):
            raise ValueError(f"第 {n} 行输入须为 1 到 96 个小写字母或分隔音节的单引号")
        cases.append((fields[0], code))
    if not cases:
        raise ValueError("没有可测样本")
    return cases


def query(build, cases, engine, dictionaries=()):
    with isolated_profile(build, engine) as (home, env):
        if dictionaries:
            folder = home / "data/fcitx5/souxin/dictionaries"
            folder.mkdir(parents=True)
            for i, path in enumerate(dictionaries):
                if path.suffix != ".dict" or not path.is_file():
                    raise ValueError(f"请提供已编译的 .dict 文件，收到 {path}")
                shutil.copyfile(path, folder / f"{i}.dict")
        result = subprocess.run(
            [build / "fcitx_integration", f"rank-{engine}"],
            input="".join(code + "\n" for _, code in cases),
            capture_output=True, env=env, cwd=home, encoding="utf-8",
            timeout=max(30, len(cases)),
        )
        rows = result.stdout.splitlines()
        if (result.returncode or len(rows) != len(cases)
                or "souxin: failed to load" in result.stderr):
            raise RuntimeError(f"{engine} 测试失败\n{result.stderr}")
        return [row.split("\t") for row in rows]


def main():
    parser = argparse.ArgumentParser(
        description="对照离线首选和前五候选。各组独立启动，逐题清空且不上屏。")
    parser.add_argument("cases", type=Path, help="目标词、Tab、拼音（去空格，保留英文单引号）")
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    parser.add_argument("--dict", dest="dictionaries", type=Path, nargs="+", default=[],
                        help="可选的一组已编译搜新 .dict 词库")
    parser.add_argument("--summary", action="store_true", help="仅输出汇总")
    args = parser.parse_args()
    build = args.build_dir.resolve()
    cases = read_cases(args.cases)
    results = {engine: query(build, cases, engine) for engine in ("pinyin", "souxin")}
    if args.dictionaries:
        results["souxin+dict"] = query(build, cases, "souxin", args.dictionaries)

    print("引擎", "样本数", "首选命中", "前五命中", sep="\t")
    for name, rows in results.items():
        first = sum(word == row[0] for (word, _), row in zip(cases, rows))
        top5 = sum(word in row for (word, _), row in zip(cases, rows))
        print(name, len(cases), first, top5, sep="\t")
    if args.summary:
        return
    print()
    print("目标词", "实际输入", *(f"{name}首选\t名次" for name in results), sep="\t")
    for i, (word, code) in enumerate(cases):
        cells = [word, code]
        for rows in results.values():
            row = rows[i]
            cells.extend([row[0], row.index(word) + 1 if word in row else "-"])
        print(*cells, sep="\t")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, RuntimeError, subprocess.SubprocessError) as exc:
        sys.exit(str(exc))
