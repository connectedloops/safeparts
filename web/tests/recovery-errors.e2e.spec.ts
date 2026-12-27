import { readFile } from 'node:fs/promises'

import { expect, test, type Locator } from '@playwright/test'

import { expectNoA11yViolations, waitForWasmReady } from './a11y-utils'

import initWasm, { combine_share_input, combine_shares, split_secret } from '../src/wasm_pkg/safeparts_wasm.js'

test.beforeAll(async () => {
  const bytes = await readFile(new URL('../src/wasm_pkg/safeparts_wasm_bg.wasm', import.meta.url))
  await initWasm({ module_or_path: Uint8Array.from(bytes) })
})

function failure(operation: () => unknown): unknown {
  try { operation() } catch (error) { return error }
  throw new Error('Expected recovery to fail')
}

function bounds(field: Locator) {
  return field.evaluate(element => {
    const { left, right, width, height, top, bottom } = element.getBoundingClientRect()
    return { left, right, width, height, top, bottom }
  })
}

test('public WASM recovery errors expose only stable codes and safe counts', () => {
  const shares = split_secret(new TextEncoder().encode('synthetic recovery boundary'), 3, 3, 'base64url') as string[]
  expect(failure(() => combine_shares(shares.slice(0, 1), 'base64url'))).toEqual({ code: 'insufficient_shares', required: 3, provided: 1 })
  expect(failure(() => combine_shares([shares[0], shares[0], shares[1]], 'base64url'))).toEqual({ code: 'duplicate_share', coordinate: 1 })
  const other = split_secret(new TextEncoder().encode('synthetic other set'), 3, 3, 'base64url') as string[]
  expect(failure(() => combine_shares([shares[0], shares[1], other[2]], 'base64url'))).toEqual({ code: 'inconsistent_shares' })
  const protectedShares = split_secret(new TextEncoder().encode('synthetic protected boundary'), 2, 2, 'base64url', 'synthetic passphrase') as string[]
  expect(failure(() => combine_shares(protectedShares, 'base64url'))).toEqual({ code: 'passphrase_required' })
  expect(failure(() => combine_shares(protectedShares, 'base64url', 'synthetic wrong passphrase'))).toEqual({ code: 'decryption_failed' })
})

for (const locale of ['en', 'ar'] as const) {
  test(`${locale}: unexpected boundary failures and legacy strings use a safe fallback`, async ({ page }) => {
    const errors: unknown[] = [
      'SECRET synthetic legacy exception',
      { code: 'future_code', message: 'SECRET synthetic exception' },
      { code: 'insufficient_shares', required: 'SECRET', provided: 1 },
      { code: 'insufficient_shares', required: 999, provided: -1 },
    ]
    const wasmModuleUrl = /\/(?:src\/wasm_pkg\/safeparts_wasm|assets\/safeparts_wasm-[^/]+)\.js(?:\?.*)?$/
    for (const error of errors) {
      let intercepted = false
      await page.route(wasmModuleUrl, async route => {
        await route.fulfill({
          contentType: 'application/javascript',
          body: `export default async function init() {}\nexport function combine_share_input() { throw ${JSON.stringify(error)}; }`,
        })
        intercepted = true
      })
      await page.goto('/')
      await expect.poll(() => intercepted, { message: 'Generated WASM module mock must be intercepted' }).toBe(true)
      if (locale === 'ar') await page.getByRole('button', { name: 'العربية' }).click()
      await page.getByRole('tab', { name: /combine|استعادة/i }).click()
      const panel = page.locator('#combine-panel')
      await panel.locator('textarea').first().fill('synthetic input')
      await panel.getByRole('button', { name: /^(combine|استعادة)$/i }).click()
      await expect(panel.getByRole('alert')).toContainText(locale === 'en' ? 'Recovery failed' : 'تعذّرت الاستعادة')
      await expect(panel.getByRole('alert')).not.toContainText('SECRET')
      await expect(panel.locator('textarea[aria-invalid="true"]')).toHaveCount(0)
      await page.unroute(wasmModuleUrl)
    }
  })

  test(`${locale}: Combine keeps concise format options and full-width shares in numbered order`, async ({ page }) => {
    const sample = 'synthetic-paste'.repeat(20)
    await page.addInitScript(text => {
      Object.defineProperty(navigator, 'permissions', { value: undefined })
      Object.defineProperty(navigator, 'clipboard', { value: { readText: async () => text } })
    }, sample)
    await page.goto('/')
    await waitForWasmReady(page)
    if (locale === 'ar') await page.getByRole('button', { name: 'العربية' }).click()
    await page.getByRole('tab', { name: /combine|استعادة/i }).click()
    const panel = page.locator('#combine-panel')
    const format = panel.getByRole('radiogroup', { name: locale === 'en' ? 'Share format' : 'صيغة الحصة', exact: true })
    await expect(format.getByRole('radio', { name: locale === 'en' ? 'Words' : 'كلمات', exact: true })).toBeChecked()
    await expect(format.getByRole('radio', { name: locale === 'en' ? 'Letters' : 'أحرف', exact: true })).toBeVisible()
    const name = locale === 'en' ? 'Recovery share' : 'حصة استرداد'
    const share = (number: number) => panel.getByRole('textbox', { name: `${name} ${number}`, exact: true })
    await expect(share(1)).toBeVisible()
    await expect(share(2)).toBeVisible()
    await panel.getByRole('button', { name: locale === 'en' ? 'Add share' : 'إضافة حصة', exact: true }).click()
    await share(3).fill('synthetic third field')

    const remove = panel.getByRole('button', { name: locale === 'en' ? 'Remove' : 'حذف', exact: true }).nth(1)
    const paste = panel.getByRole('button', { name: /^(Paste share|لصق الحصة) 2$/ })
    const clear = panel.getByRole('button', { name: /^(Clear share|مسح الحصة) 2$/ })
    for (const width of [1280, 320]) {
      await page.setViewportSize({ width, height: 800 })
      await remove.hover()
      const passphrase = await bounds(panel.locator('#recover-passphrase'))
      const boxes = await Promise.all([share(1), share(2), share(3)].map(bounds))
      for (const [index, box] of boxes.entries()) {
        expect(box.left).toBeCloseTo(passphrase.left)
        expect(box.width).toBeCloseTo(passphrase.width)
        if (index > 0) expect(box.top).toBeGreaterThanOrEqual(boxes[index - 1].bottom)
      }

      const field = boxes[1]
      const inset = (box: typeof field) => locale === 'en' ? field.right - box.right : box.left - field.left
      expect(await bounds(remove)).toMatchObject({ width: 44, height: 44 })
      const surface = remove.locator('svg').locator('..')
      await expect(remove).toHaveCSS('background-color', 'rgba(0, 0, 0, 0)')
      await expect(surface).not.toHaveCSS('background-color', 'rgba(0, 0, 0, 0)')
      const highlight = await bounds(surface)
      expect.soft(highlight).toMatchObject({ width: 28, height: 28 })
      expect.soft(field.top - highlight.bottom).toBeGreaterThanOrEqual(6)
      expect(inset(highlight)).toBeLessThanOrEqual(16)
      await expect(share(2)).toHaveCSS('direction', 'ltr')
      await expect(share(2)).toHaveCSS(locale === 'en' ? 'padding-right' : 'padding-left', '48px')
      await expect(paste).toBeVisible()
      for (const action of [paste, clear]) {
        const box = await bounds(action)
        expect(inset(box)).toBeGreaterThanOrEqual(0)
        expect(inset(box)).toBeLessThanOrEqual(16)
        expect(box.top).toBeGreaterThanOrEqual(field.top)
        expect(box.bottom).toBeLessThanOrEqual(field.bottom)
        await action.click()
        await expect(share(2)).toHaveValue(action === paste ? sample : '')
      }
    }

    await page.setViewportSize({ width: 1280, height: 800 })
    await paste.click()
    await expect(share(2)).toHaveValue(sample)
    await page.setViewportSize({ width: 320, height: 800 })
    await expect.poll(() => share(2).evaluate(el => el.scrollHeight - el.clientHeight)).toBe(0)
    await clear.click()
    await page.evaluate(() => {
      navigator.clipboard.readText = async () => { throw new DOMException('Denied') }
    })
    await paste.click()
    await expect(share(2)).toBeFocused()
    await expect(panel.getByRole('status')).toContainText(locale === 'en' ? 'manually' : 'يدويًا')
    await page.evaluate(() => {
      navigator.clipboard.readText = () => new Promise(resolve => {
        window.addEventListener('finish-read', () => resolve('late paste'), { once: true })
      })
    })
    await paste.click()
    await share(2).fill('typed while waiting')
    await page.evaluate(() => window.dispatchEvent(new Event('finish-read')))
    await expect(share(2)).toHaveValue('typed while waiting')
    await clear.click()
    await paste.click()
    await remove.click()
    await page.evaluate(() => window.dispatchEvent(new Event('finish-read')))
    await expect(share(2)).toHaveValue('synthetic third field')
    await expect(share(3)).toHaveCount(0)
    await expectNoA11yViolations(page)
  })

  test(`${locale}: recovery errors give safe localized actions through real WASM`, async ({ page }) => {
    const diagnostics: string[] = []
    page.on('console', message => diagnostics.push(message.text()))
    page.on('pageerror', error => diagnostics.push(error.message))
    await page.goto('/')
    await waitForWasmReady(page)
    if (locale === 'ar') await page.getByRole('button', { name: 'العربية' }).click()
    await page.getByRole('tab', { name: /combine|استعادة/i }).click()
    const panel = page.locator('#combine-panel')
    const fields = panel.locator('textarea')
    const submit = panel.getByRole('button', { name: /^(combine|استعادة)$/i })
    const alert = panel.getByRole('alert')
    const add = panel.getByRole('button', { name: /^(Add share|إضافة حصة)$/ })
    const oneMore = locale === 'en' ? 'Add 1 more share.' : 'أضف حصة أخرى.'
    await expect(submit).toBeDisabled()
    await expect(alert).toHaveCount(0)
    await fields.nth(0).fill('SYNTHETIC-SENSITIVE-INPUT')
    await submit.click()
    await expect(alert).toContainText(locale === 'en' ? 'Check for incomplete shares' : 'تحقّق من اكتمال الحصص')
    await expect(alert).not.toContainText('SYNTHETIC-SENSITIVE-INPUT')
    const thresholdThree = split_secret(new TextEncoder().encode('synthetic missing count'), 3, 3, 'mnemo-words') as string[]
    await fields.nth(0).fill(thresholdThree[0])
    await submit.click()
    await expect(alert).toHaveText(locale === 'en' ? 'Add 2 more shares.' : 'عدد الحصص المتبقية: 2.')
    await fields.nth(1).fill(thresholdThree[1])
    await submit.click()
    await expect(alert).toHaveText(oneMore)
    await expect(add).toHaveAccessibleDescription(oneMore)
    await expect(panel.locator('[aria-invalid="true"]')).toHaveCount(0)
    await fields.nth(1).clear()
    const shares = split_secret(new TextEncoder().encode('synthetic UI recovery'), 2, 3, 'mnemo-words') as string[]
    await fields.nth(0).fill(shares[0])
    await submit.click()
    await expect(alert).toHaveText(oneMore)
    await expect(fields.nth(1)).toHaveAttribute('aria-invalid', 'true')
    await expect(fields.nth(1)).toHaveAccessibleDescription(oneMore)
    for (const width of [1280, 320]) {
      await page.setViewportSize({ width, height: 800 })
      await add.scrollIntoViewIfNeeded()
      const hint = await bounds(alert)
      expect(hint.left).toBeGreaterThanOrEqual(0)
      expect(hint.right).toBeLessThanOrEqual(width)
      expect(hint.top).toBeGreaterThanOrEqual((await bounds(add)).top)
    }
    await page.setViewportSize({ width: 1280, height: 800 })
    await add.click()
    await expect(alert).toHaveCount(0)
    await submit.click()
    await expect(fields.nth(1)).toHaveAttribute('aria-invalid', 'true')
    await expect(fields.nth(2)).toHaveAttribute('aria-invalid', 'false')
    await expectNoA11yViolations(page)
    await page.getByRole('button', { name: locale === 'en' ? 'العربية' : 'English' }).click()
    await expect(alert).toHaveText(locale === 'en' ? 'أضف حصة أخرى.' : 'Add 1 more share.')
    await page.getByRole('button', { name: locale === 'en' ? 'English' : 'العربية' }).click()
    await fields.nth(0).clear()
    await expect(alert).toHaveCount(0)
    await expect(panel.locator('[aria-invalid="true"]')).toHaveCount(0)
    await fields.nth(0).fill(shares[0])
    await fields.nth(1).fill(shares[0])
    await submit.click()
    await expect(alert).toContainText(locale === 'en' ? 'Replace duplicate shares.' : 'استبدل الحصص المكرّرة.')
    const protectedShares = split_secret(new TextEncoder().encode('synthetic protected UI'), 2, 2, 'mnemo-words', 'synthetic correct passphrase') as string[]
    await fields.nth(0).fill(protectedShares[0])
    await fields.nth(1).fill(protectedShares[1])
    await submit.click()
    const passphrase = panel.locator('#recover-passphrase')
    await expect(alert).toContainText(locale === 'en' ? 'Enter the original passphrase' : 'أدخل عبارة المرور الأصلية')
    await expect(passphrase).toHaveAttribute('aria-invalid', 'true')
    await expect(passphrase).toHaveAccessibleDescription(await alert.innerText())
    await passphrase.fill('synthetic wrong passphrase')
    await expect(passphrase).toHaveAttribute('aria-invalid', 'false')
    await expect(alert).toHaveCount(0)
    await submit.click()
    await expect(alert).toContainText(locale === 'en' ? 'Check the passphrase and shares.' : 'تحقّق من عبارة المرور والحصص.')
    await expect(alert).not.toContainText('synthetic wrong passphrase')
    await fields.nth(0).fill(shares[0])
    await fields.nth(1).fill(protectedShares[1])
    await submit.click()
    await expect(alert).toContainText(locale === 'en' ? 'Use shares from the same set.' : 'استخدم حصصًا من المجموعة نفسها.')
    await panel.locator('label').filter({ hasText: /Letters|أحرف/i }).click()
    const unsupported = Buffer.from((split_secret(new TextEncoder().encode('synthetic unsupported UI'), 2, 2, 'base64url') as string[])[0], 'base64url')
    unsupported[5] = 0x80
    await fields.nth(0).fill(unsupported.toString('base64url'))
    await fields.nth(1).fill('')
    await submit.click()
    await expect(alert).toContainText(locale === 'en' ? 'Unsupported settings' : 'إعدادات غير مدعومة')
    const logged = diagnostics.join('\n')
    for (const sensitive of ['SYNTHETIC-SENSITIVE-INPUT', 'synthetic wrong passphrase', ...protectedShares]) {
      expect(logged.includes(sensitive)).toBe(false)
    }
  })
}

test('public WASM rejects unsupported packet and crypto parameters without leaking metadata', () => {
  const shares = split_secret(new TextEncoder().encode('synthetic parameter fixture'), 2, 2, 'base64url', 'synthetic passphrase') as string[]
  const flags = Buffer.from(shares[0], 'base64url')
  flags[5] = 0x80
  expect(failure(() => combine_share_input(flags.toString('base64url'), 'base64url'))).toEqual({ code: 'unsupported_parameters' })
  const crypto = Buffer.from(shares[0], 'base64url')
  // V2: 25-byte header, 16-byte salt, 12-byte nonce, then big-endian memory cost.
  crypto.writeUInt32BE(0xffffffff, 53)
  expect(failure(() => combine_share_input(crypto.toString('base64url'), 'base64url'))).toEqual({ code: 'unsupported_parameters' })
  const version = Buffer.from(shares[0], 'base64url')
  version[4] = 255
  // Unsupported packet versions use the same content-free code as unsupported flags and crypto parameters.
  expect(failure(() => combine_share_input(version.toString('base64url'), 'base64url'))).toEqual({ code: 'unsupported_parameters' })
})

test('public WASM recovery errors redact malformed input and encoding names', () => {
  const sensitive = 'SYNTHETIC-SENSITIVE-INPUT'
  expect(failure(() => combine_share_input(sensitive, 'mnemo-words'))).toEqual({ code: 'invalid_share' })
  expect(failure(() => combine_share_input(sensitive, sensitive))).toEqual({ code: 'unsupported_encoding' })
  expect(failure(() => combine_shares([42], 'auto'))).toEqual({ code: 'invalid_share' })
})
