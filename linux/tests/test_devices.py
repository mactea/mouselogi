"""用内核虚拟鼠标做端到端测试。输出设备会先被测试独占，不会影响当前桌面。"""
import os
import select
import subprocess
import sys
import tempfile
import time
import unittest

import evdev
from evdev import ecodes as e

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, ROOT)


def devices():
    result = {}
    for path in evdev.list_devices():
        try:
            result[path] = evdev.InputDevice(path)
        except OSError:
            pass
    return result


@unittest.skipUnless(os.access("/dev/uinput", os.W_OK), "没有 /dev/uinput 权限")
class DeviceTest(unittest.TestCase):
    CONFIG = ("XButton1 = Alt+Left\nXButton2.Hold = Ctrl+C\nWheelUp = WheelRight\n[app:testapp]\nXButton1 = Ctrl+W\n")

    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        os.chmod(self.folder.name, 0o700)
        environment = dict(os.environ, XDG_CONFIG_HOME=self.folder.name, XDG_RUNTIME_DIR=self.folder.name)
        os.environ.update(environment)
        from mouselogi import paths
        paths.SOCKET = self.folder.name + "/mouselogi/engine.sock"
        os.mkdir(self.folder.name + "/mouselogi", 0o700)
        with open(self.folder.name + "/mouselogi/config.ini", "w") as target:
            target.write(self.CONFIG)
        subprocess.run([ROOT + "/src/build.sh", self.folder.name + "/bin"], check=True)
        before = set(evdev.list_devices())
        self.mouse = evdev.UInput({
            e.EV_KEY: [e.BTN_LEFT, e.BTN_RIGHT, e.BTN_MIDDLE, e.BTN_SIDE, e.BTN_EXTRA, e.KEY_VOLUMEUP],
            e.EV_REL: [e.REL_X, e.REL_Y, e.REL_WHEEL, e.REL_HWHEEL, e.REL_WHEEL_HI_RES],
            e.EV_MSC: [e.MSC_SCAN]}, name="MouseLogi Test Mouse")
        source = self.wait(lambda: next((p for p, d in devices().items() if p not in before
                                         and d.name == "MouseLogi Test Mouse"), None))
        before = set(evdev.list_devices())
        self.engine = subprocess.Popen([self.folder.name + "/bin/mouselogi-engine", "--engine"],
                                       env=dict(environment, MOUSELOGI_TEST_DEVICE=source))
        self.outputs = {}

        def ready():
            for path, device in devices().items():
                if path not in before and path not in self.outputs and device.phys == "mouselogi/virtual":
                    device.grab()  # 在引擎开始发送前独占，防止按键进入桌面。
                    self.outputs[path] = device
            return len(self.outputs) == 3
        self.wait(ready)
        from mouselogi.client import ask
        self.ask = ask
        self.wait(lambda: ask("status")["devices"][0]["active"])

    def tearDown(self):
        self.engine.terminate()
        self.engine.wait(5)
        for device in self.outputs.values():
            device.close()
        self.mouse.close()
        self.folder.cleanup()

    def wait(self, check, limit=8):
        end = time.time() + limit
        while time.time() < end:
            try:
                if result := check():
                    return result
            except (OSError, IndexError):
                pass
            time.sleep(0.03)
        self.fail("等待超时")

    def write(self, *events):
        for event in events:
            self.mouse.write(*event)
        self.mouse.syn()

    def read(self, limit=0.25):
        result, end = [], time.time() + limit
        while (left := end - time.time()) > 0:
            for device in select.select(list(self.outputs.values()), [], [], left)[0]:
                result += [(v.type, v.code, v.value) for v in device.read() if v.type != e.EV_SYN]
        return result

    def key(self, code, value):
        return e.EV_KEY, code, value

    def test_end_to_end(self):
        self.write((e.EV_REL, e.REL_X, 5), (e.EV_REL, e.REL_Y, -3), self.key(e.BTN_LEFT, 1))
        self.write(self.key(e.BTN_LEFT, 0))
        self.assertEqual(self.read(), [(e.EV_REL, e.REL_X, 5), (e.EV_REL, e.REL_Y, -3),
                                       self.key(e.BTN_LEFT, 1), self.key(e.BTN_LEFT, 0)])
        self.write(self.key(e.BTN_SIDE, 1))
        self.write(self.key(e.BTN_SIDE, 0))
        self.assertEqual(self.read(), [self.key(e.KEY_LEFTALT, 1), self.key(e.KEY_LEFT, 1),
                                       self.key(e.KEY_LEFT, 0), self.key(e.KEY_LEFTALT, 0)])
        # 长按触发快捷键；短按仍执行鼠标原来的功能。
        self.write(self.key(e.BTN_EXTRA, 1))
        self.assertEqual(len(self.read(0.7)), 4)
        self.write(self.key(e.BTN_EXTRA, 0))
        self.write(self.key(e.BTN_EXTRA, 1))
        self.write(self.key(e.BTN_EXTRA, 0))
        self.assertEqual(self.read(), [self.key(e.BTN_EXTRA, 1), self.key(e.BTN_EXTRA, 0)])
        for _ in range(4):
            self.write((e.EV_REL, e.REL_WHEEL_HI_RES, 30))
        self.write((e.EV_REL, e.REL_WHEEL, 1))
        self.assertEqual(self.read(), [(e.EV_REL, e.REL_HWHEEL, 1), (e.EV_REL, e.REL_HWHEEL_HI_RES, 120)])
        self.write((e.EV_REL, e.REL_WHEEL, -1), (e.EV_REL, e.REL_WHEEL_HI_RES, -120))
        self.assertEqual(len(self.read()), 2)

        with open(self.folder.name + "/mouselogi/focus", "w") as target:
            target.write("\nTestApp\n")
        self.write(self.key(e.BTN_SIDE, 1))
        self.write(self.key(e.BTN_SIDE, 0))
        self.assertEqual(self.read()[0], self.key(e.KEY_LEFTCTRL, 1))

        import threading
        answers = []
        learner = threading.Thread(target=lambda: answers.append(self.ask("learn", 15)))
        learner.start()
        time.sleep(0.2)
        self.write((e.EV_MSC, e.MSC_SCAN, 0xC00E9), self.key(e.KEY_VOLUMEUP, 1))
        self.write((e.EV_MSC, e.MSC_SCAN, 0xC00E9), self.key(e.KEY_VOLUMEUP, 0))
        learner.join(5)
        self.assertEqual(answers[0]["button"], "Media00E9")
        self.assertEqual(self.read(), [])

        with open(self.folder.name + "/mouselogi/config.ini", "w") as target:
            target.write("XButton1 = Broken\n")
        self.assertIn("第 1 行", self.ask("reload")["problem"])
        self.write(self.key(e.BTN_SIDE, 1))
        self.write(self.key(e.BTN_SIDE, 0))
        self.assertEqual(len(self.read()), 4)
        self.assertFalse(self.ask("pause")["devices"][0]["active"])

    def test_latency_and_crash(self):
        delays, target = [], next(d for d in self.outputs.values() if d.name == "MouseLogi Test Mouse")
        for _ in range(1000):
            start = time.perf_counter()
            self.write((e.EV_REL, e.REL_X, 1))
            select.select([target], [], [], 1)
            list(target.read())
            delays.append((time.perf_counter() - start) * 1000)
        delays.sort()
        print("\n转发延迟：中位 %.3f ms，99%% %.3f ms" % (delays[500], delays[990]))
        self.assertLess(delays[500], 3)
        # 强制结束后内核必须立即释放原鼠标。
        self.engine.kill()
        self.engine.wait()
        source = next(d for p, d in devices().items() if d.name == "MouseLogi Test Mouse" and d.phys != "mouselogi/virtual")
        source.grab()
        source.close()


if __name__ == "__main__":
    unittest.main()
