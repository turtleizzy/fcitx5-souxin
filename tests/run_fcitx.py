"""Exercise the built Fcitx addon in disposable profiles, without a desktop."""

from contextlib import contextmanager
import os
from pathlib import Path
import select
import socket
import stat
import subprocess
import sys
import tempfile


@contextmanager
def isolated_profile(build_dir, engine="souxin"):
    with tempfile.TemporaryDirectory(prefix="souxin-test-") as tmp:
        home = Path(tmp)
        config = home / "config/fcitx5"
        config.mkdir(parents=True)
        # No inherited Fcitx paths, desktop display, DBus address, or profile.
        env = {
            "HOME": tmp,
            "SOUXIN_TEST_HOME": tmp,
            "PATH": os.environ.get("PATH", os.defpath),
            "LANG": "C.UTF-8",
            "XDG_CONFIG_HOME": str(home / "config"),
            "XDG_DATA_HOME": str(home / "data"),
            "XDG_CACHE_HOME": str(home / "cache"),
            "XDG_RUNTIME_DIR": tmp,
            "XDG_CONFIG_DIRS": str(home / "etc"),
            "XDG_DATA_DIRS": "/usr/share",
        }
        if engine == "souxin":
            env.update(XDG_DATA_DIRS=str(build_dir / "share"),
                       FCITX_ADDON_DIRS=str(build_dir / "addon"),
                       SKIP_FCITX_PATH="1")
        (config / "profile").write_text(
            f"[Groups/0]\nName=Test\nDefault Layout=us\nDefaultIM={engine}\n"
            f"[Groups/0/Items/0]\nName={engine}\n[GroupOrder]\n0=Test\n",
            encoding="utf-8",
        )
        # Exercise the addon's own privacy check even when Fcitx permits IMs
        # in password fields. Only this throwaway test profile is affected.
        (config / "config").write_text(
            "[Behavior]\nAllowInputMethodForPassword=True\n", encoding="utf-8")
        yield home, env


def serve_once(server, client, scenario, probe=None):
    conn, _ = server.accept()
    with conn:
        conn.settimeout(2)
        with conn.makefile("rb") as stream:
            code = probe[0] if probe else ("qianwen" if scenario == "imported" else "woaizhongguo")
            if stream.readline(256) != (code + "\n").encode("ascii"):
                raise AssertionError("unexpected cloud request")
        if scenario == "timeout":
            if conn.recv(1):
                raise AssertionError("unexpected second request")
            return
        if scenario == "stale":
            client.stdin.write(b"x")
            client.stdin.flush()
            if (not select.select([client.stdout], [], [], 3)[0]
                    or client.stdout.readline() != b"cancelled\n"):
                raise AssertionError("Escape did not run before the reply")
        try:
            candidate = probe[2] if probe else "我爱钟果"
            reply = {"malformed": b"bad\x00reply\n",
                     "invalid-tail": "我爱钟果\tbad\n".encode(),
                     "multiple": "我爱钟果\t我爱钟国\t我爱忠果\n".encode(),
                     "imported": "倩文\n".encode(),
                     "duplicate": "我爱中国\n".encode()}.get(scenario, (candidate + "\n").encode())
            conn.sendall(reply)
        except (BrokenPipeError, ConnectionResetError):
            if scenario != "stale":  # Early cancellation is fine.
                raise


def run_cloud(executable, scenario, home, env, probe=None):
    """Act as a local line-protocol service, never contacting a real provider."""
    if scenario != "disabled":
        conf = home / "config/fcitx5/conf"
        conf.mkdir()
        (conf / "souxin.conf").write_text("EnableCloud=True\n", encoding="utf-8")
    if scenario in ("shortcut", "shortcut-prefix"):
        settings = home / "config/fcitx5/souxin"
        settings.mkdir()
        (settings / "phrases.tsv").write_text("woaizhongguo\t离线短语\n", encoding="utf-8")
    if scenario == "imported":
        source = home / "dict.tsv"
        source.write_text("千问\tqian wen\t1\n", encoding="utf-8")
        tool = Path(__file__).resolve().parents[1] / "tools/souxin-dict"
        subprocess.run([tool, "import", source], check=True, env=env, cwd=home, timeout=10)
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as server:
        server.bind(str(home / "souxin-sogou.sock"))
        server.listen()
        server.settimeout(4)
        with subprocess.Popen([executable, scenario], env=env, cwd=home,
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE) as client:
            try:
                if probe:
                    client.stdin.write(("\n".join(probe) + "\n").encode())
                    client.stdin.flush()
                if scenario in ("cloud", "stale", "malformed", "duplicate", "timeout", "probe",
                                "multiple", "invalid-tail", "imported"):
                    serve_once(server, client, scenario, probe)
                if client.wait(timeout=5):
                    raise AssertionError(f"failed cloud scenario: {scenario} ({client.returncode})")
                if select.select([server], [], [], 0)[0]:
                    raise AssertionError(f"unexpected cloud connection: {scenario}")
                if probe:
                    print(client.stdout.read().decode(), end="")
            finally:
                if client.poll() is None:
                    client.kill()
    if not probe:
        if scenario == "multiple":
            (home / "config/fcitx5/conf/souxin.conf").write_text("EnableCloud=False\n")
            row = subprocess.check_output([executable, "rank-souxin"], cwd=home, env=env,
                                          input="woaizhongguo\n", encoding="utf-8", timeout=5)
            if row.split("\t")[0] != "我爱忠果":
                raise AssertionError("cloud choice not learned after restart")
        print(f"Fcitx integration passed ({scenario})")


def run_default(executable, home, env):
    subprocess.run([executable, "default"], env=env, cwd=home, check=True, timeout=20)
    saved = home / "data/fcitx5/souxin"
    if stat.S_IMODE(saved.stat().st_mode) != 0o700:
        raise AssertionError("incorrect permissions on the learning directory")
    for name in ("user.dict", "history", "corrections.tsv"):
        path = saved / name
        if stat.S_IMODE(path.stat().st_mode) != 0o600:
            raise AssertionError(f"incorrect permissions on {name}")
    corrections = (saved / "corrections.tsv").read_text(encoding="utf-8")
    entries = dict(line.split("\t", 1) for line in corrections.splitlines())
    if "tianqi" in entries or entries.get("nihao") != "你好":
        raise AssertionError("only completed segment choices should be pinned")
    learned = entries["shi"]
    subprocess.run([executable, "persisted"], env=env, cwd=home, check=True,
                   input=learned, encoding="utf-8", timeout=20)


def run_learning(executable, home, env):
    saved = home / "data/fcitx5/souxin"
    config = home / "config/fcitx5/conf/souxin.conf"
    config.parent.mkdir(exist_ok=True)

    def run(scenario):
        subprocess.run([executable, scenario], env=env, cwd=home, check=True, timeout=20)

    def check_files(learned):
        dictionary = subprocess.check_output(
            ["libime_pinyindict", "-d", saved / "user.dict", "-"],
            env=env, cwd=home, encoding="utf-8", timeout=5)
        history = subprocess.check_output(
            ["libime_history", saved / "history", "-"],
            env=env, cwd=home, encoding="utf-8", timeout=5)
        corrections = (saved / "corrections.tsv").read_text(encoding="utf-8")
        if (("世界苹果 shi'jie'ping'guo " in dictionary) != learned or
                ("世界苹果" in history) != learned or
                ("shijiepingguo\t世界苹果" in corrections) != learned):
            raise AssertionError("inconsistent saved learning data")

    run("terminal-segments")
    if any((saved / name).exists() for name in ("user.dict", "history", "corrections.tsv")):
        raise AssertionError("learned a segmented phrase in terminal input")
    for method in ("forget-key", "forget-menu"):
        run("learn-segments")
        check_files(True)
        config.write_text("Learning=False\n", encoding="utf-8")
        run("learning-disabled")
        check_files(True)
        config.write_text("Learning=True\n", encoding="utf-8")
        run(method)
        check_files(False)


def run_custom(executable, home, env):
    settings = home / "config/fcitx5/souxin"
    settings.mkdir()
    (settings / "phrases.tsv").write_text(
        "zdy\t自定义短语\ndz,2=备用地址\nnihao,2=备用文本\nnihao,3=你好\n", encoding="utf-8")
    (settings / "punctuation.tsv").write_text(
        ',\t、\n"\t『\t』\n', encoding="utf-8")
    dictionary = home / "test.tsv"
    dictionary.write_text("搜新霜桥\tsou xin shuang qiao\t5\n溪鞍\txi an\t0\n", encoding="utf-8")
    tool = Path(__file__).resolve().parents[1] / "tools/souxin-dict"
    subprocess.run([sys.executable, tool, "import", dictionary],
                   env=env, cwd=home, check=True, timeout=20)
    subprocess.run([executable, "custom"], env=env, cwd=home, check=True, timeout=20)


if __name__ == "__main__":
    executable = Path(sys.argv[1]).resolve()
    build_dir = Path(sys.argv[2]).resolve()
    if sys.argv[3:] == ["--cloud"]:
        for scenario in ("cloud", "stale", "malformed", "disabled", "terminal",
                         "email", "url", "short", "page", "shortcut", "shortcut-prefix",
                         "duplicate", "timeout", "multiple", "invalid-tail", "imported",
                         "focus-loss", "privacy-change", "english"):
            with isolated_profile(build_dir) as (home, env):
                run_cloud(executable, scenario, home, env)
    else:
        for check in (run_default, run_custom, run_learning):
            with isolated_profile(build_dir) as (home, env):
                check(executable, home, env)
