"""Opt-in end-to-end test. Only the selected fixed pinyin sample goes online."""

import argparse
from contextlib import contextmanager
import os
from pathlib import Path
import re
import select
import shutil
import socket
import struct
import subprocess
import sys
import time

from run_fcitx import isolated_profile


# Local first candidate and, where applicable, the missing target to look for.
SAMPLES = {
    "jushenzhineng": ("具身智能", None),
    "yanglikun": ("阳历困", "杨立昆"),
    "liangwenfeng": ("两文风", "梁文锋"),
    "nihaolihuanying": ("你好礼欢迎", "你好李焕英"),
}
HAN = re.compile(r"[\u3007\u3400-\u9fff\U00020000-\U000323af]+")
SOCKET = "souxin-sogou.sock"


def stage(deb, home, env):
    if not deb:
        return Path(__file__).resolve().parents[1] / "tools/souxin-cloud"
    root = home / "package"
    subprocess.run(["dpkg-deb", "--extract", deb.resolve(), root], check=True, env=env)
    modules = list(root.glob("usr/lib/**/fcitx5/libsouxin.so"))
    if len(modules) != 1:
        raise ValueError("expected one packaged libsouxin.so")
    env["FCITX_ADDON_DIRS"] = str(modules[0].parent)
    env["XDG_DATA_DIRS"] = str(root / "usr/share")
    return root / "usr/bin/souxin-cloud"


@contextmanager
def process(args, home, env, **io):
    with subprocess.Popen(args, cwd=home, env=env, **io) as child:
        try:
            yield child
        finally:
            if child.poll() is None:
                child.terminate()
                try:
                    child.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    child.kill()


def verify_peer(conn, child):
    creds = conn.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, struct.calcsize("3i"))
    pid, uid, _ = struct.unpack("3i", creds)
    if pid != child.pid or uid != os.geteuid():
        raise RuntimeError("unexpected process on the test socket")


def line(conn, limit):
    with conn.makefile("rb") as stream:
        data = stream.readline(limit + 1)
    if not data.endswith(b"\n") or len(data) > limit:
        raise ValueError("incomplete or oversized message")
    return data


def forward_once(listener, client, bridge, remote, code):
    # No stored response, fallback or second lookup. The measured request
    # must come from the current plugin and reach this run's fresh daemon.
    conn, _ = listener.accept()
    with conn, socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as upstream:
        conn.settimeout(2)
        verify_peer(conn, client)
        request = line(conn, 65)
        if request != (code + "\n").encode("ascii"):
            raise RuntimeError("refusing to forward unexpected input")
        upstream.settimeout(4)
        upstream.connect(str(remote))
        verify_peer(upstream, bridge)
        start = time.monotonic()
        upstream.sendall(request)
        response = line(upstream, 3 * 192 + 3)  # two tabs and one newline
        elapsed = (time.monotonic() - start) * 1000
        if response == b"\n":
            raise RuntimeError("本次查询未返回云候选")
        fields = response[:-1].split(b"\t")
        if len(fields) > 3 or any(len(word) > 192 for word in fields):
            raise RuntimeError("服务返回的候选过多或过长")
        words = [word.decode("utf-8") for word in fields]
        if not all(HAN.fullmatch(word) for word in words):
            raise RuntimeError("服务返回的候选不是完整汉字")
        print(f"本次服务返回 {'、'.join(words)}，本地套接字往返 {elapsed:.0f} ms", flush=True)
        first, target = SAMPLES[code]
        if target is None:
            target = next((word for word in words if word != first), None)
        if target not in words:
            raise RuntimeError(f"实际返回中没有{target or '区别于本地首选的新词'}")
        conn.sendall(response)
        # The probe obtains its assertion value only after the actual reply
        # has traversed the proxy. Its third input line never feeds the IM.
        client.stdin.write(fields[words.index(target)] + b"\n")
        client.stdin.flush()


def exercise(driver, bridge, home, env, remote, code):
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as listener:
        listener.bind(str(home / SOCKET))
        listener.listen(1)
        listener.settimeout(5)
        first, target = SAMPLES[code]
        if target is not None:
            env = dict(env, SOUXIN_PROBE_TOP5="1")
        with process([driver, "probe"], home, env, stdin=subprocess.PIPE,
                     stdout=subprocess.PIPE) as client:
            client.stdin.write(f"{code}\n{first}\n".encode())
            client.stdin.flush()
            forward_once(listener, client, bridge, remote, code)
            out, _ = client.communicate(timeout=5)
            print(out.decode(), end="")
            if client.returncode or select.select([listener], [], [], 0)[0]:
                raise RuntimeError("候选排名、云标、单次请求或数字上屏检查未通过")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sample", choices=SAMPLES, default="jushenzhineng")
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    parser.add_argument("--dict", type=Path, required=True, help="已编译的本地周更词库")
    parser.add_argument("--deb", type=Path, help="临时解包并使用包内插件和云服务")
    args = parser.parse_args()
    build = args.build_dir.resolve()
    with isolated_profile(build) as (home, env):
        env.update(PATH="/usr/bin:/bin", PYTHONDONTWRITEBYTECODE="1")
        helper = stage(args.deb, home, env)
        driver = build / "fcitx_integration"
        if not os.access(helper, os.X_OK):
            raise ValueError(f"missing executable: {helper}")
        folder = home / "data/fcitx5/souxin/dictionaries"
        folder.mkdir(parents=True)
        shutil.copyfile(args.dict, folder / "weekly.dict")
        first, target = SAMPLES[args.sample]
        row = subprocess.check_output([driver, "rank-souxin"], env=env, cwd=home,
                                      input=args.sample + "\n", encoding="utf-8", timeout=5)
        local = row.rstrip("\n").split("\t")[:5]
        if local[0] != first:
            raise RuntimeError("本地首选不匹配，未发送查询。请核对词库。")
        if target is not None and target in local:
            raise RuntimeError("目标已在本地前五，未发送查询。请核对词库。")
        conf = home / "config/fcitx5/conf"
        conf.mkdir(exist_ok=True)
        (conf / "souxin.conf").write_text("EnableCloud=True\nLearning=False\n")
        runtime = home / "bridge"
        runtime.mkdir(mode=0o700)
        remote = runtime / SOCKET
        print(f"在线测试仅发送固定拼音 {args.sample}，使用 {helper}", flush=True)
        with process([helper, "serve"], home, dict(env, XDG_RUNTIME_DIR=str(runtime)),
                     stdin=subprocess.DEVNULL) as bridge:
            deadline = time.monotonic() + 5
            while not remote.is_socket():
                if bridge.poll() is not None or time.monotonic() >= deadline:
                    raise RuntimeError("云候选服务未就绪")
                time.sleep(0.02)
            exercise(driver, bridge, home, env, remote, args.sample)


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, RuntimeError, subprocess.SubprocessError) as exc:
        sys.exit(f"在线验证失败，{exc}")
