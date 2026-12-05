import { describe, expect, it } from 'vitest'
import { createDefaultProject } from './project'
import { ProjectStore } from './store'

function makeStore() {
  let t = 0
  const store = new ProjectStore(createDefaultProject(), () => t)
  return { store, advance: (ms: number) => (t += ms) }
}

describe('ProjectStore', () => {
  it('undoes and redoes an edit', () => {
    const { store } = makeStore()
    store.dispatch({ type: 'setBpm', bpm: 90 }, 'Tempo 90')
    expect(store.project.bpm).toBe(90)
    expect(store.getSnapshot().undoLabel).toBe('Tempo 90')
    expect(store.undo()).toBe('Tempo 90')
    expect(store.project.bpm).toBe(110)
    expect(store.redo()).toBe('Tempo 90')
    expect(store.project.bpm).toBe(90)
  })

  it('clears redo after a new edit', () => {
    const { store } = makeStore()
    store.dispatch({ type: 'setBpm', bpm: 90 }, 'a')
    store.undo()
    store.dispatch({ type: 'setBpm', bpm: 100 }, 'b')
    expect(store.redo()).toBeNull()
  })

  it('merges a quick run of edits with the same key into one undo step', () => {
    const { store, advance } = makeStore()
    for (const v of [0.5, 0.4, 0.3]) {
      store.dispatch({ type: 'updateTrack', id: 'kick', changes: { volume: v } }, 'Kick volume', 'vol:kick')
      advance(100)
    }
    store.undo()
    expect(store.project.tracks[0].volume).toBe(0.9)
  })

  it('keeps separate undo steps when edits are far apart', () => {
    const { store, advance } = makeStore()
    store.dispatch({ type: 'updateTrack', id: 'kick', changes: { volume: 0.5 } }, 'Kick volume', 'vol:kick')
    advance(2000)
    store.dispatch({ type: 'updateTrack', id: 'kick', changes: { volume: 0.3 } }, 'Kick volume', 'vol:kick')
    store.undo()
    expect(store.project.tracks[0].volume).toBe(0.5)
  })

  it('records nothing for an edit that changes nothing', () => {
    const { store } = makeStore()
    store.dispatch({ type: 'setBpm', bpm: 110 }, 'same')
    expect(store.getSnapshot().undoLabel).toBeNull()
  })

  it('holds queued edits until flushed, then undoes them in one step', () => {
    const { store } = makeStore()
    store.enqueue([{ type: 'setBpm', bpm: 128 }], 'Tempo 128')
    store.enqueue([{ type: 'setMetronome', on: true }], 'Metronome on')
    expect(store.project.bpm).toBe(110)
    expect(store.projected().bpm).toBe(128)
    expect(store.getSnapshot().pending).toEqual(['Tempo 128', 'Metronome on'])

    expect(store.flushPending()).toBe(true)
    expect(store.project.bpm).toBe(128)
    expect(store.project.metronome).toBe(true)
    expect(store.getSnapshot().pending).toEqual([])
    expect(store.getSnapshot().undoLabel).toBe('Tempo 128, Metronome on')

    store.undo()
    expect(store.project.bpm).toBe(110)
    expect(store.project.metronome).toBe(false)
  })

  it('can cancel the last queued batch', () => {
    const { store } = makeStore()
    store.enqueue([{ type: 'setBpm', bpm: 128 }], 'Tempo 128')
    expect(store.cancelLastPending()).toBe('Tempo 128')
    expect(store.flushPending()).toBe(false)
    expect(store.project.bpm).toBe(110)
  })

  it('keeps snapshot identity stable until something changes', () => {
    const { store } = makeStore()
    const a = store.getSnapshot()
    expect(store.getSnapshot()).toBe(a)
    store.dispatch({ type: 'setBpm', bpm: 90 }, 'x')
    expect(store.getSnapshot()).not.toBe(a)
  })
})
