import react from '@vitejs/plugin-react'
import { defineConfig, type Plugin } from 'vite'
import { handleClaudeRequest } from './server/claude.ts'

/** Serves POST /api/claude from the dev and preview servers. */
function claudeApi(): Plugin {
  // Must return nothing: a function returned from these hooks runs as a post-middleware hook.
  const mount = (server: { middlewares: { use: (path: string, fn: typeof handleClaudeRequest) => unknown } }): void => {
    server.middlewares.use('/api/claude', (req, res) => handleClaudeRequest(req, res))
  }
  return { name: 'claude-api', configureServer: mount, configurePreviewServer: mount }
}

// https://vite.dev/config/
export default defineConfig({
  plugins: [react(), claudeApi()],
})
