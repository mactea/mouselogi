# MouseLogi Linux 版

设置鼠标侧键、中键、滚轮和罗技特殊按键，附带云写字板。推荐 Ubuntu 24.04 以上的 GNOME 桌面，Wayland 和 X11 都可以用。

## 使用

- 双击 `dist/mouselogi_1.1.0_amd64.deb` 安装（会要求输入电脑密码），或运行 `./install.sh` 只为当前用户安装。
- 在应用列表打开「MouseLogi 鼠标设置」，点「识别按键」，按一下鼠标按键，选择要做什么，再点「保存设置」。
- 关闭窗口后继续在托盘运行。托盘菜单可以暂停或退出。开机自动启动默认关闭，可在窗口中打开。
- 卸载：`sudo apt remove mouselogi` 或 `./uninstall.sh`。设置和笔记会保留。

设置文件是 `~/.config/mouselogi/config.ini`，写法与 Windows 版相同，可以直接复制过来。笔记在 `~/.local/share/MouseLogiNotes`，云同步与 Windows、鸿蒙版互通，COS 凭据存入系统钥匙串。

## 与 Windows 版的区别

- 设置里没有给「单击」指定操作时，单击仍执行鼠标原来的功能。
- 每只鼠标按自己的规则工作，两只鼠标可以同时使用不同设置。
- 多媒体键设置后会替换原功能。另外支持 `Button0117` 这类额外按键，以及 PrintScreen、VolumeUp、VolumeDown、Mute、PlayPause 等操作。
- 按住移动的距离按鼠标原始位移计算（80 个单位），不受屏幕缩放影响。
- 「只在某个程序中生效」依赖随附的 GNOME 扩展，首次使用后要注销再登录一次。其他桌面不支持这一项，规则会被忽略。
- 笔记用左侧列表代替标签页。Wayland 不允许程序自行置顶窗口，因此没有「置顶」。
- 不含两个命令行探测工具，用「识别按键」和 `mouselogi --list` 代替。

## 实现

- 常驻后台是两个 C 程序。`src/engine.c` 用 evdev 独占已设置规则的鼠标，通过 uinput 转发其余事件并发送快捷键。进程结束时内核自动恢复鼠标。不监听键盘。
- `src/tray.c` 直接用 D-Bus 显示托盘图标，不加载图形库。它看护按键后台，连续无响应时会结束并重启它。温度只在打开菜单时读取。
- `src/hidpp.h` 在独立线程中接管罗技 HID++ 特殊按键，需要 deb 安装包中的 udev 授权。
- 设置窗口和写字板是 Python + GTK 4，只在打开时占用内存。`config.py` 与 `src/config.h` 解析同一份配置，修改时要同步，测试会核对两边结果。

## 开发

编译需要 gcc 和 libsystemd-dev，测试另需 python3-evdev。

~~~sh
python3 -m unittest discover -s tests   # 需要 /dev/uinput 权限的测试会自动跳过
./packaging/build-deb.sh
mouselogi --check                       # 检查设置文件：2 为读取失败，3 为写法错误
~~~
