import { abilityAccessCtrl, common } from '@kit.AbilityKit'
import { BusinessError, deviceInfo, pasteboard } from '@kit.BasicServicesKit'
import { window } from '@kit.ArkUI'
import { KeyCode } from '@kit.InputKit'
import probe from 'libprobe.so'

const BACK = 4
const FORWARD = 3
const WAIT_SECONDS = 5

function describe(code: number): string {
  switch (code) {
    case 0: return '成功'
    case 201: return '没有权限（201）'
    case 401: return '参数错误（401）'
    case 801: return '系统不支持（801）'
    case 3900005: return '请在系统弹窗中允许，然后再点一次'
    case 3900008: return '其他应用正在使用这项授权（3900008）'
    default: return '失败，代码 ' + code
  }
}

function buttonName(button: number): string {
  if (button === BACK) return '后侧键'
  if (button === FORWARD) return '前侧键'
  if (button === 1) return '中键'
  return '按键 ' + button
}

@Component
struct Check {
  title: string = ''
  @Prop state: string
  @Prop action: string
  run: () => void = () => {}

  build() {
    Row({ space: 16 }) {
      Column({ space: 4 }) {
        Text(this.title).fontSize(16).fontWeight(FontWeight.Medium)
        Text(this.state).fontSize(14).fontColor($r('sys.color.font_secondary'))
      }.alignItems(HorizontalAlign.Start).layoutWeight(1)
      Button(this.action).onClick(() => { this.run() })
    }.width('100%')
  }
}

@Entry
@Component
struct Index {
  @State hooking: boolean = false
  @State hookState: string = '未开始'
  @State sendState: string = '未开始'
  @State windowState: string = '未开始'
  @State log: string[] = []
  private wheels: number = 0

  private system(): string {
    return deviceInfo.osFullName + '，API ' + deviceInfo.sdkApiVersion + '，' + deviceInfo.distributionOSName + ' ' +
      deviceInfo.distributionOSVersion + '（' + deviceInfo.distributionOSApiName + '），' + deviceInfo.displayVersion +
      '，' + deviceInfo.deviceType
  }

  private hookSupport(): string {
    return probe.hasHook() ? '有' : '没有'
  }

  private add(text: string): void {
    this.log = [new Date().toTimeString().slice(0, 8) + ' ' + text].concat(this.log).slice(0, 60)
  }

  private async windows(): Promise<window.MainWindowInfo[]> {
    return await window.getAllMainWindowInfo()
  }

  private async nameOf(windowId: number): Promise<string> {
    try {
      const found = (await this.windows()).find((w: window.MainWindowInfo) => w.windowId === windowId)
      return found ? '「' + found.label + '」' : '不在窗口列表中'
    } catch (e) {
      return '名称读取失败 ' + (e as BusinessError).code
    }
  }

  private async onInput(kind: number, button: number, windowId: number): Promise<void> {
    if (kind === 3) {
      this.hooking = false
      this.hookState = '被系统停用，可以重新开始'
      this.add(this.hookState)
      return
    }
    if (kind === 2) {
      this.wheels++
      if (this.wheels === 1) this.add('收到滚轮，窗口 ' + windowId)
      return
    }
    if (kind !== 0) return
    let text = '按下' + buttonName(button)
    if (button === BACK) text += '，发送 Ctrl+A：' + describe(probe.send([KeyCode.KEYCODE_CTRL_LEFT, KeyCode.KEYCODE_A]))
    if (button === FORWARD) text += '，发送 Ctrl+C：' + describe(probe.send([KeyCode.KEYCODE_CTRL_LEFT, KeyCode.KEYCODE_C]))
    this.add(text + '，窗口 ' + windowId + ' ' + await this.nameOf(windowId))
  }

  private toggleHook(): void {
    if (this.hooking) {
      this.hooking = false
      this.hookState = '已停止：' + describe(probe.stop())
    } else {
      // Ask for the injection permission now, so the first side button press can already send keys.
      const permitted = probe.send([])
      const result = probe.start((kind: number, button: number, windowId: number) => {
        this.onInput(kind, button, windowId)
      })
      this.hooking = result === 0
      this.hookState = result === 0 ? '正在拦截，请到其他窗口按侧键' : describe(result)
      this.add('发送组合键授权：' + describe(permitted))
    }
    this.add('拦截侧键：' + this.hookState)
  }

  private sendLater(): void {
    const permitted = probe.send([])
    if (permitted !== 0) {
      this.sendState = describe(permitted)
      this.add('发送组合键：' + this.sendState)
      return
    }
    this.sendState = WAIT_SECONDS + ' 秒后发送 Ctrl+A，请立即点到记事本或浏览器的文字里'
    setTimeout(() => {
      this.sendState = '已发送 Ctrl+A：' + describe(probe.send([KeyCode.KEYCODE_CTRL_LEFT, KeyCode.KEYCODE_A]))
      this.add('发送组合键：' + this.sendState)
    }, WAIT_SECONDS * 1000)
  }

  private async listWindows(): Promise<void> {
    try {
      const context = this.getUIContext().getHostContext() as common.UIAbilityContext
      await abilityAccessCtrl.createAtManager()
        .requestPermissionsFromUser(context, ['ohos.permission.CUSTOM_SCREEN_CAPTURE'])
      const found = await this.windows()
      this.windowState = '读到 ' + found.length + ' 个窗口'
      found.forEach((w: window.MainWindowInfo) => {
        this.add('窗口 ' + w.windowId + '「' + w.label + '」' + (w.showing ? '前台' : '后台'))
      })
    } catch (e) {
      const error = e as BusinessError
      this.windowState = '失败 ' + error.code + ' ' + error.message
    }
    this.add('读取窗口：' + this.windowState)
  }

  private report(): string {
    return ['MouseLogi 鸿蒙验证结果', '系统：' + this.system(), '全局拦截接口：' + this.hookSupport(),
      '1 拦截侧键：' + this.hookState, '2 发送组合键：' + this.sendState, '3 读取窗口：' + this.windowState,
      '滚轮事件：' + this.wheels, '--- 记录 ---'].concat(this.log).join('\n')
  }

  private async copy(): Promise<void> {
    try {
      const data = pasteboard.createData(pasteboard.MIMETYPE_TEXT_PLAIN, this.report())
      await pasteboard.getSystemPasteboard().setData(data)
      this.getUIContext().getPromptAction().showToast({ message: '已复制' })
    } catch (e) {
      this.add('复制失败 ' + (e as BusinessError).code)
    }
  }

  build() {
    Column({ space: 16 }) {
      Text('系统：' + this.system()).fontSize(14)
      Text('全局拦截接口：' + this.hookSupport()).fontSize(16).fontWeight(FontWeight.Medium)
      Check({ title: '1 拦截侧键', state: this.hookState, action: this.hooking ? '停止' : '开始', run: () => { this.toggleHook() } })
      Check({ title: '2 发送组合键', state: this.sendState, action: '测试', run: () => { this.sendLater() } })
      Check({ title: '3 读取窗口', state: this.windowState, action: '测试', run: () => { this.listWindows() } })
      Button('复制结果').onClick(() => { this.copy() })
      List() {
        ForEach(this.log, (line: string) => {
          ListItem() {
            Text(line).fontSize(13).copyOption(CopyOptions.LocalDevice)
          }.padding({ top: 4, bottom: 4 })
        }, (line: string, index: number) => index + line)
      }.layoutWeight(1).width('100%')
    }.padding(24).width('100%').height('100%').alignItems(HorizontalAlign.Start)
  }
}
