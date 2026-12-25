import { Note, Sync, edit, manifest } from '../Book'
import { account, Config, Cos, saveAccount } from '../Cos'
import { read, write, uuid } from '../Local'

@Entry
@Component
struct Index {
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
  @State enabled: boolean = false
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
    this.ready = true
    this.lifecycle()
  }

  private lifecycle(): void {
    clearInterval(this.poll)
    if (!this.ready) return
    if (!this.foreground) {
      this.flush()
      return
    }
    this.refresh()
    this.poll = setInterval(() => { this.refresh() }, 10000)
  }

  aboutToDisappear(): void {
    clearInterval(this.poll)
    this.revision++
    this.flush()
  }

  private select(id: string): void {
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

  private create(): void {
    if (!this.flush()) return
    const blank: Note = { id: uuid(), version: '', clock: {}, title: '', text: '' }
    const n = edit(blank, this.device, uuid(), '笔记 ' + (this.notes.length + 1), '')
    if (this.persist(this.notes.concat(n))) {
      this.select(n.id)
      this.refresh()
    }
  }

  private remove(): void {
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
    if (!this.flush()) return
    this.bucket = this.config?.bucket || ''
    this.region = this.config?.region || ''
    this.access = this.config?.access || ''
    this.secret = ''
    this.enabled = this.config?.enabled ?? true
    this.settings = true
    this.status = '启用后，本机笔记将与所填存储桶合并'
  }

  private async apply(): Promise<void> {
    this.busy = true
    try {
      const cfg: Config = {
        bucket: this.bucket.trim(), region: this.region.trim(), access: this.access.trim(),
        secret: this.secret.trim() || this.config?.secret || '', enabled: this.enabled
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
          Toggle({ type: ToggleType.Switch, isOn: this.enabled })
            .onChange((v: boolean) => { this.enabled = v })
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
          Button(this.enabled ? '测试并同步' : '保存').onClick(() => { this.apply() })
        }
      }.enabled(!this.busy)
    }.layoutWeight(1)
  }

  build() {
    Column({ space: 8 }) {
      if (this.settings) {
        this.options()
      } else {
        Row({ space: 8 }) {
          Button('新建').enabled(this.ready).onClick(() => { this.create() })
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
            TextInput({ text: this.title, placeholder: '标题' }).layoutWeight(1).maxLength(128)
              .onChange((v: string) => { this.title = v; this.changed() })
            Button('删除').onClick(() => { this.remove() })
          }
          TextArea({ text: this.draft, placeholder: '开始输入' })
            .layoutWeight(1).width('100%').fontSize(16).lineHeight(22)
            .backgroundColor(Color.Transparent)
            .onChange((v: string) => { this.draft = v; this.changed() })
        } else {
          Text('新建笔记，或在云设置中连接已有笔记').layoutWeight(1)
        }
        Text(this.status).fontSize(13)
      }
    }.padding(12).width('100%').height('100%')
  }
}
