# MouseLogi

Linux 版见 [linux/README.md](linux/README.md)。

Windows 鼠标按键工具。主程序使用 Win32，提供中文设置窗口和系统托盘菜单。无需登录。默认后侧键后退，前侧键前进。

## 安装和更新

从 [发布页](https://github.com/mactea/mouselogi/releases/latest) 下载，需要 64 位 Windows 10 或更高版本。

- **安装包** `MouseLogi-版本-setup.exe`：包含鼠标设置和云写字板，默认装到 `C:\Program Files\MouseLogi`，并设置登录时自动启动。安装包没有代码签名证书，首次运行时 Windows 可能提示“已保护你的电脑”，点“更多信息”再点“仍要运行”。
- **便携版** `MouseLogi-版本-portable.zip`：解压后直接运行，不写入安装信息。
- 从便携版换成安装版时，安装程序会关闭正在运行的便携版。把原来的 config.ini 复制到安装目录即可沿用设置。云写字板的笔记自动沿用。
- 安装版启动约 1 分钟后检查更新，之后每天一次。发现新版本会弹出通知，确认后才下载安装，完成后自动重新启动。也可在托盘菜单点「检查更新」，或关闭「自动检查更新」。便携版只提示并打开下载页面。
- 更新通过 HTTPS 从本项目的 GitHub 发布页下载，核对大小和 SHA-256 后才安装。检查时不发送鼠标、设置或笔记内容。
- 在 Windows 的“已安装的应用”中卸载。卸载时可选择是否删除按键设置，笔记始终保留。

## 直接使用

1. 从开始菜单打开「MouseLogi 鼠标设置」，便携版则双击 MouseLogiNative.exe。首次启动会在程序旁创建 config.ini。
2. 在窗口上方确认鼠标名称。点「识别按键」，在 12 秒内按一下侧键、中键或滚动滚轮。也可以直接从列表选。选择操作，点击「保存设置」。也可以在操作栏直接输入 Ctrl+Shift+P 这样的组合键。
3. 关闭窗口后继续在托盘运行。单击托盘图标或再次双击程序可打开设置。右键可暂停、恢复、开启登录自启或退出。自启默认关闭。
4. 要撤销设置，选中列表中的一行，点击「移除选中项」。这会注释掉该条规则。如果有更早的相同规则，就会重新生效。

便携版升级时先从托盘退出，再替换程序，保留旁边的 config.ini。启用自启后如果移动程序，请先取消自启，移动后再启用。

## 云写字板

原生版从托盘打开「云写字板」，或直接运行同目录的 MouseLogiNotes.exe。鼠标设置的操作列表可选择「云写字板」，例如 `MButton.Double = ToggleNotes` 可双击中键显示或隐藏窗口。

- 每篇笔记占一个标签页。Ctrl+N 新建，Ctrl+Tab 切换，F2 改名，Ctrl+F 查找和替换，Ctrl+S 保存并立即同步。Ctrl+O 导入 UTF-8 文本副本，Ctrl+Shift+S 导出 TXT，每篇最多 1 MiB。
- 默认仅保存在本机 `%LOCALAPPDATA%\MouseLogiNotes`，停笔约 350 毫秒后后台自动保存，连续输入时约每 3 秒保存一次。文件菜单可以恢复本机历史副本，所有笔记合计保留最近 50 个快照，连续编辑约每分钟留一份，删除前额外保留一份。
- 使用腾讯云 COS 时，在每台电脑打开「云同步设置」，填写包含 APPID 的存储桶名、地域（如 ap-guangzhou）和专用 CAM 子用户的 SecretId、SecretKey。使用私有标准存储桶，允许在 `mouselogi/notes/manifests/` 前缀列举对象（cos:GetBucket），以及在 `mouselogi/notes/` 下读写对象（cos:GetObject、cos:PutObject）。凭据由当前 Windows 用户的 DPAPI 保护，笔记正文为 UTF-8 明文。每台设备单独配置，确保设备 ID 唯一。
- 「测试连接」只验证列举权限。勾选启用并保存会合并本机和桶内的全部笔记，包括删除记录。更换桶时也会上传本机笔记。全球加速需在桶上开通后再勾选，按使用量计费。
- 写字板运行时按设备索引的 ETag 检查变化，前台约 2 秒，后台约 30 秒，后台长时间闲置约 5 分钟。轮询产生请求费用。编辑停止约 500 毫秒后上传，持续编辑约每 3 秒上传。联网失败自动重试，退出时尚未同步的本地改动会在下次打开时继续同步。
- 若已勾选全球加速但 COS 返回桶未开启加速，写字板会自动改用地域域名并在状态栏提示，15 分钟后重试加速域名。
- 多设备同时修改一篇笔记时保留冲突副本。云端 `documents/` 中的版本文件会累积，当前版本也可能引用较早的文件，请勿按文件年龄直接清理。

## 功能和范围

- 单击、长按 500 毫秒、双击间隔 300 毫秒、同时按前后侧键、按住移动至少 45 像素。配置了额外动作后，单击会延后到松开或双击判定结束。只配置了长按等动作时，未设置的单击会被接管，想同时保留单击请另设单击操作。
- 横纵向滚轮按累计滚动量触发，每 120 个单位为一格。只支持单击操作。
- 应用规则按前台程序文件名匹配，英文名称忽略大小写。可以从使用范围下拉框选择，也可以输入程序名。窗口标题及输入内容不参与判断。
- 通过 Windows Raw Input 和即插即用设备信息识别有线、无线接收器、蓝牙鼠标以及内置指针设备。打开设置后，上方下拉框展示设备信息，选中一行仅用于查看。优先使用蓝牙地址，其他设备根据 Windows 容器或设备路径分配本地 ID，换插口、重新配对可能改变 ID。
- 设备插拔后自动更新，也可点「刷新设备」。Windows 或罗技接口未给出电量时显示「未提供电量」。刷新时可能短暂重建罗技特殊按键连接。
- 普通按键走 Windows 鼠标消息。识别模式只在设置窗口位于前台时工作，超时或切换窗口自动退出。主程序不监听键盘输入。左键、右键保留给正常点击。
- 对于提供独立 Consumer Control 接口的鼠标，程序可以识别与鼠标属于同一设备的多媒体键。点「识别按键」后，如果出现 Media 开头的编号，选择操作并保存即可。这些按键按设备匹配，只能附加快捷键或滚轮动作，系统原功能可能同时执行。操作栏可输入 WheelUp、WheelDown、WheelLeft、WheelRight 来模拟滚轮，例如 Media00E9 = WheelRight。厂商私有键、仅改变硬件 DPI 的键、模拟键盘的宏键不保证可识别。驱动上报的按键总数不等同于可映射数量。
- 罗技设备仍可使用 HID++ 特殊按键。识别条件为 VID 046D、Usage Page FF43、Usage 0202，输入和输出报告均至少 20 字节。蓝牙地址可用于区分不同设备。不同 HID 接口上的 CID 可分别映射，不保证支持同一接收器上的多鼠标。
- Windows 低级鼠标 Hook 不含设备来源。中键、侧键、滚轮等标准事件共用当前选中配置，优先选择配置文件中最先匹配的在线设备。先应用全局和匹配设备的规则，同一按键同一动作以后写的为准，最后应用匹配程序的规则。
- 后台线程在启动、设备变化、刷新和系统唤醒时更新设备列表。启用设备规则后，目标设备未在线时约 5 秒后重试。托盘黄色提示表示有异常，悬停可查看状态。
- 管理员权限窗口可能拒绝普通权限程序发出的按键。若特殊键未恢复，请先从托盘退出，再关闭并重新打开鼠标。使用 HID 探测工具接管按键前请先退出主程序和其他映射软件。

关于设备分组和多媒体键解析可参阅 [Windows Raw Input](https://learn.microsoft.com/en-us/windows/win32/inputdev/about-raw-input) 和 [HidP_GetUsages](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/hidpi/nf-hidpi-hidp_getusages)。

## 手动配置

默认用设置窗口即可。需要批量编辑时，在托盘菜单打开配置文件，使用 UTF-8 保存。大小限制 1 MiB。以 # 或分号开头的行为注释。配置错误时继续用上次成功载入的设置，托盘和设置窗口提示错误。合法的空配置会停用全部映射。

~~~ini
[global]
XButton1 = Alt+Left
XButton2 = Alt+Right
MButton = Ctrl+W
XButton1+XButton2 = Win+D
XButton1.Hold = Win+Shift+S
XButton2.Double = Ctrl+Shift+T
XButton1.Left = Ctrl+Shift+Tab
XButton1.Right = Ctrl+Tab
WheelLeft = Ctrl+PageUp
WheelRight = Ctrl+PageDown

[mouse:112233445566]
CID0053 = RightAlt
CID0056 = Alt+Right
CID00C3.Up = Win+Tab

[app:chrome.exe]
MButton = Off
XButton1 = Ctrl+Shift+T
~~~

鼠标 ID 请换成自己的。支持 mouse、device 和 id 前缀。滚轮还支持 WheelUp、WheelDown。移动方向后缀为 Left、Right、Up、Down。Off 仅取消该动作，其他动作单独配置。特殊键别名为 LogiBack、LogiForward 和 LogiGesture，实际 CID 以设备报告为准。

## 开发和测试

推荐在 Windows x64 上安装 Visual Studio C++ Build Tools 和 Windows SDK。原生程序输出到 bin\native，构建不会覆盖已有配置。

~~~powershell
.\build-native.ps1 -Test
.\bin\native\MouseLogiNative.exe
.\bin\native\MouseLogiNative.exe --background
.\bin\native\MouseLogiNative.exe --check
.\bin\native\MouseLogiNative.exe --quit
.\bin\native\MouseLogiNative.exe --reset
~~~

--background 仅启动托盘。--check 不安装 Hook，读取成功并通过校验返回 0，读取失败返回 2，语法错误返回 3。--reset 用于完整重启。常规改动只需要保存配置。

测试以模拟输入代替 SendInput，使用临时配置和模拟设备，包含原生窗口保存与删除、配置错误恢复、离线重连及输入分发耗时。建议额外在有鼠标的机器验证睡眠唤醒、两只设备切换、退出恢复、按键响应及电量。持续集成定义见 .github/workflows/windows.yml。

.NET Framework 对照版用 .\build.ps1 -Test 生成 bin\MouseLogi.exe。仅支持标准鼠标按键、全局规则和手动重载，不支持原生版的设备、应用和手势规则。两版请勿同时运行。

### 发布新版本

1. 修改 `src/Version.h` 的两处版本号和 `linux/packaging/VERSION`，三处必须一致。
2. 提交并推送，等 CI 通过。
3. 推送同名标签，例如 `git tag v1.2.0 && git push origin v1.2.0`。CI 会编译、测试安装和更新，再发布 Windows 安装包、便携版、更新信息和 Linux deb。

本地打包需要 nsis 和 zip：`packaging/windows/package.sh 程序目录 输出目录`。

## 探测工具

开发版附带两个控制台工具。默认仅输出结果，追加 --save 才会将检测到的按键以注释模板写入同目录 config.ini。写入会检查读取结果、重复项及保存前文件内容。标准探测会在控制台显示设备和键盘事件，检测期间请勿输入隐私信息。Esc 退出。

~~~powershell
.\bin\native\MouseLogiProbe.exe --list
.\bin\native\MouseLogiProbe.exe
.\bin\native\MouseLogiHidProbe.exe --list
.\bin\native\MouseLogiHidProbe.exe --hidpp-info
.\bin\native\MouseLogiHidProbe.exe --guide --mouse 112233445566 --save
.\bin\native\MouseLogiHidProbe.exe --divert-watch
~~~

普通 HID 监听只打印原始报告。引导和接管模式会按通知类型识别 CID。--mouse 指定的设备不在线时，HID 工具会回退到第一个兼容设备。--mx-master-4-guide 是通用引导的兼容别名。引导和接管模式会临时切换按键上报，请正常退出以便恢复。

协议参考包括 [Solaar 的 HID++ 功能编号](https://github.com/pwr-Solaar/Solaar/blob/master/lib/logitech_receiver/hidpp20_constants.py)和[电量查询方式](https://github.com/pwr-Solaar/Solaar/blob/master/lib/logitech_receiver/hidpp20.py)。Windows 输入和异步读写分别参考 [SendInput](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-sendinput) 与 [Canceling Pending I/O](https://learn.microsoft.com/en-us/windows/win32/fileio/canceling-pending-i-o-operations)。

## 托盘与温度监控

native 版本运行时会在系统托盘显示一个状态图标：

- 悬停图标可看到提示气泡，依次显示快捷键状态、内存占用，以及 `CPU GPU SSD` 三项温度（°C）。
- 右键菜单除了 `Open config` / `Reload shortcuts` / `Exit`，还会以灰显行列出每个温度传感器的详细读数。

温度由后台线程按需读取：启动时读一次，之后仅在鼠标移到托盘图标上或打开菜单时刷新，最短间隔 5 秒。连续约 30 秒没有请求就释放 WMI 和显卡库。鼠标 Hook 在独立线程运行，不受托盘、设置窗口和温度读取影响。三类传感器的读取方式：

- **CPU / 系统**：ACPI 热区（WMI `MSAcpi_ThermalZoneTemperature`，固件接口），需要管理员权限。
- **GPU**：NVIDIA NVML（动态加载 `nvml.dll`），无需管理员权限；非 NVIDIA 显卡则不显示该项。
- **SSD**：NVMe 健康日志（`DeviceIoControl` + `IOCTL_STORAGE_QUERY_PROPERTY`），需要管理员权限。

这条路径完全不依赖会被内存完整性（HVCI / 内核隔离）拦截的 WinRing0 内核驱动。受同样限制，逐核 CPU 温度（需 MSR / Ring0）在本机不可用，只能拿到 ACPI 热区的聚合温度；电池温度本机固件未暴露，无法读取。

## 开机自启

程序需要管理员权限，写在注册表 Run 键里的自启不会生效。安装包和托盘菜单的「开机自动启动」使用“最高权限 + 登录触发”的计划任务，登录时静默启动，不弹 UAC，并清理旧的 Run 键。从源码编译时也可以用脚本设置：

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
