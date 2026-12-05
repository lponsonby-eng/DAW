import { useCallback, useEffect, useState, useSyncExternalStore } from 'react'
import { AudioEngine } from './audio/engine'
import { describeProject } from './claude/prompt'
import { ClaudePanel, type ClaudeTools } from './components/ClaudePanel'
import { TrackRow, type Edit } from './components/TrackRow'
import { Transport } from './components/Transport'
import { STEPS_PER_BAR, createDefaultProject } from './project'
import { ProjectStore } from './store'

export default function App() {
  const [store] = useState(() => new ProjectStore(createDefaultProject()))
  const { project, undoLabel, redoLabel, pending } = useSyncExternalStore(store.subscribe, store.getSnapshot)
  const [engine] = useState(
    () => new AudioEngine({ getProject: () => store.project, onBarStart: () => store.flushPending() }),
  )
  const [playing, setPlaying] = useState(false)
  const [playhead, setPlayhead] = useState<number | null>(null)

  useEffect(() => store.subscribe(() => engine.syncMix()), [store, engine])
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
      store.flushPending() // nothing waits for a bar line while stopped
      setPlaying(false)
      setPlayhead(null)
    } else {
      await engine.play()
      setPlaying(true)
    }
  }, [engine, store])

  // What Claude can do. Built once: it only needs the store and engine.
  const [claudeTools] = useState<ClaudeTools>(() => ({
    describe: () => describeProject(store.projected(), engine.isPlaying),
    getProject: () => store.projected(),
    applyEdit: (actions, label) => {
      if (engine.isPlaying) {
        store.enqueue(actions, `Claude: ${label}`)
        const wait = engine.secondsUntilNextBar()
        return `Queued; lands on the next bar line${wait === null ? '' : ` in ${wait.toFixed(1)} s`}.`
      }
      store.commit(actions, `Claude: ${label}`)
      return 'Applied.'
    },
    undo: () => {
      const cancelled = store.cancelLastPending()
      if (cancelled) return `Cancelled the queued change "${cancelled}".`
      const undone = store.undo()
      return undone ? `Undid "${undone}".` : 'Nothing to undo.'
    },
  }))

  const edit: Edit = useCallback((action, label, key) => store.dispatch(action, label, key), [store])

  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if ((e.target as HTMLElement).closest('input, textarea')) return
      if (e.code === 'Space') {
        e.preventDefault()
        void togglePlay()
      } else if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === 'z') {
        e.preventDefault()
        if (e.shiftKey) store.redo()
        else store.undo()
      } else if ((e.metaKey || e.ctrlKey) && e.key.toLowerCase() === 'y') {
        e.preventDefault()
        store.redo()
      }
    }
    window.addEventListener('keydown', onKey)
    return () => window.removeEventListener('keydown', onKey)
  }, [togglePlay, store])

  return (
    <div className="layout">
      <main className="daw">
        <header>
          <h1>DAW</h1>
          <Transport
            playing={playing}
            bpm={project.bpm}
            metronome={project.metronome}
            onTogglePlay={() => void togglePlay()}
            onBpm={(bpm) => edit({ type: 'setBpm', bpm }, `Tempo ${bpm}`, 'bpm')}
            onToggleMetronome={() =>
              edit({ type: 'setMetronome', on: !project.metronome }, `Metronome ${project.metronome ? 'off' : 'on'}`)
            }
          />
          <div className="history">
            <button onClick={() => store.undo()} disabled={!undoLabel} title={undoLabel ? `Undo ${undoLabel} (Ctrl/⌘+Z)` : 'Nothing to undo'}>
              ↶ Undo
            </button>
            <button onClick={() => store.redo()} disabled={!redoLabel} title={redoLabel ? `Redo ${redoLabel} (Ctrl/⌘+Shift+Z)` : 'Nothing to redo'}>
              ↷ Redo
            </button>
          </div>
        </header>
        {pending.length > 0 && (
          <div className="pending" role="status">
            Next bar: {pending.join(' · ')}
          </div>
        )}
        <section className="tracks">
          {project.tracks.map((track) => (
            <TrackRow key={track.id} track={track} playhead={playhead} edit={edit} />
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
              onChange={(e) => edit({ type: 'setMasterVolume', volume: e.target.valueAsNumber }, 'Master volume', 'master')}
            />
          </label>
        </footer>
      </main>
      <ClaudePanel tools={claudeTools} />
    </div>
  )
}
