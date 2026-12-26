import os

HOME = os.path.expanduser("~")
CODE = os.path.dirname(os.path.abspath(__file__))
CONFIG = os.path.join(os.environ.get("XDG_CONFIG_HOME") or HOME + "/.config", "mouselogi", "config.ini")
AUTOSTART = os.path.join(os.environ.get("XDG_CONFIG_HOME") or HOME + "/.config", "autostart", "mouselogi.desktop")
NOTES = os.path.join(os.environ.get("XDG_DATA_HOME") or HOME + "/.local/share", "MouseLogiNotes")
RUNTIME = os.path.join(os.environ.get("XDG_RUNTIME_DIR") or "/tmp/mouselogi-%d" % os.getuid(), "mouselogi")
SOCKET = os.path.join(RUNTIME, "engine.sock")
FOCUS = os.path.join(RUNTIME, "focus")
LAUNCHER = [os.path.join(os.path.dirname(CODE), "mouselogi.sh")]


def prepare_runtime():
    os.makedirs(RUNTIME, mode=0o700, exist_ok=True)
    info = os.lstat(RUNTIME)
    if info.st_uid != os.getuid() or info.st_mode & 0o077:
        raise PermissionError("运行目录权限不安全：" + RUNTIME)
