#!/usr/bin/env python3
"""Optional CPU probe for msime/pinyin-ime-keystroke-reranker-8M (rerank-v2)."""

import argparse
import hashlib
import json
from pathlib import Path
import sys
from time import perf_counter_ns


# https://huggingface.co/msime/pinyin-ime-keystroke-reranker-8M/tree/ea91fcbc94ab8d801faab250ee02d78ed0de5b77
CHECKSUMS = {
    "lm_step.ort": "e036febfb8f7bdf941f1637be127ff539ea95b937a4c2a27f4c6ab897138fc6c",
    "model.json": "33e2b903a0d576730488864a007e67d518d8c7123572e6f4f77a80487fb5eda5",
    "vocab.json": "d7fb2e70de9f0c2c65b822a8fbf604655bfef6d0dcd8f1975d73f1cd5ea7f038",
}
GROUPS = [
    ("连接 链接 廉洁 联结 连结", ["", "网页", "数据库", "网页的", "数据库的", "下载", "网络", "党员干部"]),
    ("哭 苦 库 酷 枯", ["", "数据"]),
    ("一直 一致 抑制 一只 遗址", ["", "完全"]),
    ("好 号 浩 豪 皓", ["", "电话"]),
]


def checked(directory, name):
    data = (directory / name).read_bytes()
    if hashlib.sha256(data).hexdigest() != CHECKSUMS[name]:
        raise ValueError(f"{name} 的 SHA-256 不匹配，请检查模型版本")
    return data


def main():
    parser = argparse.ArgumentParser(
        description="离线测量 8M 拼音模型对固定候选的排序及单线程耗时。需 NumPy 和 ONNX Runtime。")
    parser.add_argument("directory", type=Path, help="存放 lm_step.ort、model.json 和 vocab.json 的目录")
    args = parser.parse_args()
    model = json.loads(checked(args.directory, "model.json"))
    tokens = json.loads(checked(args.directory, "vocab.json"))["tokens"]
    ids = {char: i for i, char in enumerate(tokens)}
    graph = checked(args.directory, "lm_step.ort")

    import numpy as np
    import onnxruntime as ort
    ort.disable_telemetry_events()
    options = ort.SessionOptions()
    options.intra_op_num_threads = options.inter_op_num_threads = 1
    options.execution_mode = ort.ExecutionMode.ORT_SEQUENTIAL
    options.add_session_config_entry("session.load_model_format", "ORT")
    session = ort.InferenceSession(graph, options, providers=["CPUExecutionProvider"])
    print(f"ONNX Runtime {ort.__version__}，NumPy {np.__version__}，CPU 单线程")

    def context(text):
        nodes = [model["bos"]] + [ids[c] for c in text]
        n = len(nodes)
        shape = (model["layers"], model["heads"], 0, model["head_dim"])
        # Only the new cache is needed. The graph still requires a dummy candidate.
        outputs = session.run(None, {
            "cache_k": np.zeros(shape, np.float32), "cache_v": np.zeros(shape, np.float32),
            "cache_h": np.zeros((0, model["width"]), np.float32), "cache_z": np.zeros(0, np.float32),
            "nodes": np.array(nodes, np.int64), "positions": np.arange(n, dtype=np.int64),
            "visible": np.tri(n, dtype=bool), "candidates": np.array([[model["bos"]]], np.int64),
            "steps": np.array([[0]], np.int64), "lengths": np.array([1], np.int64),
        })
        return dict(zip(("cache_k", "cache_v", "cache_h", "cache_z"), outputs[1:], strict=True))

    def score(cache, words):
        # Each prefix predicts the next character and sees only its own ancestors.
        m = cache["cache_h"].shape[0]
        prefixes = sorted({w[:i] for w in words for i in range(1, len(w))})
        index = {"": m - 1, **{p: m + i for i, p in enumerate(prefixes)}}
        visible = np.ones((len(prefixes), m + len(prefixes)), bool)
        for i, prefix in enumerate(prefixes):
            visible[i, m:] = [prefix.startswith(other) for other in prefixes]
        steps = np.zeros((len(words), max(map(len, words))), np.int64)
        candidates = np.zeros_like(steps)
        for i, word in enumerate(words):
            for j, char in enumerate(word):
                steps[i, j] = index[word[:j]]
                candidates[i, j] = ids[char]
        return session.run(None, {
            **cache, "visible": visible, "steps": steps, "candidates": candidates,
            "nodes": np.array([ids[p[-1]] for p in prefixes], np.int64),
            "positions": np.array([m + len(p) - 1 for p in prefixes], np.int64),
            "lengths": np.array(list(map(len, words)), np.int64),
        })[0]

    samples = []
    for group, contexts in GROUPS:
        words = group.split()
        for left in contexts:
            cache = context(left)
            values = score(cache, words)
            print(left or "（无前文）", *(f"{words[i]}={values[i]:.3f}" for i in np.argsort(-values)),
                  sep="\t")
            if left in ("网页", "数据库", "数据", "完全"):
                samples.append((left, cache, words))

    print("四组轮询，各预热 100 次后计时 1,000 次，单位为毫秒，含 Python 组装输入")
    for reuse in (True, False):
        times = []
        for i in range(1100):
            left, cache, words = samples[i % len(samples)]
            start = perf_counter_ns()
            score(cache if reuse else context(left), words)
            elapsed = perf_counter_ns() - start
            if i >= 100:
                times.append(elapsed / 1e6)
        print("复用前文" if reuse else "重算前文",
              *(f"p{p}={np.percentile(times, p):.3f}" for p in (50, 95, 99)))


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, ImportError, RuntimeError) as exc:
        sys.exit(str(exc))
