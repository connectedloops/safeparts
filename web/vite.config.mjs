import { existsSync, readdirSync } from 'node:fs'
import { join, relative } from 'node:path'

import react from '@vitejs/plugin-react'
import { defineConfig, normalizePath } from 'vite'

const componentCoverage = {
  name: 'component-coverage',
  apply: 'build',
  generateBundle() {
    const { root } = this.environment.config
    const dir = join(root, 'src/components')
    if (!existsSync(dir)) return

    const orphans = readdirSync(dir, { recursive: true, withFileTypes: true })
      .filter(entry => entry.isFile() && entry.name.endsWith('.tsx'))
      .map(entry => normalizePath(join(entry.parentPath, entry.name)))
      .filter(id => !this.getModuleInfo(id))
      .map(id => normalizePath(relative(root, id)))
      .sort()
    if (orphans.length) {
      this.error(`Import or remove components unreachable from the app:\n${orphans.join('\n')}`)
    }
  },
}

export default defineConfig({
  plugins: [react(), componentCoverage],
  server: {
    // In production, /help is static content built into dist/help.
    // In dev, proxy /help to the Starlight dev server for a seamless single-site feel.
    proxy: {
      '/help': {
        target: 'http://localhost:4321',
        changeOrigin: true,
      },
    },
  },
})
