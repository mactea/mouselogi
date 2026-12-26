"""设置窗口使用的配置读写。按键后台用 src/config.h 解析同一文件，两边规则必须一致。"""
import os
import re
import tempfile

LIMIT = 1024 * 1024
X1, X2, MIDDLE, WHEEL_UP, WHEEL_DOWN, WHEEL_LEFT, WHEEL_RIGHT, SIDE_PAIR = range(8)
CID_BASE, MEDIA_BASE, BTN_BASE = 0x10000, 0x20000, 0x30000
TAP, HOLD, DOUBLE, LEFT, RIGHT, UP, DOWN = range(7)
ACTIONS = ["", "Hold", "Double", "Left", "Right", "Up", "Down"]
ACTION_LABELS = ["单击", "长按", "双击", "按住向左移动", "按住向右移动", "按住向上移动", "按住向下移动"]
BUTTONS = ["XButton1", "XButton2", "MButton", "WheelUp", "WheelDown", "WheelLeft", "WheelRight",
           "XButton1+XButton2"]
BUTTON_LABELS = ["后侧键", "前侧键", "滚轮中键", "向上滚动", "向下滚动", "向左滚动", "向右滚动", "前后侧键同时按"]
CID_LABELS = {0x53: "罗技后退键", 0x56: "罗技前进键", 0xC3: "罗技手势键"}

DEFAULT = """# MouseLogi
# 保存后自动生效。平时请用设置窗口修改，不需要编辑此文件。
XButton1 = Alt+Left
XButton2 = Alt+Right
"""

ALIASES = {}
for _index, _names in enumerate((
        "X1 XBUTTON1 BACK THUMBBACK", "X2 XBUTTON2 FORWARD THUMBFORWARD", "MBUTTON MIDDLE MIDDLEBUTTON",
        "WHEELUP", "WHEELDOWN", "WHEELLEFT HWHEELLEFT", "WHEELRIGHT HWHEELRIGHT",
        "XBUTTON1+XBUTTON2 XBUTTON2+XBUTTON1 X1+X2 X2+X1")):
    for _name in _names.split():
        ALIASES[_name] = _index

MODIFIERS = {
    "CTRL": "CTRL", "CONTROL": "CTRL", "SHIFT": "SHIFT", "ALT": "ALT", "MENU": "ALT", "LEFTALT": "ALT", "LALT": "ALT",
    "RIGHTALT": "ALTGR", "RALT": "ALTGR", "ALTGR": "ALTGR",
    "WIN": "WIN", "WINDOWS": "WIN", "CMD": "WIN", "COMMAND": "WIN", "SUPER": "WIN",
}
KEYS = set("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") | {"F%d" % n for n in range(1, 25)} | set("""
    BACKSPACE BACK TAB ENTER RETURN ESC ESCAPE SPACE PAGEUP PGUP PAGEDOWN PGDN END HOME LEFT UP RIGHT DOWN
    INSERT INS DELETE DEL PLUS MINUS COMMA PERIOD SLASH SEMICOLON QUOTE BACKTICK LBRACKET RBRACKET BACKSLASH
    PRINTSCREEN PRINT VOLUMEUP VOLUMEDOWN MUTE PLAYPAUSE NEXTTRACK PREVTRACK""".split())


class ConfigError(ValueError):
    pass


def token(text):
    return re.sub(r"[\s_-]", "", text).upper()


class Shortcut:
    """label 为空表示 Off，即恢复鼠标原来的功能。"""

    def __init__(self, label="", keys=(), wheel=None, notes=False):
        self.label, self.keys, self.wheel, self.notes = label, tuple(keys), wheel, notes

    def __bool__(self):
        return bool(self.label)


def parse_shortcut(text):
    name, label = token(text), text.strip()
    if name == "OFF":
        return Shortcut()
    if name == "TOGGLENOTES":
        return Shortcut("ToggleNotes", notes=True)
    if WHEEL_UP <= ALIASES.get(name, -1) <= WHEEL_RIGHT:
        return Shortcut(label, wheel=ALIASES[name])
    modifiers, keys = [], []
    for part in map(token, text.split("+")):
        if part in MODIFIERS:
            if MODIFIERS[part] not in modifiers:
                modifiers.append(MODIFIERS[part])
        elif part in KEYS:
            keys.append(part)
        else:
            raise ConfigError("的快捷键无法识别")
    if len(modifiers) + len(keys) > 16:
        raise ConfigError("的快捷键过长")
    return Shortcut(label, modifiers + keys)


def _hex(text):
    if re.fullmatch(r"[0-9A-F]{1,4}", text) and int(text, 16):
        return int(text, 16)
    raise ConfigError("的鼠标按键无法识别")


def parse_button(text):
    name, dot, suffix = text.partition(".")
    action = TAP
    if dot:
        names = [token(a) for a in ACTIONS]
        if not token(suffix) or token(suffix) not in names:
            raise ConfigError("的鼠标按键无法识别")
        action = names.index(token(suffix))
    name = token(name)
    if name in ALIASES:
        button = ALIASES[name]
        if button >= WHEEL_UP and action != TAP:
            raise ConfigError("的滚轮和组合键只支持单击")
        return button, action
    if name.startswith("MEDIA"):
        return MEDIA_BASE + _hex(name[5:]), action
    if name.startswith("BUTTON"):
        return BTN_BASE + _hex(name[6:]), action
    special = {"LOGIBACK": 0x53, "LOGIFORWARD": 0x56, "LOGIGESTURE": 0xC3, "GESTURE": 0xC3}
    if name in special:
        return CID_BASE + special[name], action
    for prefix in ("CID", "HID", "LOGI", "C"):
        if name.startswith(prefix):
            return CID_BASE + _hex(name[len(prefix):]), action
    raise ConfigError("的鼠标按键无法识别")


def button_name(button, action=TAP):
    if button < CID_BASE:
        name = BUTTONS[button]
    else:
        base, prefix = ((BTN_BASE, "Button") if button >= BTN_BASE else
                        (MEDIA_BASE, "Media") if button >= MEDIA_BASE else (CID_BASE, "CID"))
        name = "%s%04X" % (prefix, button - base)
    return name + ("." + ACTIONS[action] if action else "")


def button_label(button):
    if button < CID_BASE:
        return BUTTON_LABELS[button]
    if button < MEDIA_BASE and button - CID_BASE in CID_LABELS:
        return CID_LABELS[button - CID_BASE]
    prefix = "其他按键 " if button >= BTN_BASE else "多媒体键 " if button >= MEDIA_BASE else "罗技特殊键 "
    return prefix + button_name(button)


def app_name(text):
    """统一程序名。Windows 配置里的 chrome.exe 在这里等同于 chrome。"""
    name = text.strip().lower()
    for suffix in (".desktop", ".exe"):
        name = name.removesuffix(suffix)
    return name


def parse_section(text):
    """返回 (鼠标 ID, 程序名)，全局分组两项都为空。"""
    if token(text) in ("GLOBAL", "DEFAULT", "ALL"):
        return "", ""
    if text[:4].lower() == "app:":
        app = app_name(text[4:])
        if not app or re.search(r"[\\/\[\]:]", app):
            raise ConfigError("需要程序名称，例如 firefox")
        return "", app
    match = re.fullmatch(r"(?:(?:mouse|device|id)\s*[:=\s]\s*)?([0-9a-f:\s_-]+)", text, re.I)
    device = re.sub(r"[^0-9A-F]", "", match[1].upper())[-12:] if match else ""
    if len(device) < 6:
        raise ConfigError("的分组名称无法识别")
    return device, ""


class Rule:
    def __init__(self, device, app, button, action, shortcut, start, end):
        self.device, self.app, self.button, self.action = device, app, button, action
        self.shortcut, self.start, self.end = shortcut, start, end


class Config:
    def __init__(self, text=""):
        self.text, self.rules = text, []
        device = app = ""
        position = 0
        for number, raw in enumerate(re.split(r"(?<=\n)|(?<=\r)(?!\n)", text), 1):
            start, position = position, position + len(raw)
            body = raw.rstrip("\r\n")
            if number == 1 and body.startswith("\ufeff"):
                body, start = body[1:], start + 1
            line = body.strip()
            if not line or line[0] in "#;":
                continue
            try:
                if line[0] == "[" and line[-1] == "]":
                    device, app = parse_section(line[1:-1].strip())
                    continue
                name, equals, value = line.partition("=")
                if not equals:
                    raise ConfigError("的鼠标按键无法识别")
                button, action = parse_button(name)
                shortcut = parse_shortcut(value)
            except ConfigError as error:
                raise ConfigError("配置第 %d 行%s" % (number, error)) from None
            self.rules.append(Rule(device, app, button, action, shortcut, start, start + len(body)))

    def edited(self, section, name, value):
        button, action = parse_button(name)
        device, app = parse_section(section)
        entry = "%s = %s" % (name, value)
        for rule in reversed(self.rules):
            if (rule.device, rule.app, rule.button, rule.action) == (device, app, button, action):
                return self.text[:rule.start] + entry + self.text[rule.end:]
        newline = "\r\n" if "\r\n" in self.text else "\n"
        return newline.join((self.text, "[%s]" % section, entry, ""))

    def removed(self, rule):
        return self.text[:rule.start] + "# " + self.text[rule.start:]


def read(path):
    """文件不存在时返回 None。"""
    try:
        with open(path, "rb") as source:
            data = source.read(LIMIT + 1)
    except FileNotFoundError:
        return None
    if len(data) > LIMIT or b"\0" in data:
        raise ConfigError("文件过大或格式不正确")
    try:
        return data.decode("utf-8")
    except UnicodeDecodeError:
        raise ConfigError("文件不是 UTF-8 文本") from None


def save(path, baseline, text):
    """原子替换。baseline 是上次读到的内容，期间被别的程序改过就拒绝覆盖。"""
    data = text.encode("utf-8")
    if len(data) > LIMIT or b"\0" in data:
        raise ConfigError("内容超过 1 MiB 或包含无效字符")
    folder = os.path.dirname(path)
    os.makedirs(folder, mode=0o700, exist_ok=True)
    handle, temporary = tempfile.mkstemp(dir=folder, prefix=".saving-")
    try:
        with os.fdopen(handle, "wb") as target:
            target.write(data)
            target.flush()
            os.fsync(target.fileno())
        if read(path) != baseline:
            raise ConfigError("文件刚被其他程序修改，请重试")
        os.replace(temporary, path)
    except BaseException:
        os.unlink(temporary)
        raise
