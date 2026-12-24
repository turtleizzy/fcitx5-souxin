"""Test the real GTK 3 IM module on a disposable X11 server and session bus."""

import argparse
import os
from pathlib import Path
import subprocess
import sys
import time

from run_fcitx import isolated_profile


def command(*args):
    return subprocess.check_output(args, text=True, timeout=5).strip()


def exercise(server):
    # Import GTK only in the Xvfb child. Never let it open the host display.
    import gi
    gi.require_version("Gtk", "3.0")
    gi.require_version("GdkX11", "3.0")
    from gi.repository import GdkX11, GLib, Gtk

    window = Gtk.Window(title="Souxin GTK 3 smoke test")
    entry = Gtk.Entry()
    preedits = []
    entry.connect("preedit-changed", lambda _, text: preedits.append(text))
    window.add(entry)
    window.show_all()
    entry.grab_focus()
    window.get_display().sync()
    xid = str(GdkX11.X11Window.get_xid(window.get_window()))

    def wait_for(condition, message):
        deadline = time.monotonic() + 4
        while time.monotonic() < deadline:
            GLib.MainContext.default().iteration(False)
            if condition():
                return
            time.sleep(0.005)
        raise AssertionError(f"{message}; entry={entry.get_text()!r}, preedit={preedits!r}")

    def keys(*names):
        if not entry.has_focus() or command("xdotool", "getwindowfocus") != xid:
            raise AssertionError("test entry lost focus")
        command("xdotool", "key", "--window", xid, "--delay", "35", *names)

    def activate():
        command("fcitx5-remote", "-s", "souxin")
        return command("fcitx5-remote", "-n") == "souxin"

    try:
        command("xdotool", "windowfocus", "--sync", xid)
        wait_for(entry.has_focus, "GTK window did not get focus")
        wait_for(activate, "IM did not activate")
        addon_dir = Path(os.environ["FCITX_ADDON_DIRS"].split(os.pathsep)[0])
        addon = (addon_dir / "libsouxin.so").resolve()
        if str(addon) not in Path(f"/proc/{server.pid}/maps").read_text():
            raise AssertionError("Fcitx did not load the plugin under test")
        if os.environ.get("SOUXIN_GTK_CLOUD"):
            # A synthetic example absent from the local top five on the test host.
            # Run the actual GTK main context while waiting for the network.
            code = "nihaolihuanying"
            keys(*code)
            wait_for(lambda: preedits and preedits[-1].replace(" ", "") == code,
                     "missing cloud test preedit")
            deadline = time.monotonic() + 1.1
            wait_for(lambda: time.monotonic() >= deadline, "GTK event loop blocked")
            keys("2")
            wait_for(lambda: entry.get_text() == "你好李焕英", "wrong cloud commit")
            print("GTK 3 + X11 + Sogou HTTPS passed:", entry.get_text())
            return
        keys("n", "i", "h", "a", "o")
        wait_for(lambda: preedits and preedits[-1].replace(" ", "") == "nihao",
                 "missing pinyin preedit")
        keys("space", "comma")
        wait_for(lambda: entry.get_text() == "你好，", "wrong space/comma commit")
        keys("s", "h", "i", "2")
        wait_for(lambda: entry.get_text() == "你好，时", "wrong numeric commit")
        entry.set_text("")
        keys("Shift_L", "a", "b", "c", "space", "comma")
        wait_for(lambda: entry.get_text() == "abc ,", "English half width")
        entry.set_text("")
        keys("Shift_L", "n", "i", "h", "a", "o", "space")
        wait_for(lambda: entry.get_text() == "你好", "Chinese")
        keys("ctrl+period", "comma", "ctrl+period", "comma")
        wait_for(lambda: entry.get_text() == "你好,，", "English and Chinese punctuation")
        keys("Shift_L+space", "2", "3", "space", "Shift_L+space", "4")
        wait_for(lambda: entry.get_text() == "你好,，２３　4", "Full and half width")
        keys("t", "i", "a", "n", "Shift_L", "q", "i", "space")
        wait_for(lambda: entry.get_text() == "你好,，２３　4tianqi ", "Commit raw")
        print("GTK 3 + X11 passed:", entry.get_text())
    finally:
        window.destroy()


def session():
    home = Path(os.environ["SOUXIN_TEST_HOME"])
    if (home != Path.cwd() or home != Path.home()
            or not Path(os.environ["XAUTHORITY"]).is_relative_to(home)
            or not os.environ["DISPLAY"].startswith(":")
            or not os.environ.get("DBUS_SESSION_BUS_ADDRESS")):
        raise RuntimeError("missing isolated Xvfb or D-Bus session")
    addons = "keyboard,dbus,dbusfrontend,classicui,xcb,souxin"
    server = subprocess.Popen(["fcitx5", "--keep", "--disable=all",
                               f"--enable={addons}", "--ui=classicui"])
    try:
        command("gdbus", "wait", "--session", "--timeout", "4", "org.fcitx.Fcitx5")
        exercise(server)
    finally:
        if server.poll() is None:
            try:
                command("fcitx5-remote", "-e")
                server.wait(timeout=2)
            except subprocess.SubprocessError:
                if server.poll() is None:
                    server.kill()
                    server.wait()


def run(build, cloud):
    if not (build / "addon/libsouxin.so").is_file():
        raise RuntimeError("build libsouxin.so before running this test")
    with isolated_profile(build) as (home, env):
        (home / "config/fcitx5/profile").write_text(
            "[Groups/0]\nName=Test\nDefault Layout=us\nDefaultIM=souxin\n"
            "[Groups/0/Items/0]\nName=keyboard-us\n"
            "[Groups/0/Items/1]\nName=souxin\n[GroupOrder]\n0=Test\n",
            encoding="utf-8",
        )
        (home / "config/fcitx5/config").write_text("[Hotkey/AltTriggerKeys]\n0=Shift+Shift_R\n")
        env.pop("SKIP_FCITX_PATH")
        env["XDG_DATA_DIRS"] += ":/usr/share"
        env.update(PATH="/usr/bin:/bin", TMPDIR=str(home), GDK_BACKEND="x11",
                   GTK_IM_MODULE="fcitx", GSETTINGS_BACKEND="memory", NO_AT_BRIDGE="1",
                   DBUS_SYSTEM_BUS_ADDRESS=f"unix:path={home}/unused-system-bus")
        libdir = subprocess.check_output(
            ["pkg-config", "--variable=libdir", "Fcitx5Core"], env=env, text=True).strip()
        env["FCITX_ADDON_DIRS"] += f":{libdir}/fcitx5"
        # No service directories, so the private bus cannot autostart portals.
        bus = home / "bus.conf"
        bus.write_text(
            '<busconfig><type>session</type><listen>unix:tmpdir=/tmp</listen>'
            '<auth>EXTERNAL</auth><policy context="default"><allow own="*"/>'
            '<allow send_destination="*"/><allow receive_sender="*"/>'
            '</policy></busconfig>', encoding="utf-8")
        cmd = [
            "dbus-run-session", f"--config-file={bus}", "--", "xvfb-run", "-a", "-n", "200",
            "-s", "-screen 0 1024x768x24 -nolisten tcp",
            "timeout", "30", "/usr/bin/python3", "-B", Path(__file__).resolve(), "--xvfb",
        ]
        if not cloud:
            subprocess.run(cmd, cwd=home, env=env, check=True)
            return
        conf = home / "config/fcitx5/conf"
        conf.mkdir()
        (conf / "souxin.conf").write_text("EnableCloud=True\nLearning=False\n")
        env["SOUXIN_GTK_CLOUD"] = "1"
        sock = home / "souxin-sogou.sock"
        relay = Path(__file__).resolve().parents[1] / "tools/souxin-cloud"
        with subprocess.Popen(["systemd-socket-activate", "--listen", sock, "-E", "XDG_RUNTIME_DIR",
                               relay, "serve"], cwd=home, env=env) as process:
            try:
                subprocess.run(cmd, cwd=home, env=env, check=True)
                if process.poll() is not None or not sock.is_socket():
                    raise AssertionError("relay exited")
            finally:
                if process.poll() is None:
                    process.terminate()


if __name__ == "__main__":
    if sys.argv[1:] == ["--xvfb"]:
        session()
    else:
        parser = argparse.ArgumentParser(description=__doc__)
        parser.add_argument("build", nargs="?", type=Path, default=Path("build"))
        parser.add_argument("--cloud", action="store_true",
                            help="send synthetic nihaolihuanying input to Sogou over HTTPS")
        args = parser.parse_args()
        run(args.build.resolve(), args.cloud)
