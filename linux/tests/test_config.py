import os
import random
import subprocess
import sys
import tempfile
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)
from mouselogi import config as c


class ConfigTest(unittest.TestCase):
    TEXT = ("\ufeff# header\r\nXButton1=Alt+Left\r\n[mouse:111111111111]\nMButton=Ctrl+A\nCID0053=Ctrl+A\n"
            "[device:222222222222]\nMButton=Ctrl+B\n[app:chrome.exe]\nCID0053=Ctrl+T\nMButton=Off\n")

    def test_edit_keeps_other_lines(self):
        config = c.Config(self.TEXT)
        for rule in config.rules:
            self.assertEqual(c.Config(config.text[rule.start:rule.end]).rules[0].button, rule.button)
        text = config.edited("global", "XButton1", "Ctrl+C")
        self.assertEqual(text, self.TEXT.replace("Alt+Left", "Ctrl+C").replace("XButton1=", "XButton1 = "))
        text = config.edited("app:firefox", "XButton1.Hold", "Ctrl+W")
        rule = c.Config(text).rules[-1]
        self.assertEqual((rule.app, rule.button, rule.action, rule.shortcut.label), ("firefox", c.X1, c.HOLD, "Ctrl+W"))
        text = config.removed(config.rules[0])
        self.assertIn("# XButton1=Alt+Left\r\n", text)
        self.assertEqual(len(c.Config(text).rules), len(config.rules) - 1)

    def test_errors(self):
        for text in ("X1=Ctrl++", "WheelDown.Hold=Ctrl+C", "CID0000=A", "MediaFFFFF=A", "X1", "[app:a/b]\nX1=A",
                     "[bad name]", "X1.=A", "Media00E9=Ctrl+WheelRight", "X1=F25"):
            with self.assertRaises(c.ConfigError, msg=text):
                c.Config(text)
        with self.assertRaisesRegex(c.ConfigError, "第 3 行"):
            c.Config("\n\nX1=Nope")

    def test_windows_sample(self):
        root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
        with open(os.path.join(root, "config.ini.sample"), encoding="utf-8") as source:
            text = source.read()
        self.assertEqual(len(c.Config(text).rules), 2)
        lines = [line[2:] if line.startswith("# ") and ("=" in line or "[" in line) else line
                 for line in text.splitlines()]
        self.assertGreater(len(c.Config("\n".join(lines)).rules), 12)

    def test_names_round_trip(self):
        for name in c.BUTTONS + ["CID00C3", "Media00E9", "Button0117"]:
            self.assertEqual(c.button_name(*c.parse_button(name)), name)


class NativeTest(unittest.TestCase):
    """C 后台与设置窗口必须对同一份配置得出相同结论。"""

    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.folder.cleanup)
        subprocess.run([ROOT + "/src/build.sh", cls.folder.name], check=True)

    def native(self, text):
        path = self.folder.name + "/config.ini"
        with open(path, "w", encoding="utf-8", newline="") as target:
            target.write(text)
        result = subprocess.run([self.folder.name + "/mouselogi-engine", "--dump", path], capture_output=True, text=True)
        return result.returncode, result.stdout

    def test_same_result(self):
        with open(os.path.dirname(ROOT) + "/config.ini.sample", encoding="utf-8") as source:
            sample = source.read()
        keys = "\n".join("X1 = Ctrl+" + key for key in sorted(c.KEYS) + sorted(c.MODIFIERS))
        lines = ["X1=A", "X1 . hold = ctrl + shift+p", "x_button-1=win", "X2=Ctrl++", "WheelUp=WheelLeft", "WheelUp.Hold=A",
                 "Media00E9=Mute", "MediaFFFFF=A", "CID0000=A", "c3=A", "logi12=A", "Gesture.Up=Off", "Button0117=B",
                 "[mouse 11-22-33-44-55-66]", "[id=abcdef]", "[12345]", "[abcdefabcdef0]", "[app: Firefox.desktop ]",
                 "[app:a/b]", "[app:]", "[ALL]", "[bad]", "X1", "=A", "X1=", "X1.=A", "X1.Nope=A", "; x", "X1=F24", "X1=F25",
                 "X1=ToggleNotes", "X1=Ctrl+ToggleNotes", "[app:微信]", "X1=" + "+".join("ABCDEFGHIJKLMNOP"),
                 "X1=" + "+".join("ABCDEFGHIJKLMNOPQ"), "X1=Ctrl+Control+A", "X1+X2=A", "HWheelLeft=A", "[", "[]", "\ufeffX1=A"]
        random.seed(1)
        cases = [sample, ConfigTest.TEXT, keys, ""] + lines
        cases += [random.choice(("\n", "\r\n", "\r")).join(random.choices(lines, k=random.randint(2, 6))) for _ in range(400)]
        for text in cases:
            code, output = self.native(text)
            try:
                rules = c.Config(text).rules
            except c.ConfigError as error:
                self.assertEqual((code, output.strip()), (3, str(error)), repr(text))
                continue
            kinds = [(3, 0) if r.shortcut.notes else (2, 0) if r.shortcut.wheel is not None else
                     (1, len(r.shortcut.keys)) if r.shortcut else (0, 0) for r in rules]
            expected = "".join("%s|%s|%s|%d|%d|%d\n" % (r.device, r.app, c.button_name(r.button), r.action, *kind)
                               for r, kind in zip(rules, kinds))
            self.assertEqual((code, output), (0, expected), repr(text))

    def test_core(self):
        for sanitizer in ("address,undefined", "thread"):
            program = self.folder.name + "/core"
            subprocess.run(["cc", "-std=gnu11", "-g", "-Wall", "-Wextra", "-Wformat-truncation=0", "-fsanitize=" + sanitizer,
                            "-fno-sanitize-recover=all", ROOT + "/tests/core.c", "-o", program, "-pthread"], check=True)
            subprocess.run([program], check=True)


if __name__ == "__main__":
    unittest.main()
