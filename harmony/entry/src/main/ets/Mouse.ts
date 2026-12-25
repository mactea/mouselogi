// ArkUI MouseButton values. Primary and secondary buttons are never mapped.
export const buttons = [8, 16, 4]
export const names = ['后侧键', '前侧键', '中键']
export const gestures = ['单击', '双击', '长按', '向左拖动', '向右拖动', '向上拖动', '向下拖动']
export const actions = ['不执行', '上一标签', '下一标签', '新建笔记', '保存并同步', '首个标签', '末个标签', '放大文字', '缩小文字', '还原字号']
export const pair = buttons.length * gestures.length

// The last stored slot is the side-button chord, not a fourth set of gestures.
export function buttonIndex(slot: number): number {
  return Math.floor(slot / gestures.length)
}

export function bindingSlot(button: number, gesture: number): number {
  return button === buttons.length ? pair : button * gestures.length + gesture
}

export function mappedSlots(bindings: number[]): number[] {
  return bindings.map((action, slot) => action > 0 ? slot : -1).filter(slot => slot >= 0)
}

export interface MouseConfig {
  active: boolean
  bindings: number[]
}

export function defaults(): MouseConfig {
  const bindings = new Array<number>(pair + 1).fill(0)
  bindings[0] = 1
  bindings[gestures.length] = 2
  bindings[2 * gestures.length] = 4
  return { active: true, bindings }
}

export function decodeConfig(json: string): MouseConfig {
  const c = JSON.parse(json) as MouseConfig
  if (typeof c.active !== 'boolean' || !Array.isArray(c.bindings) || c.bindings.length !== pair + 1 ||
    !c.bindings.every(v => Number.isInteger(v) && v >= 0 && v < actions.length)) {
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
  private fire: (action: number) => void

  constructor(fire: (action: number) => void) {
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
