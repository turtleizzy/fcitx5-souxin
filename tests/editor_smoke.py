"""Exercise both GTK editors under Xvfb with synthetic data and no session bus."""
import argparse
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import time
from unittest.mock import patch


def exercise():
    import gi
    gi.require_version("Gtk", "3.0")
    gi.require_version("Gdk", "3.0")
    from gi.repository import Gdk, Gio, GLib, Gtk

    root = Path(os.environ["SOUXIN_TEST_HOME"])
    Gtk.Settings.get_default().set_property("gtk-enable-tooltips", False)
    if root != Path.home() or root != Path.cwd() or not Path(os.environ["XAUTHORITY"]).is_relative_to(root):
        raise RuntimeError("missing isolated test directory")
    tools = Path(os.environ["SOUXIN_EDITORS"])
    if tools.parent == root / "stage/usr":
        theme = Gtk.IconTheme.get_default()
        for size in (16, 22, 24, 32, 48):
            icon = theme.lookup_icon("fcitx-souxin", size, Gtk.IconLookupFlags.NO_SVG)
            assert icon and Path(icon.get_filename()).is_relative_to(tools.parent / "share/icons")
            pixbuf = icon.load_icon()
            assert pixbuf.get_width() == pixbuf.get_height() == size
    snapshots = os.environ.get("SOUXIN_SCREENSHOTS")
    if snapshots:
        # Keep hover tooltips outside the editor windows on the private display.
        subprocess.run(["xdotool", "mousemove", "1270", "890"], check=True)

    def wait_for(ready):
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            if Gtk.events_pending():
                Gtk.main_iteration_do(False)
            elif ready():
                return
            time.sleep(.004)
        raise RuntimeError("GTK did not finish updating")

    def capture(window, name):
        if not snapshots:
            return
        deadline = time.monotonic() + .25
        wait_for(lambda: time.monotonic() > deadline)
        area = window.get_window()
        pixbuf = Gdk.pixbuf_get_from_window(area, 0, 0, area.get_width(), area.get_height())
        pixbuf.savev(str(Path(snapshots) / (name + ".png")), "png", [], [])

    dictionary = runpy.run_path(str(tools / "souxin-dict-gui"))
    manager = dictionary["Manager"]
    manager.__init__.__globals__.update(Gtk=Gtk, GLib=GLib)
    app = Gtk.Application(application_id="org.fcitx.Souxin.EditorTest",
                          flags=Gio.ApplicationFlags.NON_UNIQUE)
    app.register()
    store = dictionary["Store"]()
    with patch.object(store, "reload", return_value="词库已更新。"):
        gui = manager(app, store)
        assert gui.window.get_icon_name() == "fcitx-souxin"
        wait_for(lambda: not gui.busy)
        assert gui.spelling.get_property("im-module") == "gtk-im-context-simple"
        for name, code in [("搜新拼音", "sou xin pin yin"), ("城市漫步", "cheng shi man bu"),
                           ("手冲咖啡", "shou chong ka fei"), ("开源社区", "kai yuan she qu")]:
            gui.word.set_text(name)
            gui.spelling.set_text(code)
            gui.add.clicked()
            wait_for(lambda: not gui.busy)
        rows = gui.entries.get_model()
        assert len(rows) == 4
        capture(gui.window, "dictionary")
        gui.search.set_text("souxin")
        wait_for(lambda: len(rows) == 1)
        assert rows[0][0] == "搜新拼音"
        gui.entries.get_selection().select_path(0)
        with patch.object(gui, "message", return_value=False):
            gui.remove_word.clicked()
            assert len(gui.words) == 4
        with patch.object(gui, "message", return_value=True):
            gui.remove_word.clicked()
            wait_for(lambda: not gui.busy)
            assert len(gui.words) == 3
        gui.window.destroy()

    punctuation = runpy.run_path(str(tools / "souxin-punctuation"))
    doc = punctuation["Document"](punctuation["user_path"]())
    window, fields, apply = punctuation["editor"](Gtk, doc)
    assert window.get_icon_name() == "fcitx-souxin"
    window.show_all()
    assert fields[","][0].get_property("im-module") == "gtk-im-context-simple"
    fields['"'][0].set_text("『")
    fields['"'][1].set_text("』")
    fields[","][0].set_text("、")
    assert apply.get_sensitive()
    capture(window, "punctuation")
    with patch.dict(punctuation["editor"].__globals__, reload_engine=lambda: "已保存"):
        apply.clicked()
        assert doc.overrides == {'"': ("『", "』"), ",": ("、", "")}
        fields[","][2].clicked()
        apply.clicked()
        assert doc.overrides == {'"': ("『", "』")}
    window.destroy()
    print("GTK dictionary and punctuation editors passed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--deb", type=Path, help="test editors extracted from this package")
    parser.add_argument("--screenshots", type=Path, help="save synthetic example windows here")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="souxin-editors-") as tmp:
        home = Path(tmp)
        tools = Path(__file__).resolve().parents[1] / "tools"
        if args.deb:
            subprocess.run(["dpkg-deb", "--extract", args.deb.resolve(), home / "stage"], check=True)
            tools = home / "stage/usr/bin"
        env = dict(PATH="/usr/bin:/bin", HOME=tmp, SOUXIN_TEST_HOME=tmp, SOUXIN_EDITORS=str(tools),
                   TMPDIR=tmp, LANG="C.UTF-8", XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=str(home / "config"),
                   XDG_DATA_HOME=str(home / "data"), XDG_CACHE_HOME=str(home / "cache"),
                   GTK_IM_MODULE="gtk-im-context-simple", GDK_BACKEND="x11", GSETTINGS_BACKEND="memory",
                   NO_AT_BRIDGE="1", DBUS_SESSION_BUS_ADDRESS=f"unix:path={home}/unused")
        if args.deb:
            env["XDG_DATA_DIRS"] = f"{tools.parent}/share:/usr/share"
        if args.screenshots:
            args.screenshots.mkdir(parents=True, exist_ok=True)
            env["SOUXIN_SCREENSHOTS"] = str(args.screenshots.resolve())
        subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1280x900x24 -nolisten tcp",
                        "timeout", "25", "/usr/bin/python3", "-I", Path(__file__).resolve(),
                        "--xvfb"], env=env, cwd=home, check=True)


if __name__ == "__main__":
    if sys.argv[1:] == ["--xvfb"]:
        exercise()
    else:
        main()
