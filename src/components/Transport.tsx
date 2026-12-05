import { MAX_BPM, MIN_BPM } from '../project'

interface Props {
  playing: boolean
  bpm: number
  metronome: boolean
  onTogglePlay: () => void
  onBpm: (bpm: number) => void
  onToggleMetronome: () => void
}

export function Transport({ playing, bpm, metronome, onTogglePlay, onBpm, onToggleMetronome }: Props) {
  return (
    <div className="transport">
      <button className={playing ? 'stop' : 'play'} onClick={onTogglePlay} title="Play / stop (Space)">
        {playing ? '■ Stop' : '▶ Play'}
      </button>
      <label className="tempo">
        Tempo
        <input
          type="number"
          min={MIN_BPM}
          max={MAX_BPM}
          value={bpm}
          onChange={(e) => onBpm(e.target.valueAsNumber)}
        />
        BPM
      </label>
      <button className={metronome ? 'toggle on' : 'toggle'} onClick={onToggleMetronome} aria-pressed={metronome}>
        Metronome
      </button>
    </div>
  )
}
