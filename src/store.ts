import type { Project } from './project'
import { projectReducer, type Action } from './state'

export type Origin = 'you' | 'claude'

interface HistoryEntry {
  /** The project as it was before this change */
  before: Project
  label: string
}

interface PendingBatch {
  label: string
  actions: Action[]
}

export interface StoreSnapshot {
  project: Project
  undoLabel: string | null
  redoLabel: string | null
  /** Labels of changes waiting for the next bar line */
  pending: string[]
}

const HISTORY_LIMIT = 200

/** Projects are small plain data, so a structural compare is cheap. */
const sameProject = (a: Project, b: Project) => a === b || JSON.stringify(a) === JSON.stringify(b)
/** Rapid edits with the same key (e.g. one slider drag) become one undo step. */
const COALESCE_MS = 600

/**
 * Holds the project, undo/redo history and changes queued for the next bar.
 * Lives outside React so the audio engine can read and flush it from its
 * scheduling timer without waiting for a render.
 */
export class ProjectStore {
  private present: Project
  private past: HistoryEntry[] = []
  private future: HistoryEntry[] = []
  private queue: PendingBatch[] = []
  private coalesce: { key: string; at: number } | null = null
  private listeners = new Set<() => void>()
  private snapshot: StoreSnapshot
  private readonly now: () => number

  constructor(project: Project, now: () => number = () => performance.now()) {
    this.present = project
    this.now = now
    this.snapshot = this.buildSnapshot()
  }

  subscribe = (listener: () => void): (() => void) => {
    this.listeners.add(listener)
    return () => this.listeners.delete(listener)
  }

  getSnapshot = (): StoreSnapshot => this.snapshot

  get project(): Project {
    return this.present
  }

  /** The project as it will be once queued changes land. */
  projected(): Project {
    return this.queue.reduce((p, batch) => batch.actions.reduce(projectReducer, p), this.present)
  }

  /** Apply one edit now. Edits sharing a `coalesceKey` in quick succession undo together. */
  dispatch(action: Action, label: string, coalesceKey?: string): void {
    const next = projectReducer(this.present, action)
    if (sameProject(next, this.present)) return
    const t = this.now()
    const merge = coalesceKey !== undefined && this.coalesce?.key === coalesceKey && t - this.coalesce.at < COALESCE_MS
    if (!merge) this.pushHistory(label)
    this.coalesce = coalesceKey === undefined ? null : { key: coalesceKey, at: t }
    this.setPresent(next)
  }

  /** Apply several edits now as one undo step. */
  commit(actions: Action[], label: string): void {
    const next = actions.reduce(projectReducer, this.present)
    if (sameProject(next, this.present)) return
    this.pushHistory(label)
    this.coalesce = null
    this.setPresent(next)
  }

  /** Hold edits until the next bar line (see flushPending). */
  enqueue(actions: Action[], label: string): void {
    if (actions.length === 0) return
    this.queue.push({ label, actions })
    this.emit()
  }

  /** Drop the most recently queued batch. Returns its label. */
  cancelLastPending(): string | null {
    const batch = this.queue.pop()
    if (batch) this.emit()
    return batch?.label ?? null
  }

  /** Apply every queued batch as one undo step. Returns true if anything changed. */
  flushPending(): boolean {
    if (this.queue.length === 0) return false
    const batches = this.queue
    this.queue = []
    const before = this.present
    this.commit(
      batches.flatMap((b) => b.actions),
      batches.map((b) => b.label).join(', '),
    )
    if (this.present === before) this.emit()
    return this.present !== before
  }

  undo(): string | null {
    const entry = this.past.pop()
    if (!entry) return null
    this.future.push({ before: this.present, label: entry.label })
    this.coalesce = null
    this.setPresent(entry.before)
    return entry.label
  }

  redo(): string | null {
    const entry = this.future.pop()
    if (!entry) return null
    this.past.push({ before: this.present, label: entry.label })
    this.coalesce = null
    this.setPresent(entry.before)
    return entry.label
  }

  private pushHistory(label: string): void {
    this.past.push({ before: this.present, label })
    if (this.past.length > HISTORY_LIMIT) this.past.shift()
    this.future = []
  }

  private setPresent(project: Project): void {
    this.present = project
    this.emit()
  }

  private buildSnapshot(): StoreSnapshot {
    return {
      project: this.present,
      undoLabel: this.past.at(-1)?.label ?? null,
      redoLabel: this.future.at(-1)?.label ?? null,
      pending: this.queue.map((b) => b.label),
    }
  }

  private emit(): void {
    this.snapshot = this.buildSnapshot()
    for (const listener of this.listeners) listener()
  }
}
