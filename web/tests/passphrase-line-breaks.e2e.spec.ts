import { readFile } from 'node:fs/promises'

import { expect, test, type Locator } from '@playwright/test'

import initWasm, { combine_shares, split_secret } from '../src/wasm_pkg/safeparts_wasm.js'
import { openSplitOptions, waitForWasmReady } from './a11y-utils'

test.describe.configure({ retries: 0 })

const phrase = '  مرحبا e\u0301 🔑  '
const multiline = `${phrase}\r\n`

test.beforeAll(async () => {
  const bytes = await readFile(new URL('../src/wasm_pkg/safeparts_wasm_bg.wasm', import.meta.url))
  await initWasm({ module_or_path: Uint8Array.from(bytes) })
})

test.beforeEach(async ({ page }) => {
  await page.addInitScript(text => {
    Object.defineProperty(navigator, 'clipboard', { value: { readText: async () => text } })
    Object.defineProperty(navigator, 'permissions', { value: { query: async () => ({ state: 'granted' }) } })
  }, multiline)
  await page.goto('/')
  await waitForWasmReady(page)
})

async function paste(field: Locator, text: string) {
  const prevented = await field.evaluate((input, value) => {
    const clipboardData = new DataTransfer()
    clipboardData.setData('text/plain', value)
    return !input.dispatchEvent(new ClipboardEvent('paste', { clipboardData, bubbles: true, cancelable: true }))
  }, text)
  expect(prevented).toBe(true)
}

for (const locale of ['en', 'ar']) {
  test(`${locale}: rejected passphrase pastes block Split and invalidate shares @smoke`, async ({ page }) => {
    if (locale === 'ar') await page.getByRole('button', { name: 'العربية' }).click()
    await openSplitOptions(page)
    const panel = page.locator('#split-panel')
    const submit = panel.getByRole('button', { name: /^(split|قسم)$/i })
    const first = panel.locator('#split-passphrase')
    const confirm = panel.locator('#split-passphrase-confirmation')
    const warning = locale === 'en' ? /line break/i : /فواصل الأسطر/
    const results = panel.getByRole('heading', { name: /^(recovery shares|حصص الاسترداد)$/i })
    await panel.locator('textarea').fill('synthetic split test')
    await submit.click()
    await expect(results).toBeVisible()

    await panel.getByRole('button', { name: /^(paste passphrase|لصق عبارة المرور)$/i }).click()
    await expect(first).toHaveValue('')
    await expect(first).toHaveAttribute('aria-invalid', 'true')
    await expect(first).toHaveAccessibleDescription(warning)
    await expect(panel.getByRole('alert')).toHaveText(warning)
    await expect(results).toHaveCount(0)
    await panel.locator('summary').click()
    await expect(submit).toBeDisabled()
    await page.keyboard.press('Control+Enter')
    await expect(results).toHaveCount(0)
    await openSplitOptions(page)

    await first.fill(phrase)
    await panel.getByRole('button', { name: /^(paste passphrase confirmation|لصق تأكيد عبارة المرور)$/i }).click()
    await expect(confirm).toHaveAccessibleDescription(warning)
    await expect(confirm).toHaveValue('')
    await expect(submit).toBeDisabled()
    await confirm.fill(phrase)
    await submit.click()
    await expect(results).toBeVisible()
    const shares = await panel.locator('div[dir="ltr"].input').allTextContents()
    expect(new TextDecoder().decode(combine_shares(shares, 'mnemo-words', phrase))).toBe('synthetic split test')
    await paste(confirm, '\r')
    await expect(confirm).toHaveAccessibleDescription(warning)
    await expect(results).toHaveCount(0)
    await expect(submit).toBeDisabled()
    await confirm.fill(phrase)
    await expect(submit).toBeEnabled()
    await paste(first, 'a\nb')
    await expect(first).toHaveAccessibleDescription(warning)
    await expect(submit).toBeDisabled()
    await panel.getByRole('button', { name: /^(clear passphrase|مسح عبارة المرور)$/i }).click()
    await expect(submit).toBeEnabled()
  })

  test(`${locale}: Combine preserves pasted line breaks for old shares @smoke`, async ({ page }) => {
    const secret = 'synthetic recovery test'
    const shares = split_secret(new TextEncoder().encode(secret), 2, 2, 'mnemo-words', multiline)
    if (locale === 'ar') await page.getByRole('button', { name: 'العربية' }).click()
    await page.getByRole('tab', { name: /combine|استعادة/i }).click()
    const panel = page.locator('#combine-panel')
    const field = panel.locator('#recover-passphrase')
    const clear = panel.getByRole('button', { name: /^(clear passphrase|مسح عبارة المرور)$/i })
    const submit = panel.getByRole('button', { name: /^(combine|استعادة)$/i })
    const result = panel.locator('div[dir="auto"].input')
    await panel.locator('textarea').first().fill(shares.join('\n\n'))
    await field.fill(phrase)
    await submit.click()
    await expect(panel.getByRole('alert')).toBeVisible()
    await expect(result).toHaveCount(0)
    await clear.click()

    await panel.getByRole('button', { name: /^(paste passphrase|لصق عبارة المرور)$/i }).click()
    await expect(field).toHaveAccessibleDescription(locale === 'en' ? /line break/i : /فواصل الأسطر/)
    await expect(field).not.toBeEditable()
    await expect(field).toHaveAttribute('type', 'password')
    await panel.getByRole('button', { name: /^(show passphrase|إظهار عبارة المرور)$/i }).click()
    await expect(field).toHaveValue(`${phrase}\\r\\n`)
    await panel.getByRole('button', { name: /^(hide passphrase|إخفاء عبارة المرور)$/i }).click()
    await submit.click()
    await expect(result).toHaveText(secret)
    await clear.click()
    await expect(result).toHaveCount(0)
    await expect(field).toBeEditable()
    await field.fill(`${phrase}replace`)
    await field.evaluate((input: HTMLInputElement, start) => input.setSelectionRange(start, input.value.length), phrase.length)
    await paste(field, '\r\n')
    await submit.click()
    await expect(result).toHaveText(secret)
  })
}
