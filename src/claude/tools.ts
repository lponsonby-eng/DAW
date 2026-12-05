// Shared by the browser (validates and runs tool calls) and the dev server
// (sends the definitions to Claude). Keep it free of DOM and Node APIs.
import { z } from 'zod'
import { MAX_BPM, MIN_BPM, STEPS_PER_BAR, type InstrumentKind, type Project } from '../project.ts'
import { uniqueTrackId, type Action } from '../state.ts'

const INSTRUMENTS = ['kick', 'snare', 'hat'] as const satisfies readonly InstrumentKind[]

const stepList = z
  .array(z.number().int().min(1).max(STEPS_PER_BAR))
  .describe('Step numbers 1-16 (16th notes; beats start on steps 1, 5, 9, 13)')

const schemas = {
  set_tempo: z.object({ bpm: z.number().min(MIN_BPM).max(MAX_BPM) }),
  set_metronome: z.object({ on: z.boolean() }),
  set_master_volume: z.object({ volume: z.number().min(0).max(1).describe('Linear gain 0-1') }),
  set_pattern: z.object({
    track_id: z.string(),
    steps: stepList,
    mode: z
      .enum(['replace', 'add', 'remove'])
      .describe('replace: exactly these steps sound; add: also turn these on; remove: turn these off'),
  }),
  set_track_mix: z.object({
    track_id: z.string(),
    volume: z.number().min(0).max(1).optional().describe('Linear gain 0-1'),
    pan: z.number().min(-1).max(1).optional().describe('-1 hard left, 0 centre, 1 hard right'),
    mute: z.boolean().optional(),
    solo: z.boolean().optional(),
  }),
  add_track: z.object({
    name: z.string().min(1).max(40),
    instrument: z.enum(INSTRUMENTS),
    steps: stepList.optional(),
  }),
  remove_track: z.object({ track_id: z.string() }),
  undo: z.object({}),
} as const

export type ToolName = keyof typeof schemas

const descriptions: Record<ToolName, string> = {
  set_tempo: 'Set the song tempo in BPM.',
  set_metronome: 'Turn the metronome click on or off.',
  set_master_volume: 'Set the master output volume.',
  set_pattern:
    "Edit a track's one-bar, 16-step pattern. Use mode 'replace' to write a whole new pattern, or 'add'/'remove' to change only some steps.",
  set_track_mix: "Change a track's volume, pan, mute or solo. Leave out what should stay the same.",
  add_track: 'Add a new drum track using one of the built-in instruments, optionally with a pattern.',
  remove_track: 'Delete a track. Only do this when the musician clearly asks for it.',
  undo: 'Undo the most recent change (yours or the musician\'s), including one still waiting for the next bar.',
}

/** Tool definitions in the shape the Messages API expects. */
export const toolDefinitions = (Object.keys(schemas) as ToolName[]).map((name) => {
  const { $schema: _ignored, ...input_schema } = z.toJSONSchema(schemas[name]) as Record<string, unknown>
  return {
    name,
    description: descriptions[name],
    input_schema: input_schema as { type: 'object'; [key: string]: unknown },
    eager_input_streaming: true,
  }
})

export type ToolOutcome =
  | { kind: 'edit'; actions: Action[]; label: string }
  | { kind: 'undo' }
  | { kind: 'error'; message: string }

function stepsToPattern(steps: number[]): boolean[] {
  return Array.from({ length: STEPS_PER_BAR }, (_, i) => steps.includes(i + 1))
}

function formatSteps(steps: number[]): string {
  return steps.length ? [...new Set(steps)].sort((a, b) => a - b).join(' ') : 'none'
}

/**
 * Turn one tool call into project actions, checked against the project as
 * it will be once earlier queued edits land. Pure: does not touch the store.
 */
export function planToolCall(name: string, input: unknown, project: Project): ToolOutcome {
  if (!(name in schemas)) return { kind: 'error', message: `Unknown tool "${name}".` }
  const parsed = schemas[name as ToolName].safeParse(input)
  if (!parsed.success) {
    return { kind: 'error', message: `Invalid input for ${name}: ${z.prettifyError(parsed.error)}` }
  }
  const findTrack = (id: string) => project.tracks.find((t) => t.id === id)
  const unknownTrack = (id: string): ToolOutcome => ({
    kind: 'error',
    message: `No track with id "${id}". Track ids: ${project.tracks.map((t) => t.id).join(', ') || 'none'}.`,
  })

  switch (name as ToolName) {
    case 'set_tempo': {
      const { bpm } = parsed.data as z.infer<typeof schemas.set_tempo>
      return { kind: 'edit', actions: [{ type: 'setBpm', bpm }], label: `Tempo ${Math.round(bpm)}` }
    }
    case 'set_metronome': {
      const { on } = parsed.data as z.infer<typeof schemas.set_metronome>
      return { kind: 'edit', actions: [{ type: 'setMetronome', on }], label: `Metronome ${on ? 'on' : 'off'}` }
    }
    case 'set_master_volume': {
      const { volume } = parsed.data as z.infer<typeof schemas.set_master_volume>
      return { kind: 'edit', actions: [{ type: 'setMasterVolume', volume }], label: `Master volume ${volume.toFixed(2)}` }
    }
    case 'set_pattern': {
      const { track_id, steps, mode } = parsed.data as z.infer<typeof schemas.set_pattern>
      const track = findTrack(track_id)
      if (!track) return unknownTrack(track_id)
      const wanted = stepsToPattern(steps)
      const pattern =
        mode === 'replace' ? wanted : track.steps.map((on, i) => (mode === 'add' ? on || wanted[i] : on && !wanted[i]))
      const verb = mode === 'replace' ? 'pattern' : mode === 'add' ? 'add steps' : 'remove steps'
      return {
        kind: 'edit',
        actions: [{ type: 'setSteps', id: track_id, steps: pattern }],
        label: `${track.name} ${verb} ${formatSteps(steps)}`,
      }
    }
    case 'set_track_mix': {
      const { track_id, ...changes } = parsed.data as z.infer<typeof schemas.set_track_mix>
      const track = findTrack(track_id)
      if (!track) return unknownTrack(track_id)
      const parts = Object.entries(changes)
        .filter(([, v]) => v !== undefined)
        .map(([k, v]) => `${k} ${typeof v === 'number' ? v.toFixed(2) : v ? 'on' : 'off'}`)
      if (parts.length === 0) return { kind: 'error', message: 'Nothing to change: give volume, pan, mute or solo.' }
      return {
        kind: 'edit',
        actions: [{ type: 'updateTrack', id: track_id, changes }],
        label: `${track.name} ${parts.join(', ')}`,
      }
    }
    case 'add_track': {
      const { name: trackName, instrument, steps } = parsed.data as z.infer<typeof schemas.add_track>
      const id = uniqueTrackId(project, trackName)
      return {
        kind: 'edit',
        actions: [
          {
            type: 'addTrack',
            track: { id, name: trackName, instrument, volume: 0.7, pan: 0, mute: false, solo: false, steps: stepsToPattern(steps ?? []) },
          },
        ],
        label: `Add track ${trackName} (id ${id})`,
      }
    }
    case 'remove_track': {
      const { track_id } = parsed.data as z.infer<typeof schemas.remove_track>
      const track = findTrack(track_id)
      if (!track) return unknownTrack(track_id)
      return { kind: 'edit', actions: [{ type: 'removeTrack', id: track_id }], label: `Remove track ${track.name}` }
    }
    case 'undo':
      return { kind: 'undo' }
  }
}
