import type { Dispatch } from 'react'
import { STEPS_PER_BEAT, type Track } from '../project'
import type { Action } from '../state'

interface Props {
  track: Track
  playhead: number | null
  dispatch: Dispatch<Action>
}

export function TrackRow({ track, playhead, dispatch }: Props) {
  const update = (changes: Partial<Track>) => dispatch({ type: 'updateTrack', id: track.id, changes })
  return (
    <div className="track">
      <div className="track-head">
        <span className="track-name">{track.name}</span>
        <button className={track.mute ? 'toggle mute on' : 'toggle mute'} onClick={() => update({ mute: !track.mute })} aria-pressed={track.mute} title="Mute">
          M
        </button>
        <button className={track.solo ? 'toggle solo on' : 'toggle solo'} onClick={() => update({ solo: !track.solo })} aria-pressed={track.solo} title="Solo">
          S
        </button>
        <label title="Volume">
          Vol
          <input type="range" min={0} max={1} step={0.01} value={track.volume} onChange={(e) => update({ volume: e.target.valueAsNumber })} />
        </label>
        <label title="Pan (double-click to centre)">
          Pan
          <input type="range" min={-1} max={1} step={0.01} value={track.pan} onChange={(e) => update({ pan: e.target.valueAsNumber })} onDoubleClick={() => update({ pan: 0 })} />
        </label>
      </div>
      <div className="steps">
        {track.steps.map((on, i) => (
          <button
            key={i}
            className={['step', on && 'on', i === playhead && 'current', i % STEPS_PER_BEAT === 0 && 'beat'].filter(Boolean).join(' ')}
            onClick={() => dispatch({ type: 'toggleStep', id: track.id, step: i })}
            aria-pressed={on}
            aria-label={`${track.name} step ${i + 1}`}
          />
        ))}
      </div>
    </div>
  )
}
