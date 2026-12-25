import { inputDevice } from '@kit.InputKit'
import { MouseConfig, defaults, actions, buttons, gestures, names, pair,
  bindingSlot, buttonIndex, mappedSlots } from '../Mouse'

function choices(labels: string[]): SelectOption[] {
  return labels.map((value: string): SelectOption => { return { value: value } })
}

@Component
export struct MouseSettings {
  initial: MouseConfig = defaults()
  persistConfig: (config: MouseConfig) => void = () => {}
  closePanel: () => void = () => {}
  @State private bindings: number[] = []
  @State private activeMapping: boolean = true
  @State private slot: number = 0
  @State private deviceNames: string[] = []
  @State private deviceIndex: number = 0
  @State private learning: boolean = false
  @State private hint: string = ''
  @State private dirty: boolean = false
  @StorageProp('foreground') @Watch('focusChanged') foreground: boolean = true
  private deviceIds: number[] = []
  private refreshId: number = 0
  private timer: number = -1
  private buttonNames: string[] = names.concat('前后侧键同时按')
  private gestureOptions: SelectOption[] = choices(gestures)
  private actionOptions: SelectOption[] = choices(actions)

  aboutToAppear(): void {
    this.bindings = this.initial.bindings.slice()
    this.activeMapping = this.initial.active
    this.refreshDevices()
  }

  aboutToDisappear(): void {
    this.refreshId++
    clearTimeout(this.timer)
  }

  private focusChanged(): void {
    if (!this.foreground && this.learning) this.endLearn('已停止识别')
  }

  private async refreshDevices(): Promise<void> {
    this.endLearn('正在查找鼠标…')
    const request = ++this.refreshId
    const ids: number[] = []
    const labels: string[] = []
    try {
      const connected = await inputDevice.getDeviceList()
      if (request !== this.refreshId) return
      for (const id of connected) {
        try {
          const info = inputDevice.getDeviceInfoSync(id)
          if (info.sources.some((source: string) => source === 'mouse')) {
            ids.push(id)
            labels.push((info.name || '鼠标') + ' · ' + id)
          }
        } catch {
          // A device may disconnect between enumeration and lookup.
        }
      }
      const previous = this.deviceIds[this.deviceIndex]
      this.deviceIds = ids
      this.deviceIndex = Math.max(0, ids.indexOf(previous))
      this.deviceNames = labels
      this.hint = labels.length ? '点选下方规则即可修改，也可识别按键。' : '没有找到鼠标，可手动配置。'
    } catch {
      if (request === this.refreshId) this.hint = '无法读取设备列表，可手动配置或识别按键。'
    }
  }

  private endLearn(message: string): void {
    clearTimeout(this.timer)
    this.learning = false
    this.hint = message
  }

  private learn(): void {
    if (this.learning) {
      this.endLearn('已取消识别')
      return
    }
    this.refreshId++
    this.learning = true
    this.hint = '请在 12 秒内，在此窗口按一下侧键或中键。'
    this.timer = setTimeout(() => { this.endLearn('识别超时，可重新识别或手动选择。') }, 12000)
  }

  private identify(e: MouseEvent): void {
    if (!this.foreground || !this.learning || e.action !== MouseAction.Press) return
    const button = buttons.indexOf(e.button)
    if (button < 0) return
    this.slot = bindingSlot(button, 0)
    this.endLearn('已识别' + names[button] + '，请选择触发方式和执行操作。')
    const id = e.deviceId
    if (id === undefined) return
    let device = this.deviceIds.indexOf(id)
    if (device < 0) {
      let label = '鼠标'
      try {
        label = inputDevice.getDeviceInfoSync(id).name || label
      } catch {
        // The event ID can identify a pointer even without device metadata.
      }
      device = this.deviceIds.length
      this.deviceIds.push(id)
      this.deviceNames = this.deviceNames.concat(label + ' · ' + id)
    }
    this.deviceIndex = device
  }

  private changeAction(index: number): void {
    const next = this.bindings.slice()
    next[this.slot] = index
    this.bindings = next
    this.dirty = true
    this.endLearn(index === 0 ? '已移除该规则，保存后生效。' : '已更新规则，保存后生效。')
  }

  private saveRules(): void {
    try {
      this.persistConfig({ active: this.activeMapping, bindings: this.bindings.slice() })
      this.dirty = false
      this.endLearn(this.activeMapping ? '已保存，返回写字板即可使用。' : '已保存，鼠标映射已暂停。')
    } catch {
      this.endLearn('保存失败，请检查本机存储空间。')
    }
  }

  @Builder
  ruleList() {
    Row() {
      Text('当前配置').fontSize(17).fontWeight(FontWeight.Medium)
      Text('  ' + mappedSlots(this.bindings).length + ' 条').fontSize(13).opacity(0.7)
      Blank()
      Button('移除选中项').fontSize(14).height(34).buttonStyle(ButtonStyleMode.TEXTUAL)
        .enabled(this.bindings[this.slot] > 0).onClick(() => { this.changeAction(0) })
    }.width('100%')
    Column() {
      Row() {
        Text('鼠标按键').layoutWeight(4)
        Text('触发方式').layoutWeight(3)
        Text('执行操作').layoutWeight(4)
      }.padding(10).width('100%').backgroundColor($r('sys.color.ohos_id_color_button_normal'))
      if (!mappedSlots(this.bindings).length) {
        Text('暂无映射，请在上方选择按键和操作。').fontSize(14).padding(18)
      }
      ForEach(mappedSlots(this.bindings), (key: number) => {
        Divider()
        Row() {
          Text(this.buttonNames[buttonIndex(key)]).layoutWeight(4).fontSize(15)
          Text(key === pair ? '组合键' : gestures[key % gestures.length]).layoutWeight(3).fontSize(15)
          Text(actions[this.bindings[key]]).layoutWeight(4).fontSize(15)
        }.width('100%').padding(11)
          .backgroundColor(key === this.slot ? '#1F007DFF' : Color.Transparent)
          .border({ width: { left: 3 }, color: key === this.slot ? $r('sys.color.ohos_id_color_emphasize') : Color.Transparent })
          .onClick(() => {
            this.slot = key
            this.endLearn('已选中规则，可在上方修改。')
          })
      }, (key: number) => key.toString() + '-' + this.bindings[key])
    }.border({ width: 1, color: $r('sys.color.ohos_id_color_list_separator'), radius: 10 }).clip(true)
  }

  build() {
    Column({ space: 10 }) {
      Row({ space: 6 }) {
        Text('我的鼠标').fontSize(21).fontWeight(FontWeight.Bold).layoutWeight(1)
        Button('刷新设备').fontSize(14).height(34).buttonStyle(ButtonStyleMode.NORMAL)
          .onClick(() => { this.refreshDevices() })
        Button(this.learning ? '取消识别' : '识别按键').fontSize(14).height(34)
          .buttonStyle(this.learning ? ButtonStyleMode.EMPHASIZED : ButtonStyleMode.NORMAL)
          .onClick(() => { this.learn() })
      }.width('100%')
      Scroll() {
        Column({ space: 10 }) {
          if (this.deviceNames.length) {
            Select(choices(this.deviceNames)).width('100%')
              .selected(this.deviceIndex).value(this.deviceNames[this.deviceIndex])
              .onSelect((i: number) => { this.deviceIndex = i })
          } else {
            Text('未检测到鼠标').width('100%').fontSize(15)
          }
          Text('设备仅供查看，所有鼠标共用以下配置。').width('100%').fontSize(13).opacity(0.75)
          Divider()
          Row({ space: 8 }) {
            Text('使用范围').width(68)
            Text('云写字板窗口').layoutWeight(1)
            Text(this.activeMapping ? '已启用' : '已暂停').fontSize(14)
            Toggle({ type: ToggleType.Switch, isOn: this.activeMapping })
              .onChange((value: boolean) => {
                this.activeMapping = value
                this.dirty = true
                this.endLearn('保存后生效。')
              })
          }.width('100%')
          Row({ space: 8 }) {
            Text('鼠标按键').width(68)
            Select(choices(this.buttonNames)).layoutWeight(1)
              .selected(buttonIndex(this.slot)).value(this.buttonNames[buttonIndex(this.slot)])
              .onSelect((i: number) => {
                this.slot = bindingSlot(i, 0)
                this.endLearn('')
              })
            if (this.slot !== pair) {
              Select(this.gestureOptions).layoutWeight(1)
                .selected(this.slot % gestures.length).value(gestures[this.slot % gestures.length])
                .onSelect((i: number) => {
                  this.slot = bindingSlot(buttonIndex(this.slot), i)
                  this.endLearn('')
                })
            }
          }.width('100%')
          Row({ space: 8 }) {
            Text('执行操作').width(68)
            Select(this.actionOptions).layoutWeight(1)
              .selected(this.bindings[this.slot]).value(actions[this.bindings[this.slot]])
              .onSelect((i: number) => { this.changeAction(i) })
          }.width('100%')
          this.ruleList()
        }.width('100%')
      }.layoutWeight(1).align(Alignment.Top)
      Text(this.hint || '点选一行即可修改。').fontSize(14).width('100%')
      Row({ space: 6 }) {
        Button('恢复默认').fontSize(14).buttonStyle(ButtonStyleMode.TEXTUAL).onClick(() => {
          this.bindings = defaults().bindings
          this.slot = 0
          this.activeMapping = true
          this.dirty = true
          this.endLearn('已恢复默认规则，保存后生效。')
        })
        Blank()
        Button('保存设置').fontSize(14).enabled(this.dirty).onClick(() => { this.saveRules() })
        Button(this.dirty ? '放弃修改' : '返回写字板').fontSize(14).buttonStyle(ButtonStyleMode.NORMAL)
          .onClick(() => { this.closePanel() })
      }.width('100%')
    }.width('100%').constraintSize({ maxWidth: 620 }).height('100%')
      .onMouse((e: MouseEvent) => { this.identify(e) })
  }
}
