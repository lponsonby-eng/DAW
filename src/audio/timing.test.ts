import { describe, expect, it } from 'vitest'
import { collectDueSteps, secondsPerStep } from './timing'

describe('secondsPerStep', () => {
  it('is a 16th note', () => {
    expect(secondsPerStep(120)).toBeCloseTo(0.125)
    expect(secondsPerStep(60)).toBeCloseTo(0.25)
  })
})

describe('collectDueSteps', () => {
  it('returns every step before the horizon and the cursor after them', () => {
    const { due, next } = collectDueSteps({ step: 0, time: 1 }, 120, 1.3)
    expect(due.map((d) => d.step)).toEqual([0, 1, 2])
    expect(due.map((d) => d.time)).toEqual([1, 1.125, 1.25])
    expect(next).toEqual({ step: 3, time: 1.375 })
  })

  it('returns nothing when the next step is past the horizon', () => {
    const { due, next } = collectDueSteps({ step: 5, time: 2 }, 120, 1.9)
    expect(due).toEqual([])
    expect(next).toEqual({ step: 5, time: 2 })
  })

  it('never drops or repeats a step across successive ticks', () => {
    let cursor = { step: 0, time: 0 }
    const steps: number[] = []
    for (let now = 0; now < 2; now += 0.025) {
      const { due, next } = collectDueSteps(cursor, 97, now + 0.1)
      steps.push(...due.map((d) => d.step))
      cursor = next
    }
    expect(steps).toEqual(steps.map((_, i) => i))
  })
})
