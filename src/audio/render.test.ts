// Renders real audio offline (no sound card needed) to check the mix.
import { OfflineAudioContext } from 'node-web-audio-api'
import { describe, expect, it } from 'vitest'
import { STEPS_PER_BAR, createDefaultProject, type Project } from '../project'
import { createMix, scheduleStep, syncMix } from './render'
import { collectDueSteps } from './timing'

const SAMPLE_RATE = 44100

async function renderBar(project: Project): Promise<{ left: Float32Array; right: Float32Array }> {
  const seconds = (60 / project.bpm) * 4 + 0.5
  const ctx = new OfflineAudioContext(2, Math.ceil(seconds * SAMPLE_RATE), SAMPLE_RATE) as unknown as OfflineAudioContext & BaseAudioContext
  const mix = createMix(ctx, ctx.destination)
  syncMix(ctx, mix, project, (param, value) => (param.value = value))
  const { due } = collectDueSteps({ step: 0, time: 0 }, project.bpm, (60 / project.bpm) * 4 - 1e-9)
  expect(due).toHaveLength(STEPS_PER_BAR)
  for (const { step, time } of due) scheduleStep(ctx, mix, project, step, time)
  const buffer = await ctx.startRendering()
  return { left: buffer.getChannelData(0), right: buffer.getChannelData(1) }
}

const peak = (data: Float32Array) => data.reduce((m, v) => Math.max(m, Math.abs(v)), 0)

function withTracks(project: Project, change: (t: Project['tracks'][number]) => Partial<Project['tracks'][number]>): Project {
  return { ...project, tracks: project.tracks.map((t) => ({ ...t, ...change(t) })) }
}

describe('offline render', () => {
  it('produces sound from the default pattern', async () => {
    const { left, right } = await renderBar(createDefaultProject())
    expect(peak(left)).toBeGreaterThan(0.05)
    expect(peak(right)).toBeGreaterThan(0.05)
  })

  it('is silent when every track is muted and the metronome is off', async () => {
    const { left, right } = await renderBar(withTracks(createDefaultProject(), () => ({ mute: true })))
    expect(peak(left)).toBe(0)
    expect(peak(right)).toBe(0)
  })

  it('still plays the metronome when every track is muted', async () => {
    const project = { ...withTracks(createDefaultProject(), () => ({ mute: true })), metronome: true }
    const { left } = await renderBar(project)
    expect(peak(left)).toBeGreaterThan(0.05)
  })

  it('pans hard left into the left channel only', async () => {
    const { left, right } = await renderBar(withTracks(createDefaultProject(), () => ({ pan: -1 })))
    expect(peak(left)).toBeGreaterThan(0.05)
    expect(peak(right)).toBeLessThan(1e-4)
  })

  it('places the kick on the beat', async () => {
    const project = withTracks(createDefaultProject(), (t) => ({ mute: t.id !== 'kick' }))
    const { left } = await renderBar(project)
    const beat = Math.round((60 / project.bpm) * SAMPLE_RATE)
    const firstSound = left.findIndex((v) => Math.abs(v) > 1e-3)
    expect(firstSound).toBeLessThan(20)
    const secondBeat = left.slice(beat - 200, beat + 200)
    expect(peak(secondBeat)).toBeGreaterThan(0.05)
  })
})
