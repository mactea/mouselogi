import { test } from 'node:test'
import assert from 'node:assert/strict'
import { MouseMapper, defaults, decodeConfig, pair, tabTarget, buttonIndex,
  bindingSlot, mappedSlots, gestures, parseShortcut, linkButtons, presets, choicesList, bindingLabel } from '../entry/src/main/ets/Mouse.ts'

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

test('shortcuts accept the Windows spellings and give HarmonyOS key codes', () => {
  const cases = {
    ' ctrl + shift + p ': ['Ctrl+Shift+P', [2072,2047,2032]],
    'P+Control': ['Ctrl+P', [2072,2032]],
    'Win+D': ['Win+D', [2076,2020]],
    'Alt+Left': ['Alt+Left', [2045,2014]],
    'Ctrl+Page-Up': ['Ctrl+PageUp', [2072,2068]],
    'AltGr': ['RightAlt', [2046]],
    'Ctrl+Plus': ['Ctrl+Plus', [2072,2058]],
    'Del': ['Delete', [2071]],
    'F1': ['F1', [2090]], 'F12': ['F12', [2101]], 'F13': ['F13', [2816]], 'F24': ['F24', [2827]],
    '0': ['0', [2000]], '9': ['9', [2009]], 'Z': ['Z', [2042]]
  }
  for (const [text, [label, codes]] of Object.entries(cases)) {
    assert.deepEqual(parseShortcut(text), {label, codes}, text)
  }
  for (const text of ['', '+', 'Ctrl+', 'Ctrl++C', 'F0', 'F25', 'Hello', '复制', 'A,B', 'Ctrl+' + [...'ABCDEFGHIJKLMNOP'].join('+')]) {
    assert.equal(parseShortcut(text), undefined, text)
  }
})

test('every preset is a canonical shortcut and appears in the action list', () => {
  assert.equal(presets.length, 15)
  for (const [name, keys] of presets) {
    assert.equal(parseShortcut(keys).label, keys)
    assert.ok(choicesList.includes(keys))
    assert.equal(bindingLabel(keys), name + '  ' + keys)
  }
  assert.equal(bindingLabel('Ctrl+Shift+P'), 'Ctrl+Shift+P')
})

test('shortcut rules fire, list, round trip and reject bad text', () => {
  const { click, config, fired, mouse } = fixture()
  config.bindings[0] = 'Ctrl+C'
  config.bindings[2] = 'Win+D'
  config.bindings[pair] = 'Alt+Tab'
  click(8)
  click(8, 500)
  mouse.press(config, 1, 8, 0, 0, 0)
  mouse.press(config, 1, 16, 0, 0, 10)
  assert.deepEqual(fired, ['Ctrl+C', 'Win+D', 'Alt+Tab'])
  assert.deepEqual(mappedSlots(config.bindings), [0,2,7,14,21])
  assert.deepEqual(decodeConfig(JSON.stringify(config)), config)
  for (const bad of ['', 'ctrl+c', 'Hello', null, true]) {
    config.bindings[0] = bad
    assert.throws(() => decodeConfig(JSON.stringify(config)))
  }
})

test('the link takes over only buttons with shortcuts it can run', () => {
  const config = defaults()
  config.global = true
  assert.deepEqual(linkButtons(config), [])
  config.bindings[0] = 'Win+D'
  config.bindings[bindingSlot(1, 3)] = 'Ctrl+C'
  config.bindings[bindingSlot(2, 2)] = 'Win+Tab'
  assert.deepEqual(linkButtons(config), [8, 4])
  config.bindings[pair] = 'Alt+Tab'
  assert.deepEqual(linkButtons(config), [8, 16, 4])
  config.active = false
  assert.deepEqual(linkButtons(config), [])
  config.active = true
  config.global = false
  assert.deepEqual(linkButtons(config), [])
})

test('settings saved before the scope option stay limited to the window', () => {
  const { global, ...old } = defaults()
  assert.deepEqual(decodeConfig(JSON.stringify(old)), defaults())
  assert.throws(() => decodeConfig(JSON.stringify({ ...old, global: 1 })))
})
