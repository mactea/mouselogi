import { test } from 'node:test'
import assert from 'node:assert/strict'
import { MouseMapper, defaults, decodeConfig, pair, tabTarget, buttonIndex,
  bindingSlot, mappedSlots, gestures } from '../entry/src/main/ets/Mouse.ts'

test('all 22 stored slots round-trip through the rule editor', () => {
  const slots = Array.from({length:22}, (_, slot) => slot)
  assert.deepEqual(mappedSlots(Array(22).fill(1)), slots)
  for (const slot of slots) {
    assert.equal(bindingSlot(buttonIndex(slot), slot % gestures.length), slot)
  }
  assert.equal(bindingSlot(3, 6), pair)
  assert.equal(pair, 21)
})

test('editing and removing rows keeps original button identities and the saved copy', () => {
  const original = decodeConfig(JSON.stringify(defaults()))
  const draft = original.bindings.slice()
  draft[bindingSlot(1, 0)] = 0
  draft[bindingSlot(2, 1)] = 3
  draft[pair] = 5
  assert.deepEqual(mappedSlots(draft), [0,14,15,21])
  assert.deepEqual(mappedSlots(original.bindings), [0,7,14])
  assert.deepEqual(mappedSlots(Array(22).fill(0)), [])
})

function fixture() {
  const fired = []
  const mouse = new MouseMapper(action => fired.push(action))
  const config = defaults()
  const click = (b, ms = 30, x = 0, y = 0) => {
    mouse.press(config, 1, b, 0, 0, 0)
    mouse.release(config, 1, b, x, y, ms)
  }
  return { mouse, config, click, fired }
}

test('defaults are immediate, left and right stay native, pause suppresses mappings', () => {
  const { click, config, fired } = fixture()
  for (const button of [1, 2, 8, 16, 4]) click(button)
  config.active = false
  click(8)
  assert.deepEqual(fired, [1, 2, 4])
})

test('double click suppresses both singles, leaving the window cancels a pending action', t => {
  t.mock.timers.enable({apis:['setTimeout']})
  const { click, config, fired, mouse } = fixture()
  config.bindings[1] = 3
  click(8)
  t.mock.timers.tick(299)
  assert.deepEqual(fired, [])
  click(8)
  t.mock.timers.tick(500)
  assert.deepEqual(fired, [3])
  click(8)
  t.mock.timers.tick(300)
  click(8)
  mouse.reset()
  t.mock.timers.tick(300)
  assert.deepEqual(fired, [3, 1])
})

test('hold and dominant drag direction thresholds', () => {
  const { click, config, fired } = fixture()
  config.bindings.splice(2, 5, 3, 5, 6, 7, 8)
  click(8, 499, 44)
  click(8, 500)
  click(8, 600, -45, 23)
  click(8, 0, 45)
  click(8, 0, 1, -45)
  click(8, 0, 1, 45)
  assert.deepEqual(fired, [1, 3, 5, 6, 7, 8])
})

test('simultaneous side buttons fire once and never span devices', () => {
  const { mouse, config, fired } = fixture()
  config.bindings[pair] = 9
  for (const device of [1, 2]) {
    mouse.press(config, 1, 8, 0, 0, 0)
    mouse.press(config, device, 16, 0, 0, 100)
    mouse.release(config, 1, 8, 0, 0, 110)
    mouse.release(config, device, 16, 0, 0, 150)
  }
  assert.deepEqual(fired, [9, 2])
})

test('tab navigation wraps and handles empty lists', () => {
  const ids = ['one','two','three']
  assert.equal(tabTarget(ids,'one',1),'three')
  assert.equal(tabTarget(ids,'three',2),'one')
  assert.equal(tabTarget(ids,'two',5),'one')
  assert.equal(tabTarget(ids,'two',6),'three')
  assert.equal(tabTarget([],'',2),'')
})

test('settings round trip and malformed bindings are rejected', () => {
  const config = defaults()
  config.active = false
  config.bindings[pair] = 4
  assert.deepEqual(decodeConfig(JSON.stringify(config)), config)
  config.bindings[1] = 10
  assert.throws(() => decodeConfig(JSON.stringify(config)))
  assert.throws(() => decodeConfig('{"active":true,"bindings":[]}'))
})
