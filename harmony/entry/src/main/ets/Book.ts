export interface Note {
  id: string
  version: string
  clock: Record<string, number>
  title: string
  text: string
}

export interface Remote {
  list(): Promise<Map<string, string>>
  get(key: string): Promise<string>
  put(key: string, value: string): Promise<void>
}

export const indexes = 'mouselogi/notes/manifests/'
export const bodies = 'mouselogi/notes/documents/'
const idPattern = /^[a-f0-9]{32}$/

export function check(ok: boolean): void {
  if (!ok) throw new Error('笔记数据格式错误')
}

export function checkText(text: string): void {
  if (text.includes('\0') || text.length > 1048576 ||
    encodeURIComponent(text).replace(/%[0-9A-F]{2}/g, 'x').length > 1048576) {
    throw new Error('笔记需为 1 MiB 以内的纯文本')
  }
}

export function validate(n: Note): void {
  check(idPattern.test(n.id) && idPattern.test(n.version))
  check(n.title.length <= 128 && !/[\t\r\n\0]/.test(n.title) && (!n.title || !!n.title.trim()))
  check(Object.keys(n.clock).length > 0)
  for (const key of Object.keys(n.clock)) {
    check(idPattern.test(key) && Number.isSafeInteger(n.clock[key]) && n.clock[key] > 0)
  }
}

export function edit(n: Note, device: string, version: string, title: string, text: string): Note {
  checkText(text)
  const clock: Record<string, number> = Object.assign({}, n.clock)
  clock[device] = (clock[device] || 0) + 1
  const updated: Note = { id: n.id, version, clock, title, text }
  validate(updated)
  return updated
}

export function manifest(notes: Note[]): string {
  let out = 'MouseLogi/1\n'
  const sorted = notes.slice().sort((a, b) => a.id < b.id ? -1 : 1)
  for (const n of sorted) {
    validate(n)
    const clock = Object.keys(n.clock).sort().map(k => k + ':' + n.clock[k] + ',').join('')
    out += n.id + '\t' + n.version + '\t' + clock + '\t' + n.title + '\n'
  }
  checkText(out)
  return out
}

export function parse(data: string): Note[] {
  checkText(data)
  const lines = data.split('\n')
  check(lines.shift() === 'MouseLogi/1' && lines.pop() === '')
  const ids = new Set<string>()
  return lines.map(line => {
    const f = line.split('\t')
    check(f.length === 4 && !ids.has(f[0]))
    ids.add(f[0])
    const clock: Record<string, number> = {}
    const entries = f[2].split(',')
    check(entries.pop() === '')
    for (const entry of entries) {
      check(/^[a-f0-9]{32}:[1-9][0-9]*$/.test(entry))
      const key = entry.substring(0, 32)
      check(!clock[key])
      clock[key] = Number(entry.substring(33))
    }
    const note: Note = { id: f[0], version: f[1], clock, title: f[3], text: '' }
    validate(note)
    return note
  })
}

function covers(a: Note, b: Note): boolean {
  return Object.keys(b.clock).every(k => (a.clock[k] || 0) >= b.clock[k])
}

// Windows uses version IDs to break ties and to identify conflict copies.
export function merge(book: Map<string, Note>, remote: Note[]): void {
  for (const incoming of remote) {
    const current = book.get(incoming.id)
    if (!current || covers(incoming, current) && !covers(current, incoming)) {
      book.set(incoming.id, incoming)
      continue
    }
    if (covers(current, incoming)) continue
    const take = !incoming.title !== !current.title ? !incoming.title : incoming.version > current.version
    const winner = take ? incoming : current
    const other = take ? current : incoming
    const clock: Record<string, number> = Object.assign({}, winner.clock)
    for (const key of Object.keys(other.clock)) clock[key] = Math.max(clock[key] || 0, other.clock[key])
    book.set(winner.id, { ...winner, clock })
    if (other.title && !book.has(other.version) && !remote.some(n => n.id === other.version)) {
      let title = other.title + '（冲突副本）'
      if (title.length > 128) title = '冲突副本 ' + other.version.substring(0, 8)
      book.set(other.version, { ...other, id: other.version, title })
    }
  }
}

interface CachedIndex {
  tag: string
  notes: Note[]
}

export class Sync {
  private cache = new Map<string, CachedIndex>()

  async run(api: Remote, device: string, notes: Note[]): Promise<Note[]> {
    check(idPattern.test(device))
    const own = indexes + device + '.tsv'
    const tags = await api.list()
    const published = new Set<string>()
    const book = new Map<string, Note>()
    const local = new Map<string, string>()
    for (const n of notes) {
      book.set(n.id, n)
      if (n.title) local.set(n.version, n.text)
    }
    for (const key of Array.from(tags.keys()).sort()) {
      check(key.startsWith(indexes) && /^[0-9a-f]{32}\.tsv$/.test(key.substring(indexes.length)))
      const tag = tags.get(key)!
      let entry = this.cache.get(key)
      if (!entry || entry.tag !== tag) {
        entry = { tag, notes: parse(await api.get(key)) }
        this.cache.set(key, entry)
      }
      entry.notes.forEach(n => published.add(n.version))
      merge(book, entry.notes)
    }
    const next: Note[] = []
    for (const n of Array.from(book.values())) {
      let text = ''
      if (n.title) {
        const key = bodies + n.version + '.txt'
        text = local.get(n.version) ?? await api.get(key)
        checkText(text)
        if (!published.has(n.version)) await api.put(key, text)
      }
      next.push({ ...n, text })
    }
    const index = manifest(next)
    if (next.length && (!tags.has(own) || manifest(this.cache.get(own)!.notes) !== index)) {
      await api.put(own, index)
      this.cache.delete(own)
    }
    return next
  }
}

export function page(xml: string, tags: Map<string, string>): string {
  function field(row: string, name: string): string {
    const start = row.indexOf('<' + name + '>')
    const end = row.indexOf('</' + name + '>')
    check(start >= 0 && end > start)
    return row.substring(start + name.length + 2, end)
  }
  for (const row of xml.split('<Contents>').slice(1)) {
    const key = field(row, 'Key')
    if (key.startsWith(indexes) && /^[0-9a-f]{32}\.tsv$/.test(key.substring(indexes.length))) {
      tags.set(key, field(row, 'ETag'))
    }
  }
  if (field(xml, 'IsTruncated') === 'false') return ''
  const marker = field(xml, 'NextMarker')
  check(/^[a-z0-9/.-]+$/.test(marker))
  return marker
}

export type Digest = (data: string, key: string) => Promise<string>

export async function authorize(access: string, secret: string, host: string, method: string,
  path: string, query: string, now: number, digest: Digest): Promise<string> {
  const period = (now - 60) + ';' + (now + 600)
  const params = query.split('&').map(v => v.split('=')[0]).join(';')
  const canonical = method + '\n' + path + '\n' + query + '\nhost=' + host + '\n'
  const sign = 'sha1\n' + period + '\n' + await digest(canonical, '') + '\n'
  const signature = await digest(sign, await digest(period, secret))
  return 'q-sign-algorithm=sha1&q-ak=' + access + '&q-sign-time=' + period + '&q-key-time=' +
    period + '&q-header-list=host&q-url-param-list=' + params + '&q-signature=' + signature
}
