import { describe, expect, it } from 'vitest'
import { createDefaultProject } from '../project'
import { projectReducer } from '../state'
import { planToolCall, toolDefinitions } from './tools'

const project = createDefaultProject()
const apply = (outcome: ReturnType<typeof planToolCall>) => {
  if (outcome.kind !== 'edit') throw new Error(`expected an edit, got ${JSON.stringify(outcome)}`)
  return outcome.actions.reduce(projectReducer, project)
}
const hits = (steps: boolean[]) => steps.flatMap((on, i) => (on ? [i + 1] : []))

describe('toolDefinitions', () => {
  it('exposes object schemas without the $schema key', () => {
    for (const tool of toolDefinitions) {
      expect(tool.input_schema.type).toBe('object')
      expect(tool.input_schema).not.toHaveProperty('$schema')
      expect(tool.description.length).toBeGreaterThan(10)
    }
  })
})

describe('planToolCall', () => {
  it('replaces a pattern', () => {
    const next = apply(planToolCall('set_pattern', { track_id: 'kick', steps: [13], mode: 'replace' }, project))
    expect(hits(next.tracks[0].steps)).toEqual([13])
  })

  it('adds to and removes from a pattern', () => {
    const added = apply(planToolCall('set_pattern', { track_id: 'snare', steps: [16], mode: 'add' }, project))
    expect(hits(added.tracks[1].steps)).toEqual([5, 13, 16])
    const removed = apply(planToolCall('set_pattern', { track_id: 'hat', steps: [1, 9], mode: 'remove' }, project))
    expect(hits(removed.tracks[2].steps)).toEqual([3, 5, 7, 11, 13, 15])
  })

  it('changes only the mix settings given', () => {
    const next = apply(planToolCall('set_track_mix', { track_id: 'hat', pan: -0.8 }, project))
    expect(next.tracks[2].pan).toBe(-0.8)
    expect(next.tracks[2].volume).toBe(project.tracks[2].volume)
  })

  it('adds a track with a fresh id', () => {
    const outcome = planToolCall('add_track', { name: 'Kick', instrument: 'kick', steps: [1, 9] }, project)
    const next = apply(outcome)
    expect(next.tracks.at(-1)).toMatchObject({ id: 'kick-2', name: 'Kick', instrument: 'kick' })
    expect(hits(next.tracks.at(-1)!.steps)).toEqual([1, 9])
  })

  it('rejects unknown tracks and lists the real ids', () => {
    const outcome = planToolCall('set_track_mix', { track_id: 'bass', mute: true }, project)
    expect(outcome).toMatchObject({ kind: 'error' })
    expect(outcome.kind === 'error' && outcome.message).toContain('kick, snare, hat')
  })

  it('rejects invalid input instead of guessing', () => {
    expect(planToolCall('set_pattern', { track_id: 'kick', steps: [0, 17], mode: 'replace' }, project).kind).toBe('error')
    expect(planToolCall('set_tempo', { bpm: '120' }, project).kind).toBe('error')
    expect(planToolCall('set_track_mix', { track_id: 'kick' }, project).kind).toBe('error')
    expect(planToolCall('launch_rocket', {}, project).kind).toBe('error')
  })

  it('passes undo through to the caller', () => {
    expect(planToolCall('undo', {}, project)).toEqual({ kind: 'undo' })
  })
})
