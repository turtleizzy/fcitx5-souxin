"""Check the CLI against a private D-Bus session and a throwaway Fcitx process."""
from pathlib import Path
import subprocess
import sys
from run_fcitx import isolated_profile


def run(build):
    cli = Path(__file__).resolve().parents[1] / "tools/souxin-dict"
    with isolated_profile(build) as (home, env):
        config = home / "config/fcitx5"
        (config / "conf").mkdir()
        env.pop("SKIP_FCITX_PATH")
        env["XDG_DATA_DIRS"] += ":/usr/share"
        triplet = subprocess.check_output(["dpkg-architecture", "-qDEB_HOST_MULTIARCH"],
                                          text=True).strip()
        env["FCITX_ADDON_DIRS"] += f":/usr/lib/{triplet}/fcitx5"
        code = r"""
set -eu
fcitx5 --disable=all --enable=keyboard,dbus,souxin --keep &
pid=$!
trap 'kill "$pid" 2>/dev/null || true' EXIT
gdbus wait --session --timeout 5 org.fcitx.Fcitx5
settings() {
    gdbus call --session --dest org.fcitx.Fcitx5 --object-path /controller \
        --method org.fcitx.Fcitx.Controller1.GetConfig fcitx://config/addon/souxin
}
settings | grep -F "'PageSize': <'5'>" > /dev/null
settings | grep -F "'PreferenceHalfLifeDays': <'30'>" > /dev/null
settings | grep -F '/souxin-dict-gui' > /dev/null
settings | grep -F '/souxin-punctuation' > /dev/null
settings | grep -F "'LeftShiftSwitch': <'True'>" > /dev/null
settings | grep -F "'FullWidth': <'False'>" > /dev/null
settings | grep -F "'EnableCloud': <'False'>" > /dev/null
printf 'PageSize=8\nPreferenceHalfLifeDays=14\nEnableCloud=True\nCloudCount=1\n' > "$XDG_CONFIG_HOME/fcitx5/conf/souxin.conf"
"$1" reload
settings | grep -F "'PageSize': <'8'>" > /dev/null
settings | grep -F "'PreferenceHalfLifeDays': <'14'>" > /dev/null
settings | grep -F "'EnableCloud': <'True'>" > /dev/null
settings | grep -F "'CloudCount': <'1'>" > /dev/null
fcitx5-remote -e
wait "$pid"
trap - EXIT
"""
        subprocess.run(["dbus-run-session", "--", "sh", "-c", code, "reload-test", cli],
                       cwd=home, env=env, check=True, timeout=15)


if __name__ == "__main__":
    run(Path(sys.argv[1] if len(sys.argv) > 1 else "build").resolve())
