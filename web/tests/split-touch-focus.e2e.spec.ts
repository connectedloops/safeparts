import { readFile } from 'node:fs/promises'

import { expect, test, type Page } from '@playwright/test'

import initWasm, { inspect_share } from '../src/wasm_pkg/safeparts_wasm.js'
import { openSplitOptions, waitForWasmReady } from './a11y-utils'

test.describe.configure({ retries: 0 })

// Wait past the focus handler's deferred work, not just the focus dispatch.
async function nextFrames(page: Page) {
  await page.evaluate(() => new Promise<void>((resolve) => {
    requestAnimationFrame(() => requestAnimationFrame(() => resolve()))
  }))
}

for (const pointer of ['fine', 'coarse']) {
  test.describe(`Split counts with a ${pointer} pointer @smoke`, () => {
    test.use({ hasTouch: pointer === 'coarse' })

    test('typing 20 one digit at a time preserves the 3-of-5 threshold in every share', async ({ page }) => {
      const bytes = await readFile(new URL('../src/wasm_pkg/safeparts_wasm_bg.wasm', import.meta.url))
      await initWasm({ module_or_path: Uint8Array.from(bytes) })
      await page.goto('/')
      await waitForWasmReady(page)
      expect(await page.evaluate(pointer => matchMedia(`(pointer: ${pointer})`).matches, pointer)).toBe(true)
      const panel = page.locator('#split-panel')
      const threshold = panel.locator('#split-k')
      const count = panel.locator('#split-n')
      const split = panel.getByRole('button', { name: 'Split', exact: true })
      const shares = panel.locator('div[dir="ltr"].input')
      await panel.locator('textarea').fill('synthetic-count-edit')
      await count.fill('5')
      await threshold.fill('3')
      await split.click()
      await expect(shares).toHaveCount(5)

      await count.focus()
      await nextFrames(page)
      if (pointer === 'fine') await count.selectText()
      await page.keyboard.press('2')
      await expect(count).toHaveValue('2')
      await expect(threshold).toHaveValue('3')
      await expect(split).toBeDisabled()
      await expect(panel.getByRole('alert')).toHaveText('Total shares must be at least the minimum needed to recover.')
      await expect(shares).toHaveCount(0)
      await page.keyboard.press('Control+Enter')
      await expect(shares).toHaveCount(0)

      await page.keyboard.press('0')
      await expect(count).toHaveValue('20')
      await expect(threshold).toHaveValue('3')
      await expect(panel.getByRole('alert')).toHaveCount(0)
      await page.keyboard.press('Control+Enter')
      await expect(shares).toHaveCount(20)
      for (const share of await shares.allTextContents()) {
        expect(inspect_share(share, 'auto')).toMatchObject({ k: 3, n: 20 })
      }
    })
  })
}

test.describe('Split touch focus @smoke', () => {
  test.use({ hasTouch: true, viewport: { width: 390, height: 844 } })

  test('leaving a numeric field before the next frame does not steal focus back', async ({ page }) => {
    const errors: string[] = []
    page.on('pageerror', (error) => errors.push(error.message))
    await page.goto('/')
    await waitForWasmReady(page)
    await openSplitOptions(page)

    for (const id of ['split-k', 'split-n']) {
      // Both focus events happen in one browser task, before any animation frame can run.
      await page.evaluate((id) => {
        document.getElementById(id)?.focus()
        document.querySelector<HTMLTextAreaElement>('#split-panel textarea')?.focus()
      }, id)
      await nextFrames(page)
      await expect(page.locator('#split-panel textarea')).toBeFocused()
      expect(errors).toEqual([])
    }
  })

  for (const language of ['en', 'ar']) {
    test(`both numeric fields select their current value for replacement without page errors (${language})`, async ({ page }) => {
      const errors: string[] = []
      page.on('pageerror', (error) => errors.push(error.message))
      await page.goto('/')
      await waitForWasmReady(page)
      await openSplitOptions(page)
      expect(await page.evaluate(() => matchMedia('(pointer: coarse)').matches)).toBe(true)

      if (language === 'ar') await page.getByRole('button', { name: 'العربية' }).click()
      await expect(page.locator('html')).toHaveAttribute('dir', language === 'ar' ? 'rtl' : 'ltr')

      const fields = language === 'ar'
        ? [['إجمالي الحصص (n)', '4'], ['الحد الأدنى للاستعادة (k)', '3']]
        : [['Total shares to create (n)', '4'], ['Minimum shares to recover (k)', '3']]
      for (const [name, replacement] of fields) {
        const field = page.getByRole('spinbutton', { name, exact: true })
        // Focus without clicking: click selection must not mask broken deferred focus selection.
        await field.focus()
        await nextFrames(page)
        expect(errors).toEqual([])
        // Number inputs do not expose selectionStart/End; typing proves the whole value was selected.
        await page.keyboard.insertText(replacement)
        await expect(field).toHaveValue(replacement)
      }
      expect(errors).toEqual([])
      expect(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth)).toBe(true)
    })
  }

  test('unmounting before the frame leaves a replacement form alone', async ({ page }) => {
    const errors: string[] = []
    page.on('pageerror', (error) => errors.push(error.message))
    await page.goto('/')
    await waitForWasmReady(page)
    await openSplitOptions(page)
    // Freeze the browser clock so tab navigation and remount finish before focus work runs.
    await page.clock.install({ time: '2025-01-01T00:00:00Z' })
    await page.clock.pauseAt('2025-01-01T00:01:00Z')

    for (const id of ['split-k', 'split-n']) {
      const original = await page.locator(`#${id}`).elementHandle()
      expect(original).not.toBeNull()
      await page.locator(`#${id}`).focus()
      await page.locator('#combine-tab').dispatchEvent('click')
      await expect(page.locator('#split-panel')).toHaveCount(0)
      expect(await original!.evaluate((input) => input.isConnected)).toBe(false)
      await page.locator('#split-tab').dispatchEvent('click')
      const secret = page.locator('#split-panel textarea')
      await secret.focus()
      await page.clock.runFor(50)
      await expect(secret).toBeFocused()
      await page.keyboard.insertText('synthetic-replacement-form')
      await expect(secret).toHaveValue('synthetic-replacement-form')
      expect(errors).toEqual([])
      await original!.dispose()
    }
  })

  test('replacement and steppers preserve bounds and invalidate Recovery shares', async ({ page }) => {
    const errors: string[] = []
    page.on('pageerror', (error) => errors.push(error.message))
    await page.goto('/')
    await waitForWasmReady(page)
    await openSplitOptions(page)
    const panel = page.locator('#split-panel')
    const threshold = panel.getByRole('spinbutton', { name: 'Minimum shares to recover (k)', exact: true })
    const count = panel.getByRole('spinbutton', { name: 'Total shares to create (n)', exact: true })
    const decrease = panel.getByRole('button', { name: 'Decrease', exact: true })
    const increase = panel.getByRole('button', { name: 'Increase', exact: true })
    const shares = panel.getByRole('heading', { name: 'Recovery shares', exact: true })

    async function replace(field: typeof count, value: string) {
      await panel.locator('textarea').focus()
      await field.focus()
      await nextFrames(page)
      await page.keyboard.insertText(value)
    }
    async function generate() {
      await panel.locator('textarea').fill('synthetic-touch-focus-secret')
      await panel.getByRole('button', { name: 'Split', exact: true }).click()
      await expect(shares).toBeVisible()
    }
    async function expectInvalidated() {
      await expect(shares).toHaveCount(0)
      await expect(panel.getByRole('button', { name: /^Copy Recovery share /i })).toHaveCount(0)
      await expect(panel.getByRole('status')).toHaveCount(0)
    }

    await expect(decrease.first()).toBeDisabled()
    await generate()
    await replace(threshold, '3')
    await expect(threshold).toHaveValue('3')
    await expect(increase.first()).toBeDisabled()
    await expectInvalidated()
    await generate()
    await replace(count, '4')
    await expect(count).toHaveValue('4')
    await expectInvalidated()

    for (const button of [increase.first(), decrease.first(), increase.last(), decrease.last()]) {
      await generate()
      await button.click()
      await expectInvalidated()
    }
    await expect(threshold).toHaveValue('3')
    await expect(count).toHaveValue('4')

    for (const total of ['5', '20', '255']) {
      await replace(count, total)
      await expect(count).toHaveValue(total)
      await expect(threshold).toHaveValue('3')
    }
    await expect(increase.last()).toBeDisabled()
    await replace(threshold, '255')
    await expect(increase.first()).toBeDisabled()
    await decrease.last().click()
    await expect(count).toHaveValue('254')
    await expect(threshold).toHaveValue('255')
    await expect(panel.getByRole('button', { name: 'Split', exact: true })).toBeDisabled()
    await increase.last().click()
    await expect(panel.getByRole('button', { name: 'Split', exact: true })).toBeEnabled()
    await replace(count, '2')
    await expect(threshold).toHaveValue('255')
    await expect(decrease.last()).toBeDisabled()
    await replace(threshold, '2')
    await expect(decrease.first()).toBeDisabled()
    expect(errors).toEqual([])
  })
})

test('invalid count edits block Split until corrected, including in Arabic @smoke', async ({ page }) => {
  await page.goto('/')
  await waitForWasmReady(page)
  const panel = page.locator('#split-panel')
  const threshold = panel.locator('#split-k')
  const count = panel.locator('#split-n')
  const split = panel.getByRole('button', { name: /^(Split|قسم)$/ })
  const error = panel.getByRole('alert')
  await panel.locator('textarea').fill('synthetic-count-edit')
  await count.fill('5')
  await threshold.fill('3')
  await split.click()
  await expect(panel.getByRole('status')).toHaveText('5 Recovery shares ready.')

  for (const value of ['', '1', '256', '3.5']) {
    await count.fill(value)
    await expect(count).toHaveValue(value)
    await expect(threshold).toHaveValue('3')
    await expect(count).toHaveAttribute('aria-invalid', 'true')
    await expect(error).toHaveText('Enter whole numbers from 2 to 255 for both counts.')
    await expect(split).toBeDisabled()
    await page.keyboard.press('Meta+Enter')
    await expect(panel.getByRole('status')).toHaveCount(0)
  }
  await page.getByRole('button', { name: 'العربية' }).click()
  await expect(error).toHaveText('أدخل عددًا صحيحًا من 2 إلى 255 في كل حقل.')
  await count.fill('2')
  await expect(error).toHaveText('يجب ألا يقل إجمالي الحصص عن الحد الأدنى للاستعادة.')
  await expect(threshold).toHaveValue('3')
  await expect(split).toBeDisabled()
  await count.fill('20')
  await expect(threshold).toHaveValue('3')
  await expect(split).toBeEnabled()
  await expect(error).toHaveCount(0)
  await expect(panel.getByRole('status')).toHaveCount(0)
  await split.click()
  await expect(panel.getByRole('status')).toHaveText('20 حصص استرداد جاهزة.')
  await threshold.fill('2.5')
  await expect(panel.getByRole('status')).toHaveCount(0)
  await expect(split).toBeDisabled()
  await expect(threshold).toHaveAttribute('aria-invalid', 'true')
  await threshold.fill('3')
  await count.fill('3')
  await count.press('ArrowDown')
  await expect(count).toHaveValue('2')
  await expect(threshold).toHaveValue('3')
  await expect(split).toBeDisabled()
  await count.press('ArrowUp')
  await expect(split).toBeEnabled()
})

test('fine-pointer focus keeps native caret behavior @smoke', async ({ page }) => {
  const errors: string[] = []
  page.on('pageerror', (error) => errors.push(error.message))
  await page.goto('/')
  await waitForWasmReady(page)
  await openSplitOptions(page)
  expect(await page.evaluate(() => matchMedia('(pointer: fine)').matches)).toBe(true)
  await expect(page.getByRole('button', { name: 'Increase', exact: true })).toHaveCount(0)
  for (const [id, initial, expected] of [['split-n', '3', '34'], ['split-k', '2', '24']]) {
    const field = page.locator(`#${id}`)
    await expect(field).toHaveValue(initial)
    await field.focus()
    await field.press('End')
    await page.locator('#split-panel textarea').focus()
    await field.focus()
    await nextFrames(page)
    await page.keyboard.insertText('4')
    await expect(field).toHaveValue(expected)
  }
  expect(errors).toEqual([])
})
