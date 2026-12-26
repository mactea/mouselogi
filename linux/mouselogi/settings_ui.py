"""中文设置窗口。"""
import os
import re
import subprocess
import threading
import time

import gi

gi.require_version("Gtk", "4.0")
gi.require_version("Adw", "1")
from gi.repository import Adw, Gio, GLib, Gtk  # noqa: E402

from . import config as cfg  # noqa: E402
from . import paths, temperature  # noqa: E402
from .client import ask  # noqa: E402

EXTENSION = "focus@mouselogi.io"
CHOICES = [
    ("后退", "Alt+Left"), ("前进", "Alt+Right"), ("复制", "Ctrl+C"), ("粘贴", "Ctrl+V"), ("撤销", "Ctrl+Z"),
    ("全选", "Ctrl+A"), ("保存", "Ctrl+S"), ("截图", "PrintScreen"), ("显示桌面", "Win+D"),
    ("显示所有窗口", "Win"), ("切换窗口", "Alt+Tab"), ("关闭标签页", "Ctrl+W"),
    ("重新打开标签页", "Ctrl+Shift+T"), ("上一个标签页", "Ctrl+Shift+Tab"), ("下一个标签页", "Ctrl+Tab"),
    ("音量增大", "VolumeUp"), ("音量减小", "VolumeDown"), ("静音", "Mute"), ("播放或暂停", "PlayPause"),
    ("向左滚动", "WheelLeft"), ("向右滚动", "WheelRight"), ("打开或收起写字板", "ToggleNotes"),
    ("恢复鼠标原来的功能", "Off"),
]


def shortcut_label(label):
    if not label:
        return "鼠标原来的功能"
    for name, value in CHOICES:
        if value.lower() == label.lower():
            return name
    return label


def enable_app_rules():
    """「只在某个程序中生效」需要 GNOME 扩展告知当前程序。返回要提示用户的话。"""
    if os.path.exists(paths.FOCUS):
        return ""
    source = Gio.SettingsSchemaSource.get_default()
    if "GNOME" not in os.environ.get("XDG_CURRENT_DESKTOP", "") or not source.lookup("org.gnome.shell", True):
        return "已保存，但当前桌面不支持按程序区分，这一项不会生效"
    settings = Gio.Settings.new("org.gnome.shell")
    enabled = settings.get_strv("enabled-extensions")
    if EXTENSION not in enabled:
        settings.set_strv("enabled-extensions", enabled + [EXTENSION])
        Gio.Settings.sync()
    return "已保存。请注销电脑再重新登录一次，这一项才会生效"


def autostart_enabled():
    return os.path.exists(paths.AUTOSTART)


def set_autostart(enabled):
    if enabled:
        os.makedirs(os.path.dirname(paths.AUTOSTART), exist_ok=True)
        command = '"%s" --background' % re.sub(r'(["\\$`])', r"\\\1", paths.LAUNCHER[0]).replace("%", "%%")
        with open(paths.AUTOSTART, "w", encoding="utf-8") as target:
            target.write("[Desktop Entry]\nType=Application\nName=MouseLogi\nExec=%s\nIcon=mouselogi\n"
                         "X-GNOME-Autostart-enabled=true\n" % command)
    elif autostart_enabled():
        os.unlink(paths.AUTOSTART)


class Window(Adw.ApplicationWindow):
    def __init__(self, app):
        super().__init__(application=app, title="MouseLogi 鼠标设置", default_width=620, default_height=820)
        self.devices, self.config, self.learning, self.loading = None, cfg.Config(), False, False
        self.scopes, self.buttons, self.rows, self.stamp = [], [], [], None
        self.heat, self.heat_at = "", -100
        self.toasts = Adw.ToastOverlay()
        view, header = Adw.ToolbarView(), Adw.HeaderBar()
        notes = Gtk.Button(label="写字板")
        notes.connect("clicked", lambda *_: subprocess.Popen(paths.LAUNCHER + ["--notes"], start_new_session=True))
        header.pack_start(notes)
        view.add_top_bar(header)
        page = Adw.PreferencesPage()
        self.toasts.set_child(page)
        view.set_content(self.toasts)
        self.set_content(view)

        group = Adw.PreferencesGroup()
        page.add(group)
        self.switch = Adw.SwitchRow(title="启用鼠标按键", subtitle="正在连接后台…")
        self.switch.connect("notify::active", self.on_pause)
        group.add(self.switch)
        self.autostart = Adw.SwitchRow(title="开机自动启动", active=autostart_enabled())
        self.autostart.connect("notify::active", self.on_autostart)
        group.add(self.autostart)
        self.mice = Adw.PreferencesGroup(title="鼠标")
        page.add(self.mice)

        group = Adw.PreferencesGroup(title="设置按键", description="先点「识别按键」，再按一下想设置的鼠标按键。")
        page.add(group)
        self.learn = Adw.ActionRow(title="想设置哪个键？")
        self.learn_button = Gtk.Button(label="识别按键", valign=Gtk.Align.CENTER, css_classes=["suggested-action"])
        self.learn_button.connect("clicked", self.on_learn)
        self.learn.add_suffix(self.learn_button)
        group.add(self.learn)
        self.button = Adw.ComboRow(title="鼠标按键")
        self.action = Adw.ComboRow(title="怎么按", model=Gtk.StringList.new(cfg.ACTION_LABELS))
        self.choice = Adw.ComboRow(title="要做什么", model=Gtk.StringList.new(
            [name for name, _ in CHOICES] + ["自己输入快捷键…"]))
        self.custom = Adw.EntryRow(title="快捷键，例如 Ctrl+Shift+P", visible=False)
        self.scope = Adw.ComboRow(title="在哪里生效", enable_search=True,
                                  expression=Gtk.PropertyExpression.new(Gtk.StringObject, None, "string"))
        self.scope.set_search_match_mode(Gtk.StringFilterMatchMode.SUBSTRING)
        self.button.connect("notify::selected", self.on_button)
        self.choice.connect("notify::selected", lambda *_: self.custom.set_visible(
            self.choice.get_selected() == len(CHOICES)))
        for row in (self.button, self.action, self.choice, self.custom, self.scope):
            group.add(row)
        save = Gtk.Button(label="保存设置", halign=Gtk.Align.END, margin_top=12,
                          css_classes=["suggested-action", "pill"])
        save.connect("clicked", self.on_save)
        group.add(save)
        self.rules = Adw.PreferencesGroup(title="已有设置")
        page.add(self.rules)

        self.set_buttons([])
        self.set_scopes({})
        self.reload()
        self.poll()
        GLib.timeout_add(1500, self.poll)

    # ---- 列表 ----
    def set_buttons(self, extra, selected=None):
        selected = selected if selected is not None else (
            self.buttons[self.button.get_selected()] if self.buttons else cfg.X1)
        self.buttons = list(range(8)) + sorted(set(extra) | ({selected} if selected >= 8 else set()))
        self.button.set_model(Gtk.StringList.new([cfg.button_label(b) for b in self.buttons]))
        self.button.set_selected(self.buttons.index(selected))

    def set_scopes(self, mice, selected=None):
        selected = selected or (self.scopes[self.scope.get_selected()][0] if self.scopes else "global")
        self.scopes = [("global", "所有程序、所有鼠标")]
        self.scopes += [("mouse:" + identity, "只在鼠标：" + name) for identity, name in mice.items()]
        seen = set()
        for app in sorted(Gio.AppInfo.get_all(), key=lambda a: a.get_display_name().lower()):
            identity = cfg.app_name(app.get_id() or "")
            if app.should_show() and identity and identity not in seen and "[" not in identity:
                seen.add(identity)
                self.scopes.append(("app:" + identity, "只在程序：" + app.get_display_name()))
        names = [scope for scope, _ in self.scopes]
        self.scope.set_model(Gtk.StringList.new([label for _, label in self.scopes]))
        self.scope.set_selected(names.index(selected) if selected in names else 0)

    def scope_label(self, rule):
        for scope, label in self.scopes:
            if scope == ("mouse:" + rule.device if rule.device else "app:" + rule.app if rule.app else "global"):
                return label
        return "只在鼠标：" + rule.device if rule.device else "只在程序：" + rule.app

    def reload(self):
        try:
            text = cfg.read(paths.CONFIG)
            if text is None:
                cfg.save(paths.CONFIG, None, cfg.DEFAULT)
                text = cfg.DEFAULT
            self.config = cfg.Config(text)
        except (OSError, cfg.ConfigError) as error:
            self.toast(str(error))
            return
        self.stamp = text
        for row in self.rows:
            self.rules.remove(row)
        self.rows = []
        for rule in self.config.rules:
            row = Adw.ActionRow(title="%s · %s" % (cfg.button_label(rule.button), cfg.ACTION_LABELS[rule.action]),
                                subtitle=self.scope_label(rule), use_markup=False)
            row.add_suffix(Gtk.Label(label=shortcut_label(rule.shortcut.label)))
            remove = Gtk.Button(icon_name="user-trash-symbolic", valign=Gtk.Align.CENTER, css_classes=["flat"],
                                tooltip_text="移除这一项")
            remove.connect("clicked", self.on_remove, rule)
            row.add_suffix(remove)
            self.rules.add(row)
            self.rows.append(row)
        self.rules.set_description(None if self.rows else "还没有设置。")

    def toast(self, text):
        self.toasts.add_toast(Adw.Toast(title=GLib.markup_escape_text(text), timeout=4))

    # ---- 后台状态 ----
    def poll(self):
        if self.is_visible() or self.devices is None:
            self.query("status")
            try:
                if cfg.read(paths.CONFIG) != self.stamp:
                    self.reload()
            except (OSError, cfg.ConfigError):
                pass
        return True

    def query(self, command):
        def work():
            try:
                status = ask(command)
            except OSError:
                status = None
            if time.monotonic() - self.heat_at > 10:  # 读取温度会唤醒硬盘和显卡，不宜频繁。
                self.heat_at, self.heat = time.monotonic(), temperature.read()
            GLib.idle_add(self.show_status, status, self.heat)
        threading.Thread(target=work, daemon=True).start()

    def show_status(self, status, readings):
        self.loading = True
        self.switch.set_sensitive(status is not None)
        if status is None:
            self.switch.set_subtitle("后台没有运行，请重新打开 MouseLogi")
        else:
            self.switch.set_active(not status["paused"])
            self.switch.set_subtitle(GLib.markup_escape_text(status["text"]))
        self.loading = False
        self.mice.set_description(readings or None)
        devices = status["devices"] if status else []
        if devices != self.devices:
            for row in getattr(self, "mouse_rows", []):
                self.mice.remove(row)
            self.mouse_rows = []
            for device in devices:
                state = "电量 " + device["battery"] if device["battery"] else "未提供电量"
                row = Adw.ActionRow(title=device["name"], subtitle=state, use_markup=False)
                row.add_suffix(Gtk.Label(label="正在使用" if device["active"] else "未设置", css_classes=["dim-label"]))
                self.mice.add(row)
                self.mouse_rows.append(row)
            if not devices:
                row = Adw.ActionRow(title="没有找到鼠标", subtitle="请插上或重新连接鼠标")
                self.mice.add(row)
                self.mouse_rows.append(row)
            mice = {d["id"]: d["name"] for d in devices}
            if self.devices is None or mice != {d["id"]: d["name"] for d in self.devices}:
                special = any(d["special"] for d in devices)
                self.set_buttons([cfg.CID_BASE + 0xC3] if special else [])
                self.set_scopes(mice)
                self.reload()
            self.devices = devices
        return False

    def on_pause(self, *_):
        if not self.loading:
            self.query("resume" if self.switch.get_active() else "pause")

    def on_autostart(self, *_):
        try:
            set_autostart(self.autostart.get_active())
        except OSError as error:
            self.toast("无法修改开机启动：%s" % error.strerror)

    # ---- 编辑 ----
    def on_button(self, *_):
        index = self.button.get_selected()
        if index < len(self.buttons):
            wheel = cfg.WHEEL_UP <= self.buttons[index] <= cfg.SIDE_PAIR
            if wheel:
                self.action.set_selected(cfg.TAP)
            self.action.set_sensitive(not wheel)

    def on_learn(self, *_):
        if self.learning:
            return
        self.learning = True
        self.learn_button.set_sensitive(False)
        self.learn.set_title("现在按一下鼠标按键…")
        self.learn.set_subtitle("可以按侧键、中键或滚动滚轮，12 秒内有效")

        def work():
            try:
                answer = ask("learn", 15)
            except OSError:
                answer = {}
            GLib.idle_add(self.learned, answer)
        threading.Thread(target=work, daemon=True).start()

    def learned(self, answer):
        self.learning = False
        self.learn_button.set_sensitive(True)
        name = answer.get("button")
        if name:
            button, _ = cfg.parse_button(name)
            self.set_buttons([b for b in self.buttons if b >= 8], button)
            self.action.set_selected(cfg.TAP)
            if button >= cfg.CID_BASE:
                self.set_scopes({d["id"]: d["name"] for d in self.devices or []}, "mouse:" + answer["device"])
            self.learn.set_title("已识别：" + cfg.button_label(button))
            self.learn.set_subtitle("请在下面选择要做什么，再点「保存设置」")
        else:
            self.learn.set_title("没有识别到按键")
            self.learn.set_subtitle("可以再试一次，或直接在下面选择")
        return False

    def on_save(self, *_):
        index = self.choice.get_selected()
        value = CHOICES[index][1] if index < len(CHOICES) else self.custom.get_text().strip()
        name = cfg.button_name(self.buttons[self.button.get_selected()], self.action.get_selected())
        try:
            cfg.parse_shortcut(value)
        except cfg.ConfigError:
            self.toast("快捷键写法不对，例如 Ctrl+Shift+P")
            return
        scope = self.scopes[self.scope.get_selected()][0]
        message = enable_app_rules() if scope.startswith("app:") else ""
        self.store(self.config.edited(scope, name, value), message or "已保存，现在就能用")

    def on_remove(self, _, rule):
        self.store(self.config.removed(rule), "已移除")

    def store(self, text, message):
        try:
            cfg.Config(text)
            cfg.save(paths.CONFIG, self.config.text, text)
        except (OSError, cfg.ConfigError) as error:
            self.toast(str(error))
        else:
            self.query("reload")
            self.toast(message)
        self.reload()


def main():
    app = Adw.Application(application_id="io.mouselogi.Settings")

    def activate(*_):
        window = app.get_active_window() or Window(app)
        window.present()
    app.connect("activate", activate)
    GLib.set_prgname("io.mouselogi.Settings")
    return app.run([])
