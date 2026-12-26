// ArkUI MouseButton values. Primary and secondary buttons are never mapped.
export const buttons = [8, 16, 4]
export const names = ['后侧键', '前侧键', '中键']
export const gestures = ['单击', '双击', '长按', '向左拖动', '向右拖动', '向上拖动', '向下拖动']
export const actions = ['不执行', '上一标签', '下一标签', '新建笔记', '保存并同步', '首个标签', '末个标签', '放大文字', '缩小文字', '还原字号']
export const pair = buttons.length * gestures.length

// A rule runs an in-app action (index into actions, 0 = none) or sends a canonical shortcut such as "Ctrl+C".
export type Binding = number | string

export interface Shortcut {
  label: string
  codes: number[]
}

// Same presets as the Windows settings window.
export const presets = [
  ['后退', 'Alt+Left'], ['前进', 'Alt+Right'], ['复制', 'Ctrl+C'], ['粘贴', 'Ctrl+V'], ['关闭标签页', 'Ctrl+W'],
  ['撤销', 'Ctrl+Z'], ['截图', 'Win+Shift+S'], ['显示桌面', 'Win+D'], ['切换窗口', 'Alt+Tab'],
  ['重新打开标签页', 'Ctrl+Shift+T'], ['保存', 'Ctrl+S'], ['全选', 'Ctrl+A'], ['任务视图', 'Win+Tab'],
  ['上一个标签页', 'Ctrl+Shift+Tab'], ['下一个标签页', 'Ctrl+Tab']
]

// Accepted spellings (first one is canonical) and HarmonyOS key codes, matching src/Mapping.h.
const modifierKeys: [string, number][] = [
  ['Ctrl,Control', 2072], ['Shift', 2047], ['Alt,Menu,LeftAlt,LAlt', 2045], ['RightAlt,RAlt,AltGr', 2046],
  ['Win,Windows,Cmd,Command', 2076]
]
const namedKeys: [string, number][] = [
  ['Backspace,Back', 2055], ['Tab', 2049], ['Enter,Return', 2054], ['Esc,Escape', 2070], ['Space', 2050],
  ['PageUp,PgUp', 2068], ['PageDown,PgDn', 2069], ['End', 2082], ['Home', 2081], ['Left', 2014], ['Up', 2012],
  ['Right', 2015], ['Down', 2013], ['Insert,Ins', 2083], ['Delete,Del', 2071], ['Plus', 2058], ['Minus', 2057],
  ['Comma', 2043], ['Period', 2044], ['Slash', 2064], ['Semicolon', 2062], ['Quote', 2063], ['Backtick', 2056],
  ['LBracket', 2059], ['RBracket', 2060], ['Backslash', 2061]
]

function lookup(keys: [string, number][], token: string): [string, number] | undefined {
  for (const [spellings, code] of keys) {
    const names = spellings.split(',')
    if (names.some(name => name.toUpperCase() === token)) return [names[0], code]
  }
  return undefined
}

function plainKey(token: string): [string, number] | undefined {
  if (/^[A-Z]$/.test(token)) return [token, 2017 + token.charCodeAt(0) - 65]
  if (/^[0-9]$/.test(token)) return [token, 2000 + Number(token)]
  if (/^F([1-9]|1[0-9]|2[0-4])$/.test(token)) {
    const n = Number(token.slice(1))
    return [token, n <= 12 ? 2089 + n : 2803 + n]
  }
  return lookup(namedKeys, token)
}

// Codes are in press order, modifiers first. Returns undefined for anything unrecognized.
export function parseShortcut(text: string): Shortcut | undefined {
  const modifiers = new Map<number, string>()
  const keys = new Map<number, string>()
  for (const part of text.split('+')) {
    const token = part.replace(/[\s_-]/g, '').toUpperCase()
    const modifier = lookup(modifierKeys, token)
    const key = modifier || plainKey(token)
    if (!key) return undefined
    const target = modifier ? modifiers : keys
    if (!target.has(key[1])) target.set(key[1], key[0])
  }
  if (modifiers.size + keys.size > 16) return undefined
  return {
    label: [...modifiers.values(), ...keys.values()].join('+'),
    codes: [...modifiers.keys(), ...keys.keys()]
  }
}

export function bindingLabel(binding: Binding): string {
  if (typeof binding === 'number') return actions[binding]
  const preset = presets.find(p => p[1] === binding)
  return preset ? preset[0] + '  ' + binding : binding
}

// Rows of the action list: in-app actions, then shortcut presets.
export const choicesList: Binding[] = [...actions.map((_, i): Binding => i), ...presets.map((p): Binding => p[1])]

export function sendMessage(code: number): string {
  if (code === 0) return ''
  if (code === 3900005 || code === 3900006) return '请在系统弹窗中允许本应用控制输入，组合键才会生效'
  if (code === 3900008) return '其他应用正在使用输入控制权限，请先关闭它'
  if (code === 801) return '发送组合键需要鸿蒙电脑（API 20 及以上）'
  return '组合键发送失败，错误码 ' + code
}

// The last stored slot is the side-button chord, not a fourth set of gestures.
export function buttonIndex(slot: number): number {
  return Math.floor(slot / gestures.length)
}

export function bindingSlot(button: number, gesture: number): number {
  return button === buttons.length ? pair : button * gestures.length + gesture
}

export function mappedSlots(bindings: Binding[]): number[] {
  return bindings.map((action, slot) => action ? slot : -1).filter(slot => slot >= 0)
}

export interface MouseConfig {
  active: boolean
  bindings: Binding[]
  // Also handle the buttons in other windows, over the Logitech Bluetooth link.
  global: boolean
}

// Buttons the link has to take over: only those with a shortcut it can send from any window.
// Drag directions are left out because the link reports no movement.
export function linkButtons(config: MouseConfig): number[] {
  if (!config.active || !config.global) return []
  return buttons.filter((button, i) => {
    const base = i * gestures.length
    return config.bindings.slice(base, base + 3).some(b => typeof b === 'string') ||
      (button !== 4 && typeof config.bindings[pair] === 'string')
  })
}

export function defaults(): MouseConfig {
  const bindings = new Array<Binding>(pair + 1).fill(0)
  bindings[0] = 1
  bindings[gestures.length] = 2
  bindings[2 * gestures.length] = 4
  return { active: true, bindings, global: false }
}

export function decodeConfig(json: string): MouseConfig {
  const c = JSON.parse(json) as MouseConfig
  c.global ??= false
  if (typeof c.active !== 'boolean' || typeof c.global !== 'boolean' || !Array.isArray(c.bindings) || c.bindings.length !== pair + 1 ||
    !c.bindings.every(v => typeof v === 'string' ? parseShortcut(v)?.label === v :
      Number.isInteger(v) && v >= 0 && v < actions.length)) {
    throw new Error('Invalid mouse configuration')
  }
  return c
}

export function tabTarget(ids: string[], current: string, action: number): string {
  if (!ids.length) return ''
  if (action === 5) return ids[0]
  if (action === 6) return ids[ids.length - 1]
  const step = action === 1 ? -1 : 1
  return ids[(ids.indexOf(current) + ids.length + step) % ids.length]
}

interface Press {
  button: number
  x: number
  y: number
  at: number
}

export class MouseMapper {
  private down?: Press
  private pending = -1
  private timer = -1
  private device = -1
  private fire: (action: Binding) => void

  constructor(fire: (action: Binding) => void) {
    this.fire = fire
  }

  reset(): void {
    this.down = undefined
    this.pending = -1
    clearTimeout(this.timer)
  }

  press(config: MouseConfig, device: number, button: number, x: number, y: number, now: number): void {
    if (!config.active || !buttons.includes(button)) return
    if (this.device !== device) this.reset()
    this.device = device
    if (this.down && this.down.button + button === 24 && config.bindings[pair] &&
      now - this.down.at < 500) {
      this.reset()
      this.fire(config.bindings[pair])
      return
    }
    this.down = { button, x, y, at: now }
  }

  release(config: MouseConfig, device: number, button: number, x: number, y: number, now: number): void {
    const start = this.down
    if (!config.active || !start || device !== this.device || button !== start.button) return
    this.down = undefined
    const base = buttons.indexOf(button) * gestures.length
    const dx = x - start.x
    const dy = y - start.y
    const horizontal = Math.abs(dx) >= Math.abs(dy)
    const dir = horizontal ? (dx < 0 ? 3 : 4) : (dy < 0 ? 5 : 6)
    const map = config.bindings
    if (Math.max(Math.abs(dx), Math.abs(dy)) >= 45 && map[base + dir]) {
      this.fire(map[base + dir])
    } else if (now - start.at >= 500 && map[base + 2]) {
      this.fire(map[base + 2])
    } else if (!map[base + 1]) {
      if (map[base]) this.fire(map[base])
    } else if (this.pending === base) {
      this.reset()
      this.fire(map[base + 1])
    } else {
      const previous = this.pending
      this.reset()
      if (previous >= 0 && map[previous]) this.fire(map[previous])
      this.pending = base
      this.timer = setTimeout(() => {
        this.pending = -1
        if (map[base]) this.fire(map[base])
      }, 300)
    }
  }
}
