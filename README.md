# MouseLogi

MouseLogi 是一个面向 Windows 的轻量鼠标快捷键映射工具，主要用于 Logitech MX 系列鼠标。它可以把侧键、横向滚轮、中键以及部分 Logitech HID++ 特殊按键映射成键盘快捷键，用更小的运行成本替代只做简单按键映射时显得过重的 Logi Options+。

仓库简介可以写成：

> Lightweight Windows shortcut mapper for Logitech mouse buttons, wheels, and HID++ controls.

## 特性

- 纯 Win32 native 后台程序，无 .NET 运行时；常驻系统托盘，悬停可查看快捷键状态、内存占用与 CPU/GPU/SSD 温度。
- 内置温度监控：后台线程读取 CPU（ACPI 热区）、GPU（NVIDIA NVML）、SSD（NVMe 健康日志），不依赖被内存完整性拦截的内核驱动；读取温度需要管理员权限。
- 支持标准鼠标事件：`XButton1`、`XButton2`、`MButton`、`WheelLeft`、`WheelRight`、`WheelUp`、`WheelDown`。
- 支持 Logitech HID++ CID 映射，例如 `CID0053 = Alt+Left`。
- 支持按鼠标 `deviceId` 分配置块，同一份配置里可以给不同 Logitech 鼠标写不同映射。
- 提供两个 Probe 调试工具，用于查看鼠标名称、设备 ID、Raw Input 事件和 HID++ CID。
- 支持 `--quit` 和 `--reset`，方便修改配置后平滑重启。

## 适用场景

这个项目适合只需要把鼠标按键映射到快捷键的场景，例如：

- 把侧键映射成浏览器前进/后退。
- 把横向滚轮映射成标签页切换。
- 把 MX 系列特殊按键映射成截图、窗口管理或 IDE 命令。
- 不想常驻 Logi Options+，但仍想保留常用快捷键。

如果需要宏、应用级配置、云同步、图形化配置界面等完整功能，Logi Options+ 仍然更合适。

## 快速开始

优先使用 native 版本：

```powershell
.\build-native.ps1
.\bin\native\MouseLogiNative.exe
```

native 版本嵌入了 `requireAdministrator` manifest（读取 CPU/SSD 温度需要管理员权限），首次启动会弹一次 UAC。希望登录时静默自启、不弹 UAC，见下文“开机自启”。

停止后台进程：

```powershell
.\bin\native\MouseLogiNative.exe --quit
```

修改配置后重启：

```powershell
.\bin\native\MouseLogiNative.exe --reset
```

配置文件位于：

```text
.\bin\native\config.ini
```

首次构建时会从 `config.ini.sample` 复制一份默认配置。

## 配置示例

每行一个映射：

```ini
XButton1 = Alt+Left
XButton2 = Alt+Right
MButton = Ctrl+W
WheelLeft = Ctrl+PageUp
WheelRight = Ctrl+PageDown
CID0053 = Win+Shift+S
```

常用快捷键写法：

```ini
Ctrl+C
Ctrl+Shift+P
Alt+Left
Alt+Right
RightAlt
RightAlt+E
Win+Shift+S
```

## 多鼠标配置

如果同一台电脑使用过多只 Logitech 鼠标，可以按鼠标 ID 写配置块：

```ini
# 全局配置，所有鼠标都使用
XButton1 = Alt+Left
XButton2 = Alt+Right

[mouse:C7284491160D]
CID0053 = RightAlt
CID0056 = Alt+Right

[mouse:DF981F4DA84A]
CID0053 = Win+Shift+S
CID0056 = Alt+Left
```

块名也可以写成：

```ini
[device:C7284491160D]
[id:C7284491160D]
```

没有块名的配置按全局配置处理；匹配当前鼠标 ID 的配置块会按文件顺序覆盖前面的同名按键。

注意：当前 native 服务启动时会选择一个活动 Logitech HID++ 鼠标，并加载对应配置。HID++ CID 映射绑定在这个活动设备上。标准 Windows 鼠标事件本身不带来源设备 ID，所以 `XButton1`、`MButton` 这类标准事件仍按当前选中的配置全局生效。

## 托盘与温度监控

native 版本运行时会在系统托盘显示一个状态图标：

- 悬停图标可看到提示气泡，依次显示快捷键状态、内存占用，以及 `CPU GPU SSD` 三项温度（°C）。
- 右键菜单除了 `Open config` / `Reload shortcuts` / `Exit`，还会以灰显行列出每个温度传感器的详细读数。

温度由一个后台线程每 5 秒刷新一次，与鼠标 Hook 互不阻塞。三类传感器的读取方式：

- **CPU / 系统**：ACPI 热区（WMI `MSAcpi_ThermalZoneTemperature`，固件接口），需要管理员权限。
- **GPU**：NVIDIA NVML（动态加载 `nvml.dll`），无需管理员权限；非 NVIDIA 显卡则不显示该项。
- **SSD**：NVMe 健康日志（`DeviceIoControl` + `IOCTL_STORAGE_QUERY_PROPERTY`），需要管理员权限。

这条路径完全不依赖会被内存完整性（HVCI / 内核隔离）拦截的 WinRing0 内核驱动。受同样限制，逐核 CPU 温度（需 MSR / Ring0）在本机不可用，只能拿到 ACPI 热区的聚合温度；电池温度本机固件未暴露，无法读取。

## 开机自启

由于 native 版本现在需要管理员权限，普通的注册表 Run 键自启会在每次登录弹 UAC。仓库提供了 `install-autostart.ps1`，改用“最高权限 + 登录触发”的计划任务，让程序在登录时静默以管理员权限启动，不再弹 UAC，并会清理掉会弹 UAC 的旧 Run 键自启项：

```powershell
.\install-autostart.ps1
```

脚本会在需要时自动请求一次管理员权限。移除自启：

```powershell
.\install-autostart.ps1 -Uninstall
```

## 查看鼠标 ID

列出 Raw Input 设备：

```powershell
.\bin\native\MouseLogiProbe.exe --list
```

列出 Logitech HID 接口：

```powershell
.\bin\native\MouseLogiHidProbe.exe --list
```

输出里的 `deviceId=...` 就是配置块里使用的鼠标 ID，例如：

```text
deviceId=C7284491160D
```

## 调试标准鼠标事件

运行：

```powershell
.\bin\native\MouseLogiProbe.exe
```

逐个按鼠标按键。工具会打印低级鼠标 Hook、Raw Input 鼠标事件、键盘事件和 HID 事件。按 `Esc` 退出。

也可以带上目标鼠标 ID：

```powershell
.\bin\native\MouseLogiProbe.exe --mouse C7284491160D
```

退出时，Probe 会按实际识别到的鼠标 ID，把本次检测到的标准鼠标事件以注释模板写入对应的配置块。如果按到的不是目标鼠标，也会写入实际那只鼠标的配置块。

## 调试 HID++ CID

列出 HID++ feature 和可重编程控制项：

```powershell
.\bin\native\MouseLogiHidProbe.exe --hidpp-info
```

临时开启 HID++ divert 并监听 CID：

```powershell
.\bin\native\MouseLogiHidProbe.exe --divert-watch
```

按实际识别到的鼠标型号启动中文引导：

```powershell
.\bin\native\MouseLogiHidProbe.exe --guide
```

带目标鼠标 ID：

```powershell
.\bin\native\MouseLogiHidProbe.exe --guide --mouse C7284491160D
```

`--guide` 会根据当前 HID++ 鼠标 PID 选择步骤。例如 MX Master 3 会引导侧边横向滚轮、后退/前进键、Gesture 键和顶部可选键；MX Master 4 会包含 Haptic Sense Panel / Actions Ring。每一步先按 `Enter`，再按对应鼠标键，程序会记录第一个 HID++ CID，并把注释模板写入实际鼠标 ID 对应的配置块。

`--divert-watch` 和 `--guide` 会临时改变当前连接期间的按钮上报方式，正常退出时会恢复。不要优先用 `Stop-Process -Force` 强制结束；如果误强制结束后按钮行为异常，关闭鼠标再打开即可恢复。

## .NET 托盘版本

仓库里还保留了一个 .NET Framework 托盘版本，适合调试或手动 Reload 配置：

```powershell
.\build.ps1
.\bin\MouseLogi.exe
```

配置文件位于：

```text
.\bin\config.ini
```

运行后会出现在系统托盘。修改配置后，在托盘菜单里点击 `Reload Config`。

## 构建要求

native 版本需要：

- Windows
- Visual Studio C++ Build Tools

.NET 托盘版本需要：

- Windows
- .NET Framework C# 编译器，通常系统自带在 `C:\Windows\Microsoft.NET\Framework*`

## 限制

- 标准鼠标事件来自低级鼠标 Hook，不携带来源设备 ID；多只鼠标同时在线时，标准事件不能做到“按哪只鼠标就自动用哪只配置”。
- HID++ CID 映射需要可用的 Logitech HID++ 接口。Logi Options+ 或其他软件占用接口时，Probe 可能无法读取。
- 不同鼠标型号的 CID 不一定一致，建议用 `MouseLogiHidProbe.exe --guide` 实测后再写配置。
- 本项目没有图形化配置界面，主要面向愿意编辑 `config.ini` 的用户。

## 文件说明

- `MouseLogiNative.cpp`：native 后台服务。
- `MouseLogiProbe.cpp`：Raw Input / 标准鼠标事件探测工具。
- `MouseLogiHidProbe.cpp`：Logitech HID++ 探测和引导工具。
- `Program.cs`：.NET 托盘版本。
- `config.ini.sample`：默认配置模板。
- `build-native.ps1`：构建 native 版本。
- `build.ps1`：构建 .NET 托盘版本。
- `install-autostart.ps1`：把 native 版本注册为登录时免 UAC 静默启动的计划任务。
