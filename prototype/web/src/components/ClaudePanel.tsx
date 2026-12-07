import { useEffect, useRef, useState } from 'react'
import { ClaudeSession, httpTransport, type SessionDeps } from '../claude/session'

type Item =
  | { id: number; kind: 'user' | 'claude' | 'error'; text: string }
  | { id: number; kind: 'action'; text: string; ok: boolean }

/** Session callbacks; must be stable for the life of the panel. */
export type ClaudeTools = Omit<SessionDeps, 'transport' | 'emit'>

export function ClaudePanel({ tools }: { tools: ClaudeTools }) {
  const [items, setItems] = useState<Item[]>([])
  const [busy, setBusy] = useState(false)
  const [draft, setDraft] = useState('')
  const nextId = useRef(0)
  const listRef = useRef<HTMLOListElement>(null)

  const [session] = useState(
    () =>
      new ClaudeSession({
        ...tools,
        transport: httpTransport,
        emit: (event) => {
          if (event.type === 'idle') return setBusy(false)
          setItems((prev) => {
            const id = nextId.current++
            switch (event.type) {
              case 'user':
                return [...prev, { id, kind: 'user', text: event.text }]
              case 'text': {
                const last = prev.at(-1)
                if (last?.kind === 'claude') return [...prev.slice(0, -1), { ...last, text: last.text + event.delta }]
                return [...prev, { id, kind: 'claude', text: event.delta }]
              }
              case 'action':
                return [...prev, { id, kind: 'action', text: event.label, ok: event.ok }]
              case 'error':
                return [...prev, { id, kind: 'error', text: event.message }]
            }
          })
        },
      }),
  )

  useEffect(() => {
    listRef.current?.lastElementChild?.scrollIntoView({ block: 'end' })
  }, [items])

  const submit = () => {
    if (!draft.trim() || session.isBusy) return
    setBusy(true)
    void session.send(draft)
    setDraft('')
  }

  return (
    <aside className="claude">
      <div className="claude-head">
        <h2>Claude</h2>
        <button
          className="link"
          onClick={() => {
            session.reset()
            setItems([])
          }}
          disabled={busy || items.length === 0}
          title="Start a new conversation; the song is kept"
        >
          New chat
        </button>
      </div>
      <ol className="claude-log" ref={listRef} aria-live="polite">
        {items.length === 0 && (
          <li className="hint">
            Ask for changes while you play, e.g. “kick on every beat and a snare on 2 and 4” or “make the hats busier and
            pan them left”.
          </li>
        )}
        {items.map((item) => (
          <li key={item.id} className={`msg msg-${item.kind}${item.kind === 'action' && !item.ok ? ' failed' : ''}`}>
            {item.kind === 'action' ? (item.ok ? '✓ ' : '✗ ') + item.text : item.text.trim()}
          </li>
        ))}
        {busy && <li className="msg msg-thinking">Claude is working…</li>}
      </ol>
      <form
        className="claude-input"
        onSubmit={(e) => {
          e.preventDefault()
          submit()
        }}
      >
        <textarea
          value={draft}
          onChange={(e) => setDraft(e.target.value)}
          onKeyDown={(e) => {
            if (e.key === 'Enter' && !e.shiftKey) {
              e.preventDefault()
              submit()
            }
          }}
          placeholder="Tell Claude what to change…"
          rows={2}
          aria-label="Message to Claude"
        />
        <button type="submit" disabled={busy || !draft.trim()}>
          Send
        </button>
      </form>
    </aside>
  )
}
