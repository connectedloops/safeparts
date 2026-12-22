import assert from 'node:assert/strict'
import { readFile } from 'node:fs/promises'

import { test } from '@playwright/test'

import initWasm, { inspect_share, split_secret } from '../src/wasm_pkg/safeparts_wasm.js'

test.describe.configure({ retries: 0 })

test('WASM split validates JavaScript counts before narrowing to bytes', async () => {
  const bytes = await readFile(new URL('../src/wasm_pkg/safeparts_wasm_bg.wasm', import.meta.url))
  await initWasm({ module_or_path: Uint8Array.from(bytes) })
  const secret = new Uint8Array([42])
  const invalid: [unknown, unknown][] = [
    [257, 3], [2, 259], [2.5, 3], [2, 3.5], [-255, 3], [2, -253],
    [0, 3], [1, 0], [3, 2], [NaN, 3], [2, NaN], [Infinity, 3], [2, -Infinity],
    ['2', 3], [2, '3'], [true, 3], [1, null], [undefined, 3], [2n, 3], [2, [3]],
    [{ valueOf: () => assert.fail('must not coerce a JavaScript object') }, 3],
  ]
  for (const [index, [k, n]] of invalid.entries()) {
    assert.throws(
      // @ts-expect-error JavaScript callers can bypass the generated number types.
      () => split_secret(secret, k, n, 'base64url'),
      (error: unknown) => typeof error === 'string' && error.length > 0,
      `Expected a string error for invalid case ${index}`,
    )
  }

  for (const [k, n] of [[1, 1], [2, 3], [255, 255]]) {
    const shares = split_secret(secret, k, n, 'base64url')
    assert.equal(shares.length, n)
    const info = inspect_share(shares[n - 1], 'base64url')
    assert.deepEqual([info.k, info.n, info.x], [k, n, n])
  }
})
