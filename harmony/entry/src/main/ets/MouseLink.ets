// Receives button presses straight from a paired Logitech mouse over its own Bluetooth LE service,
// so shortcuts work whatever window the pointer is on. Messages are HID++ 2.0 without the report header.
import { ble, connection, constant } from '@kit.ConnectivityKit'
import { hilog } from '@kit.PerformanceAnalysisKit'

const SERVICE = '00010000-0000-1000-8000-011F2000046D'
const CHARACTERISTIC = '00010001-0000-1000-8000-011F2000046D'
const PACKET = 18
const SOFTWARE_ID = 0x0A
const REPROG_CONTROLS = 0x1B04
// ArkUI button values and the matching Logitech control IDs.
const BUTTONS = [8, 16, 4]
const CIDS = [0x0053, 0x0056, 0x0052]

function pause(ms: number): Promise<void> {
  return new Promise<void>((resolve) => { setTimeout(() => { resolve() }, ms) })
}

export class MouseLink {
  onButton: (button: number, down: boolean) => void = () => {}
  onState: (text: string) => void = () => {}
  private wanted: number[] = []
  private loop?: Promise<void>
  private wake?: () => void
  private client?: ble.GattClientDevice
  private channel?: ble.BLECharacteristic
  private connected: boolean = false
  private waiting?: (packet: Uint8Array) => void
  private feature: number = 0
  private taken: number[] = []
  private held: number[] = []
  private attempt: number = 0

  // Takes over these buttons and keeps reconnecting. An empty list gives them all back.
  update(wanted: number[]): Promise<void> {
    if (wanted.join() !== this.wanted.join()) {
      this.wanted = wanted
      this.wake?.()
    }
    if (!this.loop && this.wanted.length) {
      this.loop = this.run().finally(() => { this.loop = undefined })
    }
    return this.wanted.length ? Promise.resolve() : (this.loop ?? Promise.resolve())
  }

  private async run(): Promise<void> {
    while (this.wanted.length) {
      const goal = this.wanted
      try {
        await this.open()
        await this.take(goal)
        this.onState('鼠标已连接，组合键在所有窗口生效')
        if (this.connected && this.wanted === goal) {
          await new Promise<void>((resolve) => { this.wake = () => { resolve() } })
        }
        if (this.wanted === goal) this.onState('鼠标已断开，正在等待重新连接')
      } catch (e) {
        const reason = (e as Error).message || JSON.stringify(e)
        hilog.warn(0x4D4C, 'MouseLogiLink', '%{public}s', reason)
        if (this.wanted === goal) this.onState('未连上鼠标（' + reason + '），会自动重试')
      }
      this.wake = undefined
      await this.close()
      if (this.wanted === goal) await pause(3000)
    }
    this.onState('')
  }

  private async open(): Promise<void> {
    const mice = connection.getPairedDevices()
      .filter((id: string) => /^MX (Anywhere|Master)/i.test(connection.getRemoteDeviceName(id)))
    if (!mice.length) throw new Error('没有已配对的罗技 MX 鼠标')
    const client = ble.createGattClientDevice(mice[this.attempt++ % mice.length])
    this.client = client
    await this.connect(client)
    const services = await client.getServices()
    const channel = services.find((s: ble.GattService) => s.serviceUuid.toUpperCase() === SERVICE)?.characteristics
      .find((c: ble.BLECharacteristic) => c.characteristicUuid.toUpperCase() === CHARACTERISTIC)
    if (!channel) throw new Error('鼠标不支持')
    this.channel = channel
    client.on('BLECharacteristicChange', (c: ble.BLECharacteristic) => { this.receive(c) })
    await client.setCharacteristicChangeNotification(channel, true)
    this.feature = (await this.request(0, 0, [REPROG_CONTROLS >> 8, REPROG_CONTROLS & 0xFF]))[2]
    if (!this.feature) throw new Error('鼠标不支持')
  }

  private connect(client: ble.GattClientDevice): Promise<void> {
    return new Promise<void>((resolve, reject) => {
      const timer = setTimeout(() => { reject(new Error('不在线')) }, 10000)
      this.wake = () => {
        clearTimeout(timer)
        reject(new Error('已取消'))
      }
      client.on('BLEConnectionStateChange', (s: ble.BLEConnectionChangeState) => {
        if (client !== this.client) return
        if (s.state === constant.ProfileConnectionState.STATE_CONNECTED) {
          this.connected = true
          this.wake = undefined
          clearTimeout(timer)
          resolve()
        } else if (s.state === constant.ProfileConnectionState.STATE_DISCONNECTED) {
          this.connected = false
          clearTimeout(timer)
          reject(new Error('不在线'))
          this.wake?.()
        }
      })
      client.connect()
    })
  }

  private async take(goal: number[]): Promise<void> {
    for (const button of goal) {
      this.taken.push(button)
      await this.divert(button, true)
    }
  }

  private async divert(button: number, on: boolean): Promise<void> {
    const cid = CIDS[BUTTONS.indexOf(button)]
    // Bit 1 allows changing the temporary divert setting, bit 0 is its new value.
    await this.request(this.feature, 3, [cid >> 8, cid & 0xFF, on ? 0x03 : 0x02])
  }

  // Gives the buttons back to the mouse firmware before disconnecting.
  private async close(): Promise<void> {
    const client = this.client
    try {
      for (const button of this.taken) {
        if (this.connected) await this.divert(button, false)
      }
    } catch (e) {
      hilog.warn(0x4D4C, 'MouseLogiLink', 'restore failed: %{public}s', (e as Error).message)
    }
    this.client = undefined
    this.channel = undefined
    this.connected = false
    this.feature = 0
    this.taken = []
    this.held = []
    try {
      client?.off('BLECharacteristicChange')
      client?.off('BLEConnectionStateChange')
      client?.disconnect()
      client?.close()
    } catch (e) {
      hilog.warn(0x4D4C, 'MouseLogiLink', 'close failed: %{public}s', (e as Error).message)
    }
  }

  private async request(feature: number, call: number, args: number[]): Promise<Uint8Array> {
    const client = this.client
    const channel = this.channel
    if (!client || !channel || !this.connected) throw new Error('不在线')
    const packet = new Uint8Array(PACKET)
    packet[0] = feature
    packet[1] = call << 4 | SOFTWARE_ID
    args.forEach((v: number, i: number) => { packet[2 + i] = v })
    const answer = new Promise<Uint8Array>((resolve, reject) => {
      const timer = setTimeout(() => {
        this.waiting = undefined
        reject(new Error('鼠标没有回应'))
      }, 3000)
      this.waiting = (reply: Uint8Array) => {
        const failed = reply[0] === 0xFF && reply[1] === packet[0] && reply[2] === packet[1]
        if (!failed && (reply[0] !== packet[0] || reply[1] !== packet[1])) return
        clearTimeout(timer)
        this.waiting = undefined
        if (failed) reject(new Error('鼠标拒绝，代码 ' + reply[3]))
        else resolve(reply)
      }
    })
    const message: ble.BLECharacteristic = {
      serviceUuid: channel.serviceUuid,
      characteristicUuid: channel.characteristicUuid,
      characteristicValue: packet.buffer as ArrayBuffer,
      descriptors: channel.descriptors
    }
    // Await both together so a timeout is never left unhandled when the write itself fails.
    const done = await Promise.all([answer, client.writeCharacteristicValue(message, ble.GattWriteType.WRITE)])
    return done[0]
  }

  private receive(c: ble.BLECharacteristic): void {
    if (c.characteristicUuid.toUpperCase() !== CHARACTERISTIC) return
    const p = new Uint8Array(c.characteristicValue)
    this.waiting?.(p)
    if (!this.feature || p[0] !== this.feature || p[1] !== 0) return
    // The report lists up to four controls that are down now.
    const down: number[] = []
    for (let i = 2; i < 10; i += 2) {
      const index = CIDS.indexOf(p[i] << 8 | p[i + 1])
      if (index >= 0) down.push(BUTTONS[index])
    }
    const before = this.held
    this.held = down
    before.filter((b: number) => !down.includes(b)).forEach((b: number) => { this.onButton(b, false) })
    down.filter((b: number) => !before.includes(b)).forEach((b: number) => { this.onButton(b, true) })
  }
}

export const mouseLink = new MouseLink()
