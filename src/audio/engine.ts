import { STEPS_PER_BAR, type Project } from '../project'
import { createMix, scheduleStep, syncMix, type Mix } from './render'
import { collectDueSteps, secondsPerStep, type StepCursor } from './timing'

/** How often the scheduler wakes up, in ms */
const TICK_MS = 25
/** How far ahead of the audio clock to queue sounds, in seconds */
const LOOKAHEAD = 0.1
/** Time constant for mixer moves, in seconds */
const RAMP = 0.01

export interface EngineHooks {
  /** The project to play, read fresh for every step */
  getProject(): Project
  /**
   * Called just before each bar is scheduled; apply queued edits here so
   * they land exactly on the downbeat. Return true if the project changed.
   */
  onBarStart?(): boolean
}

/**
 * Real-time playback. A JS timer wakes up every TICK_MS and queues the
 * notes due in the next LOOKAHEAD seconds on the sample-accurate audio
 * clock, so timing stays tight even when the UI thread is busy.
 */
export class AudioEngine {
  private ctx: AudioContext | null = null
  private mix: Mix | null = null
  private cursor: StepCursor = { step: 0, time: 0 }
  private timer: ReturnType<typeof setInterval> | null = null
  /** Steps queued but maybe not yet heard; used to drive the playhead */
  private queued: StepCursor[] = []
  private readonly hooks: EngineHooks
  /** True while onBarStart runs, so store listeners can't move the mixer early */
  private flushing = false

  constructor(hooks: EngineHooks) {
    this.hooks = hooks
  }

  get isPlaying(): boolean {
    return this.timer !== null
  }

  /** Move the mixer to match the project, starting now or at a given audio time. */
  syncMix(at?: number): void {
    if (this.flushing) return
    this.applyMix(at)
  }

  private applyMix(at?: number): void {
    const ctx = this.ctx
    if (!ctx || !this.mix) return
    const start = Math.max(at ?? 0, ctx.currentTime)
    syncMix(ctx, this.mix, this.hooks.getProject(), (param, value) => {
      param.cancelScheduledValues(start)
      param.setTargetAtTime(value, start, RAMP)
    })
  }

  async play(): Promise<void> {
    if (this.isPlaying) return
    // Browsers only allow audio to start after a user gesture, so the
    // context is created lazily on the first play.
    if (!this.ctx) {
      this.ctx = new AudioContext({ latencyHint: 'interactive' })
      this.mix = createMix(this.ctx, this.ctx.destination)
    }
    await this.ctx.resume()
    this.applyMix()
    this.cursor = { step: 0, time: this.ctx.currentTime + 0.05 }
    this.queued = []
    this.tick()
    this.timer = setInterval(() => this.tick(), TICK_MS)
  }

  stop(): void {
    if (this.timer !== null) clearInterval(this.timer)
    this.timer = null
    this.queued = []
  }

  /** The step currently sounding, or null when stopped. */
  currentStep(): number | null {
    if (!this.ctx || !this.isPlaying) return null
    const now = this.ctx.currentTime
    while (this.queued.length > 1 && this.queued[1].time <= now) this.queued.shift()
    const head = this.queued[0]
    return head && head.time <= now ? head.step : null
  }

  /**
   * Seconds until queued edits will be heard: the next bar the scheduler
   * has not reached yet. Null when stopped.
   */
  secondsUntilNextBar(): number | null {
    if (!this.ctx || !this.isPlaying) return null
    const { step, time } = this.cursor
    const nextBar = Math.ceil(step / STEPS_PER_BAR) * STEPS_PER_BAR
    const barTime = time + (nextBar - step) * secondsPerStep(this.hooks.getProject().bpm)
    return Math.max(0, barTime - this.ctx.currentTime)
  }

  private tick(): void {
    const ctx = this.ctx
    const mix = this.mix
    if (!ctx || !mix) return
    const horizon = ctx.currentTime + LOOKAHEAD
    // Schedule one step at a time so an edit at a bar line takes effect
    // from that step on, including a tempo change.
    for (;;) {
      if (this.cursor.time >= horizon) break
      if (this.cursor.step % STEPS_PER_BAR === 0 && this.hooks.onBarStart) {
        this.flushing = true
        let changed = false
        try {
          changed = this.hooks.onBarStart()
        } finally {
          this.flushing = false
        }
        if (changed) this.applyMix(this.cursor.time)
      }
      const project = this.hooks.getProject()
      const { due, next } = collectDueSteps(this.cursor, project.bpm, Math.min(horizon, this.cursor.time + 1e-6))
      for (const { step, time } of due) scheduleStep(ctx, mix, project, step, time)
      this.queued.push(...due)
      this.cursor = next
    }
  }
}
