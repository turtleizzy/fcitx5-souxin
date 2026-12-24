#!/usr/bin/env python3
"""Load a staged DEB with a real Fcitx instance, without installing anything."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("deb", type=Path)
    parser.add_argument("--build-dir", type=Path, default=Path("build"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="souxin-package-") as tmp:
        root = Path(tmp)
        subprocess.run(["dpkg-deb", "--extract", args.deb.resolve(), root], check=True)
        version = subprocess.check_output(["dpkg-deb", "-f", args.deb.resolve(), "Version"],
                                          text=True).strip()
        addon = root / "usr/share/fcitx5/addon/souxin.conf"
        relay = root / "usr/bin/souxin-cloud"
        if (f"Version={version}" not in addon.read_text().splitlines() or
                f'VERSION = "{version}"' not in relay.read_text().splitlines()):
            raise ValueError("DEB, addon and cloud client versions do not match")
        modules = list(root.glob("usr/lib/**/fcitx5/libsouxin.so"))
        if len(modules) != 1:
            raise ValueError("expected exactly one Fcitx module")
        dynamic = subprocess.check_output(["readelf", "-d", modules[0]], text=True)
        if "RUNPATH" in dynamic or "RPATH" in dynamic:
            raise ValueError("packaged module must resolve system dependencies")
        for tool in ("souxin-dict", "souxin-cloud", "souxin-dict-gui", "souxin-punctuation"):
            path = root / "usr/bin" / tool
            if not os.access(path, os.X_OK):
                raise ValueError(f"{tool} not installed")
            subprocess.run([path, "--help"], check=True, stdout=subprocess.DEVNULL)
        if not (root / "usr/share/fcitx5/souxin/punctuation.tsv").is_file():
            raise ValueError("punctuation defaults not installed")
        units = root / "usr/lib/systemd/user"
        if ("ExecStart=/usr/bin/souxin-cloud serve" not in
                (units / "souxin-cloud.service").read_text() or
                "ListenStream=%t/souxin-sogou.sock" not in
                (units / "souxin-cloud.socket").read_text()):
            raise ValueError("cloud units do not match the packaged relay")
        (root / "addon").symlink_to(modules[0].parent)
        (root / "share").symlink_to(root / "usr/share")
        subprocess.run([sys.executable, Path(__file__).with_name("run_fcitx.py"),
                        args.build_dir.resolve() / "fcitx_integration", root], check=True)
        print("Staged Debian package passed")


if __name__ == "__main__":
    main()
