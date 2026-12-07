export const STEPS_PER_BEAT = 4
export const STEPS_PER_BAR = 16

export type InstrumentKind = 'kick' | 'snare' | 'hat'

export interface Track {
  id: string
  name: string
  instrument: InstrumentKind
  /** Linear gain, 0..1 */
  volume: number
  /** Stereo position, -1 (left) .. 1 (right) */
  pan: number
  mute: boolean
  solo: boolean
  /** One entry per 16th-note step in the bar */
  steps: boolean[]
}

export interface Project {
  bpm: number
  metronome: boolean
  /** Linear gain, 0..1 */
  masterVolume: number
  tracks: Track[]
}

export const MIN_BPM = 40
export const MAX_BPM = 240

function pattern(hits: number[]): boolean[] {
  return Array.from({ length: STEPS_PER_BAR }, (_, i) => hits.includes(i))
}

export function createDefaultProject(): Project {
  return {
    bpm: 110,
    metronome: false,
    masterVolume: 0.8,
    tracks: [
      { id: 'kick', name: 'Kick', instrument: 'kick', volume: 0.9, pan: 0, mute: false, solo: false, steps: pattern([0, 4, 8, 12]) },
      { id: 'snare', name: 'Snare', instrument: 'snare', volume: 0.7, pan: 0.1, mute: false, solo: false, steps: pattern([4, 12]) },
      { id: 'hat', name: 'Hi-hat', instrument: 'hat', volume: 0.5, pan: -0.3, mute: false, solo: false, steps: pattern([0, 2, 4, 6, 8, 10, 12, 14]) },
    ],
  }
}
