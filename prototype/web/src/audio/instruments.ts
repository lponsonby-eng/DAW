import type { InstrumentKind } from '../project'

const noiseBuffers = new WeakMap<BaseAudioContext, AudioBuffer>()

function noiseBuffer(ctx: BaseAudioContext): AudioBuffer {
  let buffer = noiseBuffers.get(ctx)
  if (!buffer) {
    buffer = ctx.createBuffer(1, ctx.sampleRate, ctx.sampleRate)
    const data = buffer.getChannelData(0)
    for (let i = 0; i < data.length; i++) data[i] = Math.random() * 2 - 1
    noiseBuffers.set(ctx, buffer)
  }
  return buffer
}

function envelope(ctx: BaseAudioContext, out: AudioNode, time: number, peak: number, decay: number): GainNode {
  const amp = ctx.createGain()
  amp.gain.setValueAtTime(peak, time)
  amp.gain.exponentialRampToValueAtTime(0.001, time + decay)
  amp.connect(out)
  return amp
}

function kick(ctx: BaseAudioContext, out: AudioNode, time: number): void {
  const osc = ctx.createOscillator()
  osc.frequency.setValueAtTime(150, time)
  osc.frequency.exponentialRampToValueAtTime(45, time + 0.12)
  osc.connect(envelope(ctx, out, time, 1, 0.4))
  osc.start(time)
  osc.stop(time + 0.45)
}

function snare(ctx: BaseAudioContext, out: AudioNode, time: number): void {
  const noise = ctx.createBufferSource()
  noise.buffer = noiseBuffer(ctx)
  const band = ctx.createBiquadFilter()
  band.type = 'bandpass'
  band.frequency.value = 1800
  noise.connect(band)
  band.connect(envelope(ctx, out, time, 0.8, 0.18))
  noise.start(time)
  noise.stop(time + 0.2)

  const body = ctx.createOscillator()
  body.type = 'triangle'
  body.frequency.setValueAtTime(220, time)
  body.connect(envelope(ctx, out, time, 0.5, 0.1))
  body.start(time)
  body.stop(time + 0.12)
}

function hat(ctx: BaseAudioContext, out: AudioNode, time: number): void {
  const noise = ctx.createBufferSource()
  noise.buffer = noiseBuffer(ctx)
  const high = ctx.createBiquadFilter()
  high.type = 'highpass'
  high.frequency.value = 7000
  noise.connect(high)
  high.connect(envelope(ctx, out, time, 0.5, 0.05))
  noise.start(time)
  noise.stop(time + 0.06)
}

export const instruments: Record<InstrumentKind, (ctx: BaseAudioContext, out: AudioNode, time: number) => void> = {
  kick,
  snare,
  hat,
}

/** Metronome tick: higher pitch on the downbeat. */
export function click(ctx: BaseAudioContext, out: AudioNode, time: number, downbeat: boolean): void {
  const osc = ctx.createOscillator()
  osc.type = 'square'
  osc.frequency.value = downbeat ? 1500 : 1000
  osc.connect(envelope(ctx, out, time, 0.25, 0.03))
  osc.start(time)
  osc.stop(time + 0.04)
}
