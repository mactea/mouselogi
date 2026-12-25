# MouseLogi 云写字板 · HarmonyOS

手机、平板原生工程，目标 HarmonyOS 5.0（API 12），不含 Windows 鼠标驱动、按键映射或托盘。当前为源码预览，尚未编译 HAP、签名或真机验收。

## 构建

用 [DevEco Studio](https://developer.huawei.com/consumer/cn/deveco-studio/) 打开本目录，使用支持 API 12 的 HarmonyOS SDK，同步工程依赖。签名时将 com.mactea.mouseloginotes 替换为开发者已注册的包名（如需要），在 Project Structure 的 Signing Configs 中配置本机调试签名，选择手机或平板运行 entry。签名和密码仅在本机配置，勿提交修改后的签名信息。

## 使用

新建标签即可离线编辑。上方修改标题，正文支持 UTF-8 纯文本，单篇最多 1 MiB。停止输入约 450 毫秒后保存，切换标签和进入后台时也会尝试保存。请留意底部状态，超限内容无法保存。卸载前确认需要的笔记已同步。

云设置中填写与 Windows 相同的桶名（含 APPID）、地域、SecretId 和 SecretKey。若桶已开通全球加速，可将地域填为 accelerate。点“测试并同步”会列出索引并立即双向合并全部本机笔记。关闭同步会保留本机笔记与凭据。切换桶不会隔离本机笔记，请避免混用账号。

使用私有桶和仅授权笔记路径的子账号。需要列举 mouselogi/notes/manifests/ 前缀及读写 manifests 和 documents 下的对象。密钥存入系统 Asset Store。笔记保存在应用私有目录，云端正文是纯文本。删除通过空标题索引传播，历史对象仍可能保留。

开启后在前台每 10 秒检查一次，保存后也尝试同步。后台不持续轮询。轮询和对象操作会产生 COS 请求。并发修改按 Windows 规则保留冲突副本。

## 验证

在本目录用 Node.js 24 或更高版本运行 node --test tests/sync.mjs。测试只用虚构凭据和内存存储，覆盖 Windows 签名样例、索引格式、分页、双端修改与重试。

真机验收时请先用独立测试桶。两端各建一篇含中文和表情的笔记，交叉检查新增、改名、重启和删除。离线同时修改同一篇再联网，确认两份内容均保留。检查返回前台的本地草稿、密钥读取、弱网重试和系统主题。
