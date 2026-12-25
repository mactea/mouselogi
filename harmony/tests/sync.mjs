import { strict as assert } from 'node:assert'
import { test } from 'node:test'
import { createHash, createHmac } from 'node:crypto'
import { Sync, indexes, bodies, authorize, edit, manifest, parse, page, checkText } from '../entry/src/main/ets/Book.ts'

const id = c => c.repeat(32)
const a = id('a'), b = id('b')
const note = edit({id:id('0'), clock:{}}, a, id('1'), '脚本', '中文\r\n🌏')
const tsv = 'MouseLogi/1\n' + note.id + '\t' + note.version + '\t' + a + ':1,\t脚本\n'
class Cloud {
  objects = new Map()
  writes = []
  reads = []
  async list() {
    return new Map([...this.objects].filter(([key]) => key.startsWith(indexes)))
  }
  async get(key) {
    this.reads.push(key)
    assert(this.objects.has(key))
    return this.objects.get(key)
  }
  async put(key, value) {
    this.writes.push(key)
    this.objects.set(key, value)
  }
}

test('Windows NotesTests.cpp signature', async () => {
  const digest = async (data, key) => (key ? createHmac('sha1', key) : createHash('sha1')).update(data).digest('hex')
  const auth = await authorize('test','test-secret','notes-123456.cos.ap-guangzhou.myqcloud.com',
    'get','/','prefix=mouselogi%2Fnotes%2Fmanifests%2F',1700000000,digest)
  assert(auth.endsWith('q-url-param-list=prefix&q-signature=f9ad677b00e177d7f0b831a66be42c4877733fa2'), auth)
})

test('Windows TSV, malformed inputs and UTF-8 size', () => {
  assert.equal(manifest([note]),tsv)
  assert.equal(manifest(parse(tsv)),tsv)
  assert.throws(() => parse(tsv.replace(':1,',':0,')))
  assert.throws(() => parse(tsv.replace(note.id,'../')))
  assert.throws(() => checkText('字'.repeat(350000)))
  assert.throws(() => checkText('a\0b'))
})

test('COS pagination', () => {
  const key = indexes + a + '.tsv'
  const tags = new Map()
  const row = '<Contents><Key>'+key+'</Key><ETag>v1</ETag></Contents>'
  assert.equal(page(row+'<IsTruncated>true</IsTruncated><NextMarker>'+key+'</NextMarker>',tags),key)
  assert.equal(tags.get(key),'v1')
  assert.equal(page('<IsTruncated>false</IsTruncated>',tags),'')
})

test('two tabs, empty body, immutable bodies first, unchanged cache', async () => {
  const cloud = new Cloud(), sync = new Sync()
  const notes = [note, edit({id:id('2'), clock:{}},a,id('3'),'空','')]
  await sync.run(cloud,a,notes)
  assert.deepEqual(cloud.writes,[bodies+id('1')+'.txt',bodies+id('3')+'.txt',indexes+a+'.tsv'])
  const next = await sync.run(cloud,b,[])
  assert.deepEqual(next,notes)
  await sync.run(cloud,b,next)
  cloud.reads = []
  cloud.writes = []
  await sync.run(cloud,b,next)
  assert.deepEqual(cloud.reads,[])
  assert.deepEqual(cloud.writes,[])
})

for (const deletion of [false,true]) {
  test(deletion ? 'delete vs edit keeps edited copy' : 'concurrent edits converge', async () => {
    const cloud = new Cloud(), left = new Sync(), right = new Sync()
    await left.run(cloud,a,[note])
    const [other] = await right.run(cloud,b,[])
    const newer = edit(note,a,id('5'),deletion?'':'标题',deletion?'':'A')
    const peer = edit(other,b,id('4'),'标题','B')
    await left.run(cloud,a,[newer])
    const merged = await right.run(cloud,b,[peer])
    assert.equal(merged.length,2)
    assert.equal(merged.find(n => n.id === id('4')).text,'B')
    assert.equal(merged.find(n => n.id === note.id).title,newer.title)
    assert.equal(manifest(await left.run(cloud,a,[newer])),manifest(merged))
  })
}

test('failed body PUT cannot publish manifest, retry works', async () => {
  const cloud = new Cloud(), sync = new Sync()
  cloud.put = async () => { throw Error('offline') }
  await assert.rejects(sync.run(cloud,a,[note]), /offline/)
  assert.equal(cloud.objects.size,0)
  delete cloud.put
  await sync.run(cloud,a,[note])
  assert.equal(cloud.objects.get(indexes+a+'.tsv'),tsv)
})
