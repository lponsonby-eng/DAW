import type Anthropic from '@anthropic-ai/sdk'
import type { Project } from '../project.ts'
import type { Action } from '../state.ts'
import { planToolCall } from './tools.ts'

type MessageParam = Anthropic.Beta.BetaMessageParam
type Message = Anthropic.Beta.BetaMessage
type ToolResult = Anthropic.Beta.BetaToolResultBlockParam

/** Thrown by a transport. `retryable` failures re-send the same request. */
export class TransportError extends Error {
  readonly retryable: boolean
  constructor(message: string, retryable: boolean) {
    super(message)
    this.retryable = retryable
  }
}

/** Sends the conversation to Claude, streams reply text, resolves with the full message. */
export type Transport = (messages: MessageParam[], onText: (delta: string) => void) => Promise<Message>

export type SessionEvent =
  | { type: 'user'; text: string }
  | { type: 'text'; delta: string }
  | { type: 'action'; label: string; note: string; ok: boolean }
  | { type: 'error'; message: string }
  | { type: 'idle' }

export interface SessionDeps {
  transport: Transport
  /** Project state text sent with each message */
  describe(): string
  /** The project as it will be once queued edits land */
  getProject(): Project
  /** Apply or queue an edit; returns a note for Claude, e.g. "Queued for the next bar." */
  applyEdit(actions: Action[], label: string): string
  /** Undo the latest change; returns a note for Claude */
  undo(): string
  emit(event: SessionEvent): void
}

/** Round trips allowed for one request, so a confused model can't loop forever. */
const MAX_ROUNDS = 8
const MAX_RETRIES = 2

/**
 * One conversation with Claude. Runs the tool loop in the browser, so tool
 * calls act directly on the live project.
 */
export class ClaudeSession {
  private messages: MessageParam[] = []
  private busy = false
  private readonly deps: SessionDeps

  constructor(deps: SessionDeps) {
    this.deps = deps
  }

  get isBusy(): boolean {
    return this.busy
  }

  async send(text: string): Promise<void> {
    const trimmed = text.trim()
    if (!trimmed || this.busy) return
    this.busy = true
    const { emit } = this.deps
    const startLength = this.messages.length
    let toolsRan = false
    emit({ type: 'user', text: trimmed })
    this.messages.push({
      role: 'user',
      content: [{ type: 'text', text: `<project_state>\n${this.deps.describe()}\n</project_state>\n\n${trimmed}` }],
    })

    try {
      for (let round = 0; round < MAX_ROUNDS; round++) {
        const message = await this.call()

        if (message.stop_reason === 'refusal') {
          emit({ type: 'error', message: 'Claude declined that request.' })
          // Keep the history valid for the next message: a refused turn may
          // hold a cut-off tool call, so don't send it back.
          if (!toolsRan) this.messages.length = startLength
          return
        }
        if (message.stop_reason === 'max_tokens') {
          emit({ type: 'error', message: 'Claude’s reply was cut off. Try asking for less at once.' })
          if (!toolsRan) this.messages.length = startLength
          return
        }

        this.messages.push({ role: 'assistant', content: message.content })
        const calls = message.content.filter((b): b is Anthropic.Beta.BetaToolUseBlock => b.type === 'tool_use')
        if (message.stop_reason === 'pause_turn') continue
        if (calls.length === 0) return

        const results: ToolResult[] = calls.map((call) => this.runTool(call))
        toolsRan = true
        this.messages.push({ role: 'user', content: results })
      }
      emit({ type: 'error', message: 'Claude took too many steps on that one; stopped.' })
    } catch (err) {
      emit({ type: 'error', message: err instanceof Error ? err.message : String(err) })
      // Without a reply the request never happened; with edits made, keep
      // the history so Claude knows about them.
      if (!toolsRan) this.messages.length = startLength
    } finally {
      this.busy = false
      emit({ type: 'idle' })
    }
  }

  /** Forget the conversation (the project is untouched). */
  reset(): void {
    if (!this.busy) this.messages = []
  }

  private async call(): Promise<Message> {
    for (let attempt = 0; ; attempt++) {
      try {
        return await this.deps.transport(this.messages, (delta) => this.deps.emit({ type: 'text', delta }))
      } catch (err) {
        if (!(err instanceof TransportError) || !err.retryable || attempt >= MAX_RETRIES) throw err
      }
    }
  }

  private runTool(call: Anthropic.Beta.BetaToolUseBlock): ToolResult {
    const outcome = planToolCall(call.name, call.input, this.deps.getProject())
    let note: string
    let ok = true
    let label = call.name
    if (outcome.kind === 'error') {
      note = outcome.message
      ok = false
    } else if (outcome.kind === 'undo') {
      note = this.deps.undo()
      label = 'Undo'
    } else {
      label = outcome.label
      note = this.deps.applyEdit(outcome.actions, outcome.label)
    }
    this.deps.emit({ type: 'action', label, note, ok })
    return { type: 'tool_result', tool_use_id: call.id, content: note, ...(ok ? {} : { is_error: true }) }
  }
}

/** Transport that talks to the dev server's /api/claude route. */
export const httpTransport: Transport = async (messages, onText) => {
  let res: Response
  try {
    res = await fetch('/api/claude', {
      method: 'POST',
      headers: { 'content-type': 'application/json' },
      body: JSON.stringify({ messages }),
    })
  } catch {
    throw new TransportError('Could not reach the DAW server. Is `npm run dev` running?', false)
  }
  if (!res.ok || !res.body) {
    const body = (await res.json().catch(() => null)) as { error?: string } | null
    throw new TransportError(body?.error ?? `Server error ${res.status}`, false)
  }

  const reader = res.body.pipeThrough(new TextDecoderStream()).getReader()
  let buffer = ''
  for (;;) {
    const { value, done } = await reader.read()
    if (done) break
    buffer += value
    let newline: number
    while ((newline = buffer.indexOf('\n')) >= 0) {
      const line = buffer.slice(0, newline).trim()
      buffer = buffer.slice(newline + 1)
      if (!line) continue
      const event = JSON.parse(line) as ServerEvent
      if (event.type === 'text') onText(event.text)
      else if (event.type === 'message') return event.message
      else throw new TransportError(event.message, event.retryable)
    }
  }
  throw new TransportError('The connection closed before Claude finished.', true)
}

/** One line of the /api/claude NDJSON stream. */
export type ServerEvent =
  | { type: 'text'; text: string }
  | { type: 'message'; message: Message }
  | { type: 'error'; message: string; retryable: boolean }
