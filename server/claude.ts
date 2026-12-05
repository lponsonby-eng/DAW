// Dev/preview server route: POST /api/claude streams one Claude turn back as
// NDJSON. Credentials stay on this side; the browser never sees them.
import Anthropic from '@anthropic-ai/sdk'
import type { IncomingMessage, ServerResponse } from 'node:http'
import { SYSTEM_PROMPT } from '../src/claude/prompt.ts'
import type { ServerEvent } from '../src/claude/session.ts'
import { toolDefinitions } from '../src/claude/tools.ts'

const MODEL = process.env.CLAUDE_MODEL ?? 'claude-opus-5-5'
// Live performance favours quick answers; raise for harder arranging requests.
const EFFORT = (process.env.CLAUDE_EFFORT ?? 'low') as 'low' | 'medium' | 'high' | 'xhigh' | 'max'
const MAX_BODY_BYTES = 5 * 1024 * 1024

const SIGN_IN_HELP =
  'Claude could not sign in. Run `ant auth login` (or set ANTHROPIC_API_KEY) in the terminal, then restart `npm run dev`.'

let client: Anthropic | null = null

function readBody(req: IncomingMessage): Promise<string> {
  return new Promise((resolve, reject) => {
    let size = 0
    const chunks: Buffer[] = []
    req.on('data', (chunk: Buffer) => {
      size += chunk.length
      if (size > MAX_BODY_BYTES) {
        reject(new Error('Request too large'))
        req.destroy()
      } else chunks.push(chunk)
    })
    req.on('end', () => resolve(Buffer.concat(chunks).toString('utf8')))
    req.on('error', reject)
  })
}

function describeError(err: unknown): { message: string; retryable: boolean } {
  if (err instanceof Anthropic.AuthenticationError || err instanceof Anthropic.PermissionDeniedError) {
    return { message: SIGN_IN_HELP, retryable: false }
  }
  if (err instanceof Anthropic.RateLimitError) {
    return { message: 'Claude is rate limited right now. Try again in a moment.', retryable: false }
  }
  if (err instanceof Anthropic.APIConnectionError) {
    return { message: 'Lost the connection to Claude.', retryable: true }
  }
  if (err instanceof Anthropic.APIError) {
    return { message: `Claude API error ${err.status ?? ''}: ${err.message}`, retryable: false }
  }
  if (err instanceof Anthropic.AnthropicError) {
    // Raised before any request when no credentials can be found.
    return { message: SIGN_IN_HELP, retryable: false }
  }
  // Typically a tool input that could not be parsed mid-stream: worth one more try.
  return { message: err instanceof Error ? err.message : String(err), retryable: true }
}

export async function handleClaudeRequest(req: IncomingMessage, res: ServerResponse): Promise<void> {
  if (req.method !== 'POST') {
    res.writeHead(405, { 'content-type': 'application/json' }).end(JSON.stringify({ error: 'Use POST' }))
    return
  }
  let messages: Anthropic.Beta.BetaMessageParam[]
  try {
    const body = JSON.parse(await readBody(req)) as { messages?: unknown }
    if (!Array.isArray(body.messages) || body.messages.length === 0) throw new Error('messages must be a non-empty array')
    messages = body.messages as Anthropic.Beta.BetaMessageParam[]
  } catch (err) {
    res.writeHead(400, { 'content-type': 'application/json' }).end(JSON.stringify({ error: String(err) }))
    return
  }

  res.writeHead(200, { 'content-type': 'application/x-ndjson', 'cache-control': 'no-cache' })
  const send = (event: ServerEvent) => res.write(JSON.stringify(event) + '\n')

  try {
    client ??= new Anthropic()
    const stream = client.beta.messages.stream({
      model: MODEL,
      max_tokens: 16000,
      system: SYSTEM_PROMPT,
      tools: toolDefinitions,
      messages,
      thinking: { type: 'adaptive' },
      output_config: { effort: EFFORT },
      // System prompt and tools never change, so they are cached between turns.
      cache_control: { type: 'ephemeral' },
      // If a request is declined, retry it on a suitable fallback model.
      betas: ['server-side-fallback-2026-07-01'],
      fallbacks: 'default',
    })
    req.on('close', () => {
      if (!res.writableEnded) stream.abort()
    })
    stream.on('text', (text) => send({ type: 'text', text }))
    const message = await stream.finalMessage()
    send({ type: 'message', message })
  } catch (err) {
    if (err instanceof Anthropic.AuthenticationError || err instanceof Anthropic.AnthropicError) client = null
    send({ type: 'error', ...describeError(err) })
  } finally {
    res.end()
  }
}
