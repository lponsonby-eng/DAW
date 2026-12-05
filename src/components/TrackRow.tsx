import { STEPS_PER_BEAT, type Track } from '../project'
import type { Action } from '../state'

export type Edit = (action: Action, label: string, coalesceKey?: string) => void

interface Props {
  track: Track
  playhead: number | null
  edit: Edit
}

export function TrackRow({ track, playhead, edit }: Props) {
  const update = (changes: Partial<Track>, label: string, key?: string) =>
    edit({ type: 'updateTrack', id: track.id, changes }, `${track.name} ${label}`, key && `${key}:${track.id}`)
  return (
    <div className="track">
      <div className="track-head">
        <span className="track-name" title={track.name}>{track.name}</span>
        <button className={track.mute ? 'toggle mute on' : 'toggle mute'} onClick={() => update({ mute: !track.mute }, track.mute ? 'unmute' : 'mute')} aria-pressed={track.mute} title="Mute">
          M
        </button>
        <button className={track.solo ? 'toggle solo on' : 'toggle solo'} onClick={() => update({ solo: !track.solo }, track.solo ? 'unsolo' : 'solo')} aria-pressed={track.solo} title="Solo">
          S
        </button>
        <label title="Volume">
          Vol
          <input type="range" min={0} max={1} step={0.01} value={track.volume} onChange={(e) => update({ volume: e.target.valueAsNumber }, 'volume', 'vol')} />
        </label>
        <label title="Pan (double-click to centre)">
          Pan
          <input type="range" min={-1} max={1} step={0.01} value={track.pan} onChange={(e) => update({ pan: e.target.valueAsNumber }, 'pan', 'pan')} onDoubleClick={() => update({ pan: 0 }, 'pan centre')} />
        </label>
      </div>
      <div className="steps">
        {track.steps.map((on, i) => (
          <button
            key={i}
            className={['step', on && 'on', i === playhead && 'current', i % STEPS_PER_BEAT === 0 && 'beat'].filter(Boolean).join(' ')}
            onClick={() => edit({ type: 'toggleStep', id: track.id, step: i }, `${track.name} step ${i + 1}`)}
            aria-pressed={on}
            aria-label={`${track.name} step ${i + 1}`}
          />
        ))}
      </div>
    </div>
  )
}
