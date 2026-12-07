import type { Track } from '../project'

/** Gain a track's channel should have, given mute and solo across the project. */
export function channelGain(track: Track, tracks: readonly Track[]): number {
  const anySolo = tracks.some((t) => t.solo)
  if (track.mute) return 0
  if (anySolo && !track.solo) return 0
  return track.volume
}

export interface Channel {
  input: GainNode
  panner: StereoPannerNode
}

/** source -> gain -> panner -> destination */
export function createChannel(ctx: BaseAudioContext, destination: AudioNode): Channel {
  const input = ctx.createGain()
  const panner = ctx.createStereoPanner()
  input.connect(panner)
  panner.connect(destination)
  return { input, panner }
}

/** Smoothly move an AudioParam to avoid zipper noise and clicks. */
export function rampParam(param: AudioParam, value: number, ctx: BaseAudioContext): void {
  param.setTargetAtTime(value, ctx.currentTime, 0.01)
}
