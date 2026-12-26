"""读取内核 hwmon 温度，不需要管理员权限。"""
import glob
import shutil
import subprocess

KINDS = {"coretemp": "CPU", "k10temp": "CPU", "zenpower": "CPU", "cpu_thermal": "CPU",
         "amdgpu": "GPU", "nouveau": "GPU", "nvme": "SSD", "drivetemp": "SSD"}


def read(root="/sys/class/hwmon"):
    result = {}
    for folder in glob.glob(root + "/hwmon*"):
        try:
            with open(folder + "/name") as source:
                kind = KINDS.get(source.read().strip())
        except OSError:
            continue
        for path in glob.glob(folder + "/temp*_input") if kind else ():
            try:
                with open(path) as source:
                    value = int(source.read()) / 1000
            except (OSError, ValueError):
                continue
            if 0 < value < 150:
                result[kind] = max(value, result.get(kind, 0))
    if "GPU" not in result and shutil.which("nvidia-smi"):
        try:
            text = subprocess.run(["nvidia-smi", "--query-gpu=temperature.gpu", "--format=csv,noheader"],
                                  capture_output=True, text=True, timeout=2).stdout
            result["GPU"] = float(text.split()[0])
        except (OSError, ValueError, IndexError, subprocess.SubprocessError):
            pass
    return "   ".join("%s %.0f°C" % (kind, result[kind]) for kind in ("CPU", "GPU", "SSD") if kind in result)
