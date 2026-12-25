import { fileIo as fs } from '@kit.CoreFileKit'
import { util } from '@kit.ArkTS'
import { Note, manifest, check, checkText } from './Book'
import { bytes } from './Cos'
import { decodeConfig, defaults, MouseConfig } from './Mouse'

export function uuid(): string {
  return util.generateRandomUUID(true).toLowerCase().replace(/-/g, '')
}

export interface Library {
  device: string
  notes: Note[]
}

export function read(path: string): Library {
  if (!fs.accessSync(path)) return { device: uuid(), notes: [] }
  const library = JSON.parse(fs.readTextSync(path)) as Library
  check(/^[a-f0-9]{32}$/.test(library.device))
  manifest(library.notes)
  const ids = new Set<string>()
  for (const n of library.notes) {
    check(!ids.has(n.id))
    ids.add(n.id)
    checkText(n.text)
  }
  return library
}

export function write(path: string, device: string, notes: Note[]): void {
  const library: Library = { device, notes }
  writeJson(path, JSON.stringify(library))
}

export function readMouse(path: string): MouseConfig {
  return fs.accessSync(path) ? decodeConfig(fs.readTextSync(path)) : defaults()
}

export function writeJson(path: string, json: string): void {
  const data = bytes(json)
  const file = fs.openSync(path + '.tmp', fs.OpenMode.CREATE | fs.OpenMode.WRITE_ONLY | fs.OpenMode.TRUNC)
  try {
    check(fs.writeSync(file.fd, data.buffer as ArrayBuffer) === data.byteLength)
    fs.fsyncSync(file.fd)
  } finally {
    fs.closeSync(file)
  }
  fs.renameSync(path + '.tmp', path)
}
