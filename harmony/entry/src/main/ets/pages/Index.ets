import { Note, Sync, edit, manifest } from '../Book'
import { account, Config, Cos, saveAccount } from '../Cos'
import { read, write, uuid, readMouse, writeJson } from '../Local'
import { Binding, MouseConfig, MouseMapper, defaults, linkButtons, parseShortcut, sendMessage, tabTarget } from '../Mouse'
import { MouseSettings } from './MouseSettings'
import { mouseLink } from '../MouseLink'
import { keepRunning } from '../Background'
import { abilityAccessCtrl, common } from '@kit.AbilityKit'
import keys from 'libkeys.so'

@Entry
@Component
struct Index {
  @State mouseOpen: boolean = false
  @State mouseNotice: string = ''
  @State linkText: string = ''
  @State linkPress: number = 0
  @StorageProp('active') windowActive: boolean = true
  private learning: boolean = false
  private linkMapper: MouseMapper = new MouseMapper((action: Binding) => { this.runLinkAction(action) })
  @State font: number = 16
  private mousePath: string = ''
  private mouseConfig: MouseConfig = defaults()
  private mapper: MouseMapper = new MouseMapper((action: Binding) => { this.runMouseAction(action) })
  @State notes: Note[] = []
  @State selected: string = ''
  @State title: string = ''
  @State draft: string = ''
  @State status: string = '本地模式'
  @State ready: boolean = false
  @State settings: boolean = false
  @State busy: boolean = false
  @State bucket: string = ''
  @State region: string = ''
  @State access: string = ''
  @State secret: string = ''
  @State syncEnabled: boolean = false
  @StorageProp('foreground') @Watch('lifecycle') foreground: boolean = true
  private path: string = ''
  private device: string = ''
  private dirty: boolean = false
  private revision: number = 0
  private timer: number = -1
  private poll: number = -1
  private config?: Config
  private remote?: Cos
  private sync: Sync = new Sync()

  aboutToAppear(): void {
    this.load()
  }

  private async load(): Promise<void> {
    try {
      this.path = getContext(this).filesDir + '/notes.json'
      const library = read(this.path)
      this.device = library.device
      this.notes = library.notes
      this.select('')
    } catch {
      this.status = '本地读取失败，已暂停写入和同步'
      return
    }
    try {
      this.config = await account()
      if (this.config?.enabled) this.remote = new Cos(this.config)
    } catch {
      this.status = '未能读取云配置，当前仅保存在本机'
    }
    this.mousePath = getContext(this).filesDir + '/mouse.json'
    try {
      this.mouseConfig = readMouse(this.mousePath)
    } catch {
      this.mouseConfig.active = false
      this.status = '鼠标设置读取失败，映射已暂停'
    }
    this.ready = true
    this.applyLink()
    this.lifecycle()
  }

  private lifecycle(): void {
    clearInterval(this.poll)
    if (!this.ready) return
    if (!this.foreground) {
      this.mapper.reset()
      this.flush()
      return
    }
    this.refresh()
    this.poll = setInterval(() => { this.refresh() }, 10000)
  }

  // Starts, changes or stops the Bluetooth link to match the saved rules.
  private async applyLink(): Promise<void> {
    const context = getContext(this) as common.UIAbilityContext
    const wanted = linkButtons(this.mouseConfig)
    this.linkMapper.reset()
    if (wanted.length) {
      try {
        const grant = await abilityAccessCtrl.createAtManager()
          .requestPermissionsFromUser(context, ['ohos.permission.ACCESS_BLUETOOTH'])
        if (grant.authResults[0] !== 0) {
          this.linkText = '未获得蓝牙权限，组合键仅在此窗口生效'
          return
        }
      } catch {
        this.linkText = '无法申请蓝牙权限，组合键仅在此窗口生效'
        return
      }
    }
    mouseLink.onState = (text: string) => { this.linkText = text }
    mouseLink.onButton = (button: number, down: boolean) => { this.handleLink(button, down) }
    await keepRunning(context, wanted.length > 0)
    await mouseLink.update(wanted)
  }

  private handleLink(button: number, down: boolean): void {
    if (this.mouseOpen && this.learning) {
      // A changing value, so pressing the same button twice is still noticed.
      if (down) this.linkPress = (Math.floor(this.linkPress / 32) + 1) * 32 + button
      return
    }
    if (down) this.linkMapper.press(this.mouseConfig, 0, button, 0, 0, Date.now())
    else this.linkMapper.release(this.mouseConfig, 0, button, 0, 0, Date.now())
  }

  private runLinkAction(action: Binding): void {
    if (typeof action === 'string') this.sendShortcut(action)
    else if (this.windowActive) this.runMouseAction(action)
  }

  private sendShortcut(action: string): void {
    const message = sendMessage(keys.send(parseShortcut(action)?.codes ?? [])) || '已发送 ' + action
    if (this.mouseOpen) this.mouseNotice = message
    else this.status = message
  }

  aboutToDisappear(): void {
    mouseLink.update([])
    this.mapper.reset()
    clearInterval(this.poll)
    this.revision++
    this.flush()
  }

  private select(id: string): void {
    this.mapper.reset()
    if (!this.flush()) return
    const n = this.notes.find(item => item.id === id && item.title.length > 0) ||
      this.notes.find(item => item.title.length > 0)
    this.selected = n?.id || ''
    this.title = n?.title || ''
    this.draft = n?.text || ''
  }

  private changed(): void {
    this.revision++
    this.dirty = true
    this.status = '待保存'
    clearTimeout(this.timer)
    this.timer = setTimeout(() => {
      if (this.flush()) this.refresh()
    }, 450)
  }

  private persist(next: Note[]): boolean {
    try {
      write(this.path, this.device, next)
      this.notes = next
      this.revision++
      this.status = this.remote ? '已保存到本机，待同步' : '已保存到本机'
      return true
    } catch {
      this.status = '保存失败，请检查本机空间'
      return false
    }
  }

  private flush(remove: boolean = false): boolean {
    clearTimeout(this.timer)
    if (!this.dirty && !remove) return true
    const n = this.notes.find(item => item.id === this.selected)
    if (!n) return false
    const title = this.title.trim() || n.title
    try {
      const updated = edit(n, this.device, uuid(), remove ? '' : title, remove ? '' : this.draft)
      if (!this.persist(this.notes.map(item => item.id === n.id ? updated : item))) return false
      if (!remove && !this.title.trim()) this.title = title
      this.dirty = false
      return true
    } catch {
      this.status = '标题限 128 字，正文限 1 MiB 纯文本'
      return false
    }
  }

  private createNote(): void {
    if (!this.flush()) return
    const blank: Note = { id: uuid(), version: '', clock: {}, title: '', text: '' }
    const n = edit(blank, this.device, uuid(), '笔记 ' + (this.notes.length + 1), '')
    if (this.persist(this.notes.concat(n))) {
      this.select(n.id)
      this.refresh()
    }
  }

  private remove(): void {
    this.mapper.reset()
    const id = this.selected
    AlertDialog.show({
      title: '删除这篇笔记？',
      message: '开启同步后，其他设备也会删除这篇笔记。',
      primaryButton: { value: '取消', action: () => {} },
      secondaryButton: { value: '删除', action: () => {
        if (this.selected === id && this.flush(true)) {
          this.select('')
          this.refresh()
        }
      } }
    })
  }

  private async refresh(): Promise<void> {
    if (!this.remote || this.busy || this.dirty || this.settings || !this.foreground) return
    const revision = this.revision
    this.busy = true
    try {
      const next = await this.sync.run(this.remote, this.device, this.notes)
      if (revision !== this.revision || !this.foreground) return
      if (manifest(next) !== manifest(this.notes)) {
        if (!this.persist(next)) return
        this.select(this.selected)
      }
      this.status = '已同步'
    } catch {
      if (revision === this.revision) this.status = '同步失败，已保留本机内容，稍后重试'
    } finally {
      this.busy = false
    }
  }

  private configure(): void {
    this.mapper.reset()
    if (!this.flush()) return
    this.bucket = this.config?.bucket || ''
    this.region = this.config?.region || ''
    this.access = this.config?.access || ''
    this.secret = ''
    this.syncEnabled = this.config?.enabled ?? true
    this.settings = true
    this.status = '启用后，本机笔记将与所填存储桶合并'
  }

  private async apply(): Promise<void> {
    this.busy = true
    try {
      const cfg: Config = {
        bucket: this.bucket.trim(), region: this.region.trim(), access: this.access.trim(),
        secret: this.secret.trim() || this.config?.secret || '', enabled: this.syncEnabled
      }
      let remote: Cos | undefined = undefined
      if (cfg.enabled) {
        if (!this.secret.trim() && (cfg.access !== this.config?.access ||
          cfg.bucket !== this.config?.bucket || cfg.region !== this.config?.region)) {
          this.status = '首次连接或更改存储桶、地域、账号时请填写 SecretKey'
          return
        }
        remote = new Cos(cfg)
        await remote.list()
      } else if (this.config) {
        cfg.bucket = this.config.bucket
        cfg.region = this.config.region
        cfg.access = this.config.access
        cfg.secret = this.config.secret
      } else {
        this.settings = false
        this.secret = ''
        this.status = '本地模式'
        return
      }
      await saveAccount(cfg)
      this.config = cfg
      this.remote = remote
      this.sync = new Sync()
      this.secret = ''
      this.settings = false
      this.status = cfg.enabled ? '已连接' : '本地模式'
    } catch {
      this.status = '配置未保存，请检查凭据、权限和网络'
    } finally {
      this.busy = false
    }
    this.refresh()
  }

  @Builder
  options() {
    Scroll() {
      Column({ space: 12 }) {
        Text('腾讯云 COS').fontSize(22)
        Row({ space: 12 }) {
          Text('云同步')
          Toggle({ type: ToggleType.Switch, isOn: this.syncEnabled })
            .onChange((v: boolean) => { this.syncEnabled = v })
        }
        TextInput({ text: this.bucket, placeholder: '存储桶名称，含 APPID' })
          .onChange((v: string) => { this.bucket = v })
        TextInput({ text: this.region, placeholder: '地域，如 ap-shanghai' })
          .onChange((v: string) => { this.region = v })
        TextInput({ text: this.access, placeholder: 'SecretId' })
          .onChange((v: string) => { this.access = v })
        TextInput({ text: this.secret, placeholder: 'SecretKey，留空沿用已保存的密钥' })
          .type(InputType.Password).onChange((v: string) => { this.secret = v })
        Text(this.status)
        Row({ space: 12 }) {
          Button('取消').onClick(() => {
            this.secret = ''
            this.settings = false
            this.status = this.remote ? '待同步' : '本地模式'
          })
          Button(this.syncEnabled ? '测试并同步' : '保存').onClick(() => { this.apply() })
        }
      }.enabled(!this.busy)
    }.layoutWeight(1)
  }

  private runMouseAction(action: Binding): void {
    if (!this.ready || !this.foreground || this.settings || !this.mouseConfig.active) return
    if (typeof action === 'string') {
      this.sendShortcut(action)
    } else if (this.mouseOpen) {
      this.mouseNotice = '已识别，该操作请返回写字板使用。'
    } else if (action === 3) {
      this.createNote()
    } else if (action === 4) {
      if (this.flush()) this.refresh()
    } else if (action >= 7) {
      this.font = action === 9 ? 16 : Math.min(36, Math.max(12, this.font + (action === 7 ? 2 : -2)))
    } else {
      const ids = this.notes.filter(n => n.title.length > 0).map(n => n.id)
      const target = tabTarget(ids, this.selected, action)
      if (target && target !== this.selected) this.select(target)
    }
  }

  private handleMouse(e: MouseEvent): void {
    if (!this.ready || this.settings || !this.foreground) return
    if (e.action === MouseAction.Press) {
      this.mapper.press(this.mouseConfig, e.deviceId, e.button, e.windowX, e.windowY, Date.now())
    } else if (e.action === MouseAction.Release) {
      this.mapper.release(this.mouseConfig, e.deviceId, e.button, e.windowX, e.windowY, Date.now())
    }
  }

  private openMouse(): void {
    if (!this.flush()) return
    this.mapper.reset()
    this.mouseNotice = ''
    this.mouseOpen = true
  }

  private saveMouse(next: MouseConfig): string {
    writeJson(this.mousePath, JSON.stringify(next))
    this.mouseConfig = next
    this.applyLink()
    if (!next.active || !next.bindings.some((b: Binding) => typeof b === 'string')) return ''
    // An empty list only asks for the system permission.
    return sendMessage(keys.send([]))
  }

  build() {
    Column({ space: 8 }) {
      if (this.mouseOpen) {
        MouseSettings({
          initial: this.mouseConfig,
          notice: this.mouseNotice,
          linkText: this.linkText,
          linkPress: this.linkPress,
          learningChanged: (on: boolean) => { this.learning = on },
          persistConfig: (next: MouseConfig): string => this.saveMouse(next),
          closePanel: () => {
            this.learning = false
            this.mouseOpen = false
          }
        }).layoutWeight(1)
      } else if (this.settings) {
        this.options()
      } else {
        Row({ space: 8 }) {
          Button('新建').enabled(this.ready).onClick(() => { this.createNote() })
            .keyboardShortcut('N', [ModifierKey.CTRL], () => {
              if (this.ready) this.createNote()
            })
          Button('鼠标').enabled(this.ready).onClick(() => { this.openMouse() })
          Blank()
          Button(this.busy ? '同步中' : '云设置').enabled(this.ready && !this.busy)
            .onClick(() => { this.configure() })
        }.width('100%')
        Scroll() {
          Row({ space: 14 }) {
            ForEach(this.notes, (n: Note) => {
              if (n.title.length > 0) {
                Text(n.title).maxLines(1).constraintSize({ maxWidth: 180 })
                  .textOverflow({ overflow: TextOverflow.Ellipsis })
                  .fontWeight(this.selected === n.id ? FontWeight.Bold : FontWeight.Normal)
                  .padding(8).onClick(() => { this.select(n.id) })
              }
            }, (n: Note) => n.id + n.title)
          }
        }.scrollable(ScrollDirection.Horizontal).width('100%').align(Alignment.Start)
        if (this.selected.length > 0) {
          Row() {
            // Text fields keep mouse events from reaching the page, so they forward them here.
            TextInput({ text: this.title, placeholder: '标题' }).layoutWeight(1).maxLength(128)
              .onMouse((e: MouseEvent) => { this.handleMouse(e) })
              .onChange((v: string) => { this.title = v; this.changed() })
            Button('删除').onClick(() => { this.remove() })
          }
          TextArea({ text: this.draft, placeholder: '开始输入' })
            .keyboardShortcut('S', [ModifierKey.CTRL], () => {
              if (this.flush()) this.refresh()
            })
            .layoutWeight(1).width('100%').fontSize(this.font).lineHeight(this.font + 6)
            .backgroundColor(Color.Transparent)
            .onMouse((e: MouseEvent) => { this.handleMouse(e) })
            .onChange((v: string) => { this.draft = v; this.changed() })
        } else {
          Text('新建笔记，或在云设置中连接已有笔记').layoutWeight(1)
        }
        if (this.linkText) Text(this.linkText).fontSize(13)
        Text(this.status).fontSize(13)
      }
    }.padding(12).width('100%').height('100%')
      .onMouse((e: MouseEvent) => { this.handleMouse(e) })
      .onHover((inside: boolean) => {
        if (!inside) this.mapper.reset()
      })
  }
}
