import { STEPS_PER_BAR, STEPS_PER_BEAT, type Project } from '../project'
import { click, instruments } from './instruments'
import { channelGain, createChannel, type Channel } from './mixer'

/** The project's mixer graph: one channel per track, all summed into a master gain. */
export interface Mix {
  master: GainNode
  channels: Map<string, Channel>
}

export function createMix(ctx: BaseAudioContext, destination: AudioNode): Mix {
  const master = ctx.createGain()
  master.connect(destination)
  return { master, channels: new Map() }
}

/** Create missing channels and set every channel's level and pan. */
export function syncMix(ctx: BaseAudioContext, mix: Mix, project: Project, apply: (p: AudioParam, v: number) => void): void {
  apply(mix.master.gain, project.masterVolume)
  for (const track of project.tracks) {
    let channel = mix.channels.get(track.id)
    if (!channel) {
      channel = createChannel(ctx, mix.master)
      mix.channels.set(track.id, channel)
      channel.input.gain.value = channelGain(track, project.tracks)
      channel.panner.pan.value = track.pan
    }
    apply(channel.input.gain, channelGain(track, project.tracks))
    apply(channel.panner.pan, track.pan)
  }
}

/** Queue every sound that belongs on `step` at `time`. */
export function scheduleStep(ctx: BaseAudioContext, mix: Mix, project: Project, step: number, time: number): void {
  const index = step % STEPS_PER_BAR
  for (const track of project.tracks) {
    const channel = mix.channels.get(track.id)
    if (channel && track.steps[index]) instruments[track.instrument](ctx, channel.input, time)
  }
  if (project.metronome && index % STEPS_PER_BEAT === 0) {
    click(ctx, mix.master, time, index === 0)
  }
}
