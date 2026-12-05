import type { Project } from '../project'
import { rampParam } from './mixer'
import { createMix, scheduleStep, syncMix, type Mix } from './render'
import { collectDueSteps, type StepCursor } from './timing'

/** How often the scheduler wakes up, in ms */
const TICK_MS = 25
/** How far ahead of the audio clock to queue sounds, in seconds */
const LOOKAHEAD = 0.1

/**
 * Real-time playback. A JS timer wakes up every TICK_MS and queues the
 * notes due in the next LOOKAHEAD seconds on the sample-accurate audio
 * clock, so timing stays tight even when the UI thread is busy.
 */
export class AudioEngine {
  private ctx: AudioContext | null = null
  private mix: Mix | null = null
  private project: Project
  private cursor: StepCursor = { step: 0, time: 0 }
  private timer: ReturnType<typeof setInterval> | null = null
  /** Steps queued but maybe not yet heard; used to drive the playhead */
  private queued: StepCursor[] = []

  constructor(project: Project) {
    this.project = project
  }

  get isPlaying(): boolean {
    return this.timer !== null
  }

  setProject(project: Project): void {
    this.project = project
    if (this.ctx && this.mix) syncMix(this.ctx, this.mix, project, (p, v) => rampParam(p, v, this.ctx!))
  }

  async play(): Promise<void> {
    if (this.isPlaying) return
    // Browsers only allow audio to start after a user gesture, so the
    // context is created lazily on the first play.
    if (!this.ctx) {
      this.ctx = new AudioContext({ latencyHint: 'interactive' })
      this.mix = createMix(this.ctx, this.ctx.destination)
      this.setProject(this.project)
    }
    await this.ctx.resume()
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

  private tick(): void {
    const ctx = this.ctx
    const mix = this.mix
    if (!ctx || !mix) return
    const { due, next } = collectDueSteps(this.cursor, this.project.bpm, ctx.currentTime + LOOKAHEAD)
    for (const { step, time } of due) scheduleStep(ctx, mix, this.project, step, time)
    this.queued.push(...due)
    this.cursor = next
  }
}
