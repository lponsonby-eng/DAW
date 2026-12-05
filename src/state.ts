import { MAX_BPM, MIN_BPM, STEPS_PER_BAR, type Project, type Track } from './project.ts'

/**
 * Every change to a project is one of these. The UI, Claude and undo all go
 * through the same vocabulary, so anything you can click, Claude can do.
 */
export type Action =
  | { type: 'setBpm'; bpm: number }
  | { type: 'setMetronome'; on: boolean }
  | { type: 'setMasterVolume'; volume: number }
  | { type: 'updateTrack'; id: string; changes: Partial<Pick<Track, 'name' | 'volume' | 'pan' | 'mute' | 'solo'>> }
  | { type: 'toggleStep'; id: string; step: number }
  | { type: 'setSteps'; id: string; steps: boolean[] }
  | { type: 'addTrack'; track: Track }
  | { type: 'removeTrack'; id: string }

const clamp = (v: number, lo: number, hi: number) => Math.min(hi, Math.max(lo, v))

function mapTrack(project: Project, id: string, fn: (t: Track) => Track): Project {
  return { ...project, tracks: project.tracks.map((t) => (t.id === id ? fn(t) : t)) }
}

function sanitizeChanges(changes: Extract<Action, { type: 'updateTrack' }>['changes']) {
  const out = { ...changes }
  if (out.volume !== undefined) out.volume = clamp(out.volume, 0, 1)
  if (out.pan !== undefined) out.pan = clamp(out.pan, -1, 1)
  return out
}

export function projectReducer(project: Project, action: Action): Project {
  switch (action.type) {
    case 'setBpm':
      if (!Number.isFinite(action.bpm)) return project
      return { ...project, bpm: clamp(Math.round(action.bpm), MIN_BPM, MAX_BPM) }
    case 'setMetronome':
      return { ...project, metronome: action.on }
    case 'setMasterVolume':
      return { ...project, masterVolume: clamp(action.volume, 0, 1) }
    case 'updateTrack':
      return mapTrack(project, action.id, (t) => ({ ...t, ...sanitizeChanges(action.changes) }))
    case 'toggleStep':
      return mapTrack(project, action.id, (t) => ({ ...t, steps: t.steps.map((on, i) => (i === action.step ? !on : on)) }))
    case 'setSteps':
      return mapTrack(project, action.id, (t) => ({
        ...t,
        steps: Array.from({ length: STEPS_PER_BAR }, (_, i) => action.steps[i] ?? false),
      }))
    case 'addTrack':
      if (project.tracks.some((t) => t.id === action.track.id)) return project
      return { ...project, tracks: [...project.tracks, action.track] }
    case 'removeTrack':
      return { ...project, tracks: project.tracks.filter((t) => t.id !== action.id) }
  }
}

/** A track id derived from a name that is not already in use. */
export function uniqueTrackId(project: Project, name: string): string {
  const base = name.toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-|-$/g, '') || 'track'
  let id = base
  for (let n = 2; project.tracks.some((t) => t.id === id); n++) id = `${base}-${n}`
  return id
}
