import { MAX_BPM, MIN_BPM, type Project, type Track } from './project'

export type Action =
  | { type: 'setBpm'; bpm: number }
  | { type: 'toggleMetronome' }
  | { type: 'setMasterVolume'; volume: number }
  | { type: 'updateTrack'; id: string; changes: Partial<Omit<Track, 'id' | 'steps'>> }
  | { type: 'toggleStep'; id: string; step: number }

const clamp = (v: number, lo: number, hi: number) => Math.min(hi, Math.max(lo, v))

export function projectReducer(project: Project, action: Action): Project {
  switch (action.type) {
    case 'setBpm':
      if (!Number.isFinite(action.bpm)) return project
      return { ...project, bpm: clamp(Math.round(action.bpm), MIN_BPM, MAX_BPM) }
    case 'toggleMetronome':
      return { ...project, metronome: !project.metronome }
    case 'setMasterVolume':
      return { ...project, masterVolume: clamp(action.volume, 0, 1) }
    case 'updateTrack':
      return {
        ...project,
        tracks: project.tracks.map((t) => (t.id === action.id ? { ...t, ...action.changes } : t)),
      }
    case 'toggleStep':
      return {
        ...project,
        tracks: project.tracks.map((t) =>
          t.id === action.id ? { ...t, steps: t.steps.map((on, i) => (i === action.step ? !on : on)) } : t,
        ),
      }
  }
}
