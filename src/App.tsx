import { useCallback, useEffect, useReducer, useState } from 'react'
import { AudioEngine } from './audio/engine'
import { Transport } from './components/Transport'
import { TrackRow } from './components/TrackRow'
import { STEPS_PER_BAR, createDefaultProject } from './project'
import { projectReducer } from './state'

export default function App() {
  const [project, dispatch] = useReducer(projectReducer, undefined, createDefaultProject)
  const [engine] = useState(() => new AudioEngine(createDefaultProject()))
  const [playing, setPlaying] = useState(false)
  const [playhead, setPlayhead] = useState<number | null>(null)

  useEffect(() => engine.setProject(project), [engine, project])
  useEffect(() => () => engine.stop(), [engine])

  // Follow the audio clock to draw the playhead.
  useEffect(() => {
    if (!playing) return
    let frame = requestAnimationFrame(function draw() {
      const step = engine.currentStep()
      setPlayhead(step === null ? null : step % STEPS_PER_BAR)
      frame = requestAnimationFrame(draw)
    })
    return () => cancelAnimationFrame(frame)
  }, [engine, playing])

  const togglePlay = useCallback(async () => {
    if (engine.isPlaying) {
      engine.stop()
      setPlaying(false)
      setPlayhead(null)
    } else {
      await engine.play()
      setPlaying(true)
    }
  }, [engine])

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      const target = e.target as HTMLElement
      if (e.code !== 'Space' || target.closest('input, textarea')) return
      e.preventDefault()
      void togglePlay()
    }
    window.addEventListener('keydown', onKey)
    return () => window.removeEventListener('keydown', onKey)
  }, [togglePlay])

  return (
    <main className="daw">
      <header>
        <h1>DAW</h1>
        <Transport
          playing={playing}
          bpm={project.bpm}
          metronome={project.metronome}
          onTogglePlay={() => void togglePlay()}
          onBpm={(bpm) => dispatch({ type: 'setBpm', bpm })}
          onToggleMetronome={() => dispatch({ type: 'toggleMetronome' })}
        />
      </header>
      <section className="tracks">
        {project.tracks.map((track) => (
          <TrackRow key={track.id} track={track} playhead={playhead} dispatch={dispatch} />
        ))}
      </section>
      <footer className="master">
        <span className="track-name">Master</span>
        <label>
          Vol
          <input
            type="range"
            min={0}
            max={1}
            step={0.01}
            value={project.masterVolume}
            onChange={(e) => dispatch({ type: 'setMasterVolume', volume: e.target.valueAsNumber })}
          />
        </label>
      </footer>
    </main>
  )
}
