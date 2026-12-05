import { describe, expect, it } from 'vitest'
import { MAX_BPM, MIN_BPM, createDefaultProject } from './project'
import { projectReducer } from './state'

describe('projectReducer', () => {
  const project = createDefaultProject()

  it('clamps and rounds tempo', () => {
    expect(projectReducer(project, { type: 'setBpm', bpm: 1000 }).bpm).toBe(MAX_BPM)
    expect(projectReducer(project, { type: 'setBpm', bpm: 1 }).bpm).toBe(MIN_BPM)
    expect(projectReducer(project, { type: 'setBpm', bpm: 99.6 }).bpm).toBe(100)
  })

  it('ignores an empty tempo field', () => {
    expect(projectReducer(project, { type: 'setBpm', bpm: NaN })).toBe(project)
  })

  it('toggles one step on one track only', () => {
    const next = projectReducer(project, { type: 'toggleStep', id: 'kick', step: 1 })
    expect(next.tracks[0].steps[1]).toBe(!project.tracks[0].steps[1])
    expect(next.tracks[0].steps.filter((s, i) => s !== project.tracks[0].steps[i])).toHaveLength(1)
    expect(next.tracks[1]).toBe(project.tracks[1])
  })
})
