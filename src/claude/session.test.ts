import type Anthropic from '@anthropic-ai/sdk'
import { describe, expect, it } from 'vitest'
import { createDefaultProject } from '../project'
import { ProjectStore } from '../store'
import { describeProject } from './prompt'
import { ClaudeSession, TransportError, type SessionEvent, type Transport } from './session'

type Message = Anthropic.Beta.BetaMessage
type Block = Message['content'][number]

function reply(content: Block[], stop_reason: Message['stop_reason']): Message {
  return { id: 'msg', type: 'message', role: 'assistant', model: 'test', content, stop_reason } as unknown as Message
}
const text = (t: string) => ({ type: 'text', text: t, citations: null }) as unknown as Block
const toolUse = (id: string, name: string, input: unknown) => ({ type: 'tool_use', id, name, input }) as unknown as Block

/** A fake Claude that plays back scripted replies and records what it was sent. */
function scripted(...replies: (Message | Error)[]) {
  const seen: Anthropic.Beta.BetaMessageParam[][] = []
  const transport: Transport = async (messages, onText) => {
    seen.push(structuredClone(messages))
    const next = replies.shift()
    if (!next) throw new Error('no more scripted replies')
    if (next instanceof Error) throw next
    for (const block of next.content) if (block.type === 'text') onText(block.text)
    return next
  }
  return { transport, seen }
}

function setup(transport: Transport, playing = false) {
  const store = new ProjectStore(createDefaultProject(), () => 0)
  const events: SessionEvent[] = []
  const session = new ClaudeSession({
    transport,
    describe: () => describeProject(store.projected(), playing),
    getProject: () => store.projected(),
    applyEdit: (actions, label) => {
      if (playing) {
        store.enqueue(actions, label)
        return 'Queued for the next bar.'
      }
      store.commit(actions, label)
      return 'Applied.'
    },
    undo: () => store.undo() ?? 'Nothing to undo.',
    emit: (e) => events.push(e),
  })
  return { store, events, session }
}

describe('ClaudeSession', () => {
  it('runs tool calls, returns results, and finishes with Claude’s reply', async () => {
    const { transport, seen } = scripted(
      reply([toolUse('t1', 'set_pattern', { track_id: 'kick', steps: [13], mode: 'replace' }), toolUse('t2', 'set_tempo', { bpm: 124 })], 'tool_use'),
      reply([text('Kick on beat 4 only, tempo 124.')], 'end_turn'),
    )
    const { store, events, session } = setup(transport)
    await session.send('kick on every 4th beat, and speed up a bit')

    expect(store.project.bpm).toBe(124)
    expect(store.project.tracks[0].steps.flatMap((on, i) => (on ? [i + 1] : []))).toEqual([13])

    // First request carries the project state and the musician's words.
    const first = seen[0][0].content as Anthropic.Beta.BetaTextBlockParam[]
    expect(first[0].text).toContain('<project_state>')
    expect(first[0].text).toContain('kick on every 4th beat')

    // Second request returns both tool results in one user message.
    const results = seen[1].at(-1)!.content as Anthropic.Beta.BetaToolResultBlockParam[]
    expect(results.map((r) => r.tool_use_id)).toEqual(['t1', 't2'])
    expect(results.every((r) => r.content === 'Applied.' && !r.is_error)).toBe(true)

    expect(events.filter((e) => e.type === 'action').map((e) => e.type === 'action' && e.label)).toEqual([
      'Kick pattern 13',
      'Tempo 124',
    ])
    expect(events.at(-1)).toEqual({ type: 'idle' })
    expect(session.isBusy).toBe(false)
  })

  it('reports a bad tool call back to Claude as an error so it can recover', async () => {
    const { transport, seen } = scripted(
      reply([toolUse('t1', 'set_track_mix', { track_id: 'bass', mute: true })], 'tool_use'),
      reply([text('There is no bass track.')], 'end_turn'),
    )
    const { session } = setup(transport)
    await session.send('mute the bass')
    const result = (seen[1].at(-1)!.content as Anthropic.Beta.BetaToolResultBlockParam[])[0]
    expect(result.is_error).toBe(true)
    expect(result.content).toContain('No track with id "bass"')
  })

  it('queues edits while playing and sees its own queued edits', async () => {
    const { transport } = scripted(
      reply([toolUse('t1', 'add_track', { name: 'Perc', instrument: 'hat' })], 'tool_use'),
      reply([toolUse('t2', 'set_pattern', { track_id: 'perc', steps: [3, 7], mode: 'replace' })], 'tool_use'),
      reply([text('Added a percussion line.')], 'end_turn'),
    )
    const { store, session } = setup(transport, true)
    await session.send('add some percussion')
    expect(store.project.tracks).toHaveLength(3)
    expect(store.getSnapshot().pending).toHaveLength(2)
    store.flushPending()
    expect(store.project.tracks.at(-1)!.steps.flatMap((on, i) => (on ? [i + 1] : []))).toEqual([3, 7])
  })

  it('retries a dropped connection, then succeeds', async () => {
    const { transport, seen } = scripted(new TransportError('dropped', true), reply([text('Done.')], 'end_turn'))
    const { events, session } = setup(transport)
    await session.send('hi')
    expect(seen).toHaveLength(2)
    expect(events.some((e) => e.type === 'error')).toBe(false)
  })

  it('forgets a failed request so the next one starts clean', async () => {
    const { transport, seen } = scripted(new TransportError('signed out', false), reply([text('Hi.')], 'end_turn'))
    const { events, session } = setup(transport)
    await session.send('first')
    expect(events).toContainEqual({ type: 'error', message: 'signed out' })
    await session.send('second')
    expect(seen[1]).toHaveLength(1)
  })

  it('does not run tools from a refused turn', async () => {
    const { transport } = scripted(reply([toolUse('t1', 'set_tempo', { bpm: 200 })], 'refusal'))
    const { store, events, session } = setup(transport)
    await session.send('something')
    expect(store.project.bpm).toBe(110)
    expect(events.some((e) => e.type === 'error')).toBe(true)
  })
})
