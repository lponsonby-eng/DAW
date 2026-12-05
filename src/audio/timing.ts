import { STEPS_PER_BEAT } from '../project'

export function secondsPerStep(bpm: number): number {
  return 60 / bpm / STEPS_PER_BEAT
}

/** The next step the scheduler has not yet queued, and when it should sound. */
export interface StepCursor {
  /** Absolute step count since play started */
  step: number
  /** AudioContext time, in seconds */
  time: number
}

/**
 * Return every step that falls before `horizon`, starting at `cursor`,
 * plus the cursor to resume from next time. Pure, so it is easy to test;
 * the engine calls it from its lookahead timer.
 */
export function collectDueSteps(
  cursor: StepCursor,
  bpm: number,
  horizon: number,
): { due: StepCursor[]; next: StepCursor } {
  const due: StepCursor[] = []
  const dt = secondsPerStep(bpm)
  let { step, time } = cursor
  while (time < horizon) {
    due.push({ step, time })
    step += 1
    time += dt
  }
  return { due, next: { step, time } }
}
