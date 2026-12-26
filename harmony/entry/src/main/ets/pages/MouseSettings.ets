import { inputDevice } from '@kit.InputKit'
import { Binding, MouseConfig, defaults, buttons, gestures, names, pair, choicesList,
  bindingLabel, bindingSlot, buttonIndex, mappedSlots, parseShortcut } from '../Mouse'

function choices(labels: string[]): SelectOption[] {
  return labels.map((value: string): SelectOption => { return { value: value } })
}

@Component
export struct MouseSettings {
  initial: MouseConfig = defaults()
  // Result of a mapping that ran while this page is open.
  @Prop @Watch('noticeChanged') notice: string = ''
  persistConfig: (config: MouseConfig) => string = () => ''
  closePanel: () => void = () => {}
  learningChanged: (on: boolean) => void = () => {}
  @Prop linkText: string = ''
  @Prop @Watch('linkPressed') linkPress: number = 0
  @State private bindings: Binding[] = []
  @State private activeMapping: boolean = true
  @State private globalMapping: boolean = false
  @State private slot: number = 0
  @State private keyText: string = ''
  @State private keyError: boolean = false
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
  private scopes: string[] = ['仅云写字板窗口', '所有窗口（罗技蓝牙鼠标）']
  private gestureOptions: SelectOption[] = choices(gestures)
  private actionOptions: SelectOption[] = choices(choicesList.map((b: Binding): string => bindingLabel(b)))

  aboutToAppear(): void {
    this.bindings = this.initial.bindings.slice()
    this.activeMapping = this.initial.active
    this.globalMapping = this.initial.global
    this.selectSlot(0)
    this.refreshDevices()
  }

  aboutToDisappear(): void {
    this.refreshId++
    clearTimeout(this.timer)
  }

  private noticeChanged(): void {
    if (this.notice && !this.learning) this.hint = this.notice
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
    this.learningChanged(false)
    this.hint = message
  }

  private learn(): void {
    if (this.learning) {
      this.endLearn('已取消识别')
      return
    }
    this.refreshId++
    this.learning = true
    this.learningChanged(true)
    this.hint = '请在 12 秒内，在此窗口按一下侧键或中键。'
    this.timer = setTimeout(() => { this.endLearn('识别超时，可重新识别或手动选择。') }, 12000)
  }

  private identify(e: MouseEvent): void {
    if (!this.foreground || !this.learning || e.action !== MouseAction.Press) return
    // The page also runs saved shortcuts, a press being identified must not trigger one.
    e.stopPropagation()
    if (!this.pickButton(e.button)) return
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

  private selectSlot(slot: number): void {
    this.slot = slot
    this.showKeys()
  }

  private showKeys(): void {
    const binding = this.bindings[this.slot]
    this.keyText = typeof binding === 'string' ? binding : ''
    this.keyError = false
  }

  private typeKeys(text: string): void {
    // Setting keyText from code also reports a change, only react to typing.
    if (text === this.keyText) return
    this.keyText = text
    this.keyError = false
    if (!text.trim()) {
      if (typeof this.bindings[this.slot] === 'string') this.setBinding(0)
      else this.endLearn('')
      return
    }
    const keys = parseShortcut(text)
    if (keys) {
      this.setBinding(keys.label)
    } else {
      this.keyError = true
      this.endLearn('无法识别该组合键，请按 Ctrl+Shift+P 这样的格式输入。')
    }
  }

  private pickButton(value: number): boolean {
    const button = buttons.indexOf(value)
    if (button < 0) return false
    this.selectSlot(bindingSlot(button, 0))
    this.endLearn('已识别' + names[button] + '，请选择触发方式和执行操作。')
    return true
  }

  private linkPressed(): void {
    if (this.foreground && this.learning) this.pickButton(this.linkPress % 32)
  }

  private changeAction(binding: Binding): void {
    this.setBinding(binding)
    this.showKeys()
  }

  private setBinding(binding: Binding): void {
    const next = this.bindings.slice()
    next[this.slot] = binding
    this.bindings = next
    this.dirty = true
    this.endLearn(binding === 0 ? '已移除该规则，保存后生效。' : '已更新规则，保存后生效。')
  }

  private saveRules(): void {
    try {
      const notice = this.persistConfig({
        active: this.activeMapping, bindings: this.bindings.slice(), global: this.globalMapping
      })
      this.dirty = false
      this.showKeys()
      this.endLearn(!this.activeMapping ? '已保存，鼠标映射已暂停。' :
        notice ? '已保存。' + notice + '。' : '已保存，可在此窗口按鼠标键试用组合键。')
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
        .enabled(this.bindings[this.slot] !== 0).onClick(() => { this.changeAction(0) })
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
          Text(gestures[key % gestures.length]).layoutWeight(3).fontSize(15)
          Text(bindingLabel(this.bindings[key])).layoutWeight(4).fontSize(15)
        }.width('100%').padding(11)
          .backgroundColor(key === this.slot ? '#1F007DFF' : Color.Transparent)
          .border({ width: { left: 3 }, color: key === this.slot ? $r('sys.color.ohos_id_color_emphasize') : Color.Transparent })
          .onClick(() => {
            this.selectSlot(key)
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
            Select(choices(this.scopes)).layoutWeight(1)
              .selected(this.globalMapping ? 1 : 0).value(this.scopes[this.globalMapping ? 1 : 0])
              .onSelect((i: number) => {
                this.globalMapping = i === 1
                this.dirty = true
                this.endLearn(i === 1 ? '保存后，组合键在其他软件里也生效，拖动触发除外。' : '保存后生效。')
              })
            Text(this.activeMapping ? '已启用' : '已暂停').fontSize(14)
            Toggle({ type: ToggleType.Switch, isOn: this.activeMapping })
              .onChange((value: boolean) => {
                this.activeMapping = value
                this.dirty = true
                this.endLearn('保存后生效。')
              })
          }.width('100%')
          if (this.linkText) Text(this.linkText).width('100%').fontSize(13).opacity(0.75)
          Row({ space: 8 }) {
            Text('鼠标按键').width(68)
            Select(choices(this.buttonNames)).layoutWeight(1)
              .selected(buttonIndex(this.slot)).value(this.buttonNames[buttonIndex(this.slot)])
              .onSelect((i: number) => {
                this.selectSlot(bindingSlot(i, 0))
                this.endLearn('')
              })
            if (this.slot !== pair) {
              Select(this.gestureOptions).layoutWeight(1)
                .selected(this.slot % gestures.length).value(gestures[this.slot % gestures.length])
                .onSelect((i: number) => {
                  this.selectSlot(bindingSlot(buttonIndex(this.slot), i))
                  this.endLearn('')
                })
            }
          }.width('100%')
          Row({ space: 8 }) {
            Text('执行操作').width(68)
            Select(this.actionOptions).layoutWeight(1)
              .selected(choicesList.indexOf(this.bindings[this.slot])).value(bindingLabel(this.bindings[this.slot]))
              .onSelect((i: number) => { this.changeAction(choicesList[i]) })
          }.width('100%')
          Row({ space: 8 }) {
            Text('组合键').width(68)
            TextInput({ text: this.keyText, placeholder: '可直接输入，如 Ctrl+Shift+P' }).layoutWeight(1)
              .maxLength(128).onChange((v: string) => { this.typeKeys(v) })
          }.width('100%')
          this.ruleList()
        }.width('100%')
      }.layoutWeight(1).align(Alignment.Top)
      Text(this.hint || '点选一行即可修改。').fontSize(14).width('100%')
      Row({ space: 6 }) {
        Button('恢复默认').fontSize(14).buttonStyle(ButtonStyleMode.TEXTUAL).onClick(() => {
          this.bindings = defaults().bindings
          this.selectSlot(0)
          this.activeMapping = true
          this.globalMapping = false
          this.dirty = true
          this.endLearn('已恢复默认规则，保存后生效。')
        })
        Blank()
        Button('保存设置').fontSize(14).enabled(this.dirty && !this.keyError).onClick(() => { this.saveRules() })
        Button(this.dirty ? '放弃修改' : '返回写字板').fontSize(14).buttonStyle(ButtonStyleMode.NORMAL)
          .onClick(() => { this.closePanel() })
      }.width('100%')
    }.width('100%').constraintSize({ maxWidth: 620 }).height('100%')
      .onMouse((e: MouseEvent) => { this.identify(e) })
  }
}
