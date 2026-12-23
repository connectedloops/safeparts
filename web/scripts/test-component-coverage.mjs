import assert from 'node:assert/strict'
import { mkdirSync, mkdtempSync, realpathSync, rmSync, writeFileSync } from 'node:fs'
import { tmpdir } from 'node:os'
import { join } from 'node:path'
import { fileURLToPath } from 'node:url'

import { build } from 'vite'

const root = realpathSync(mkdtempSync(join(tmpdir(), 'safeparts-components-')))
const configFile = fileURLToPath(new URL('../vite.config.mjs', import.meta.url))
const buildApp = () => build({ root, configFile, logLevel: 'silent', build: { write: false } })

try {
  mkdirSync(join(root, 'src/components/nested'), { recursive: true })
  writeFileSync(join(root, 'index.html'), '<script type="module" src="/src/main.ts"></script>')
  writeFileSync(join(root, 'src/main.ts'), `
    import Title from './components/Title'
    document.title = Title()
    import('./components/nested/Lazy').then(({ default: Lazy }) => Lazy())
  `)
  writeFileSync(join(root, 'src/components/Title.tsx'), 'export default () => "Title"')
  writeFileSync(join(root, 'src/components/nested/Lazy.tsx'), 'export default () => "Lazy"')
  writeFileSync(join(root, 'src/Outside.tsx'), 'export default () => null')
  writeFileSync(join(root, 'src/components/helper.ts'), 'export const unused = true')
  await buildApp()

  writeFileSync(join(root, 'src/components/nested/Orphan.tsx'), 'export default () => null')
  await assert.rejects(buildApp, /src\/components\/nested\/Orphan\.tsx/)
} finally {
  rmSync(root, { recursive: true, force: true })
}
