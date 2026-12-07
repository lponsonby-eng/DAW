import { describe, expect, it } from 'vitest'
import { createDefaultProject } from '../project'
import { channelGain } from './mixer'

describe('channelGain', () => {
  const base = createDefaultProject().tracks

  it('uses the track volume normally', () => {
    expect(channelGain(base[0], base)).toBe(base[0].volume)
  })

  it('silences a muted track', () => {
    const tracks = base.map((t, i) => (i === 0 ? { ...t, mute: true } : t))
    expect(channelGain(tracks[0], tracks)).toBe(0)
  })

  it('silences every track that is not soloed once any track is soloed', () => {
    const tracks = base.map((t, i) => (i === 1 ? { ...t, solo: true } : t))
    expect(channelGain(tracks[0], tracks)).toBe(0)
    expect(channelGain(tracks[1], tracks)).toBe(tracks[1].volume)
    expect(channelGain(tracks[2], tracks)).toBe(0)
  })

  it('lets mute win over solo', () => {
    const tracks = base.map((t, i) => (i === 0 ? { ...t, solo: true, mute: true } : t))
    expect(channelGain(tracks[0], tracks)).toBe(0)
  })
})
