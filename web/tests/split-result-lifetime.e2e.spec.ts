import { expect, test, type Browser, type Page } from '@playwright/test'

import { expectNoA11yViolations, openSplitOptions, waitForWasmReady } from './a11y-utils'

const splitPanel = (page: Page) => page.locator('#split-panel')
const recoverySharesHeading = (page: Page) =>
  splitPanel(page).getByRole('heading', { name: /^(recovery shares|حصص الاسترداد)$/i })

async function generateRecoveryShares(page: Page, secret = 'synthetic-split-lifetime-secret') {
  await splitPanel(page).locator('textarea').fill(secret)
  await splitPanel(page).getByRole('button', { name: /^(split|قسم)$/i }).click()
  await expect(recoverySharesHeading(page)).toBeVisible()
}

async function expectRecoverySharesInvalidated(page: Page) {
  await expect(recoverySharesHeading(page)).toHaveCount(0)
  await expect(
    splitPanel(page).getByRole('button', {
      name: /^(copy recovery share|نسخ حصة الاسترداد) \d+$/i,
    }),
  ).toHaveCount(0)
  await expect(splitPanel(page).getByRole('status')).toHaveCount(0)
}

async function openCoarsePointerPage(browser: Browser): Promise<{ page: Page; close: () => Promise<void> }> {
  const context = await browser.newContext({
    hasTouch: true,
    viewport: { width: 390, height: 844 },
  })
  const page = await context.newPage()
  await page.goto('/')
  await waitForWasmReady(page)
  await openSplitOptions(page)
  return { page, close: () => context.close() }
}

test.describe('Split result lifetime @smoke', () => {
  test.beforeEach(async ({ page }) => {
    await page.goto('/')
    await waitForWasmReady(page)
    await openSplitOptions(page)
  })

  test('changing each Split input invalidates generated Recovery shares', async ({ page }) => {
    const cases: Array<{ name: string; change: () => Promise<void> }> = [
      {
        name: 'Secret',
        change: () => splitPanel(page).locator('textarea').fill('changed-synthetic-secret'),
      },
      {
        name: 'Threshold',
        change: () => splitPanel(page).locator('#split-k').fill('3'),
      },
      {
        name: 'Share count',
        change: () => splitPanel(page).locator('#split-n').fill('4'),
      },
      {
        name: 'Share encoding',
        change: () => splitPanel(page).locator('label').filter({ hasText: 'Letters' }).click(),
      },
      {
        name: 'Passphrase protection',
        change: () => splitPanel(page).locator('#split-passphrase').fill('synthetic-passphrase'),
      },
    ]

    for (const dependency of cases) {
      await test.step(dependency.name, async () => {
        await generateRecoveryShares(page)
        await dependency.change()
        await expectRecoverySharesInvalidated(page)
      })
    }
  })

  test('clear and clipboard paste paths invalidate generated Recovery shares', async ({ page, context }) => {
    await context.grantPermissions(['clipboard-read', 'clipboard-write'])
    await page.reload()
    await waitForWasmReady(page)
    await openSplitOptions(page)

    await generateRecoveryShares(page)
    await splitPanel(page).getByRole('button', { name: /clear secret/i }).click()
    await expectRecoverySharesInvalidated(page)

    await generateRecoveryShares(page, 'synthetic-secret-for-paste-path')
    await page.evaluate(() => navigator.clipboard.writeText('synthetic-pasted-passphrase'))
    await splitPanel(page).getByRole('button', { name: /paste passphrase/i }).click()
    await expectRecoverySharesInvalidated(page)
  })

  test('invalidated Recovery shares are unavailable to the global copy shortcut', async ({ page, context }) => {
    await context.grantPermissions(['clipboard-read', 'clipboard-write'])
    const modifier = process.platform === 'darwin' ? 'Meta' : 'Control'

    await generateRecoveryShares(page)
    await splitPanel(page).locator('textarea').fill('changed-before-copy')
    await page.evaluate(() => navigator.clipboard.writeText('clipboard-sentinel'))
    await page.keyboard.press(`${modifier}+Shift+C`)

    await expect.poll(() => page.evaluate(() => navigator.clipboard.readText())).toBe('clipboard-sentinel')
  })

  test('announces only the number of generated Recovery shares in English and Arabic', async ({ page }) => {
    const secret = 'synthetic-live-region-secret'
    await generateRecoveryShares(page, secret)

    const englishStatus = splitPanel(page).getByRole('status')
    await expect(englishStatus).toHaveText('3 Recovery shares ready.')
    await expect(englishStatus).not.toContainText(secret)
    const firstShare = await splitPanel(page).locator('div[dir="ltr"].input').first().textContent()
    expect(firstShare).toBeTruthy()
    await expect(englishStatus).not.toContainText(firstShare ?? 'unexpected-empty-share')

    await page.getByRole('button', { name: 'العربية' }).click()
    await splitPanel(page).locator('#split-n').fill('4')
    await generateRecoveryShares(page, 'synthetic-arabic-status-secret')
    await expect(splitPanel(page).getByRole('status')).toHaveText('4 حصص استرداد جاهزة.')
  })
})

test.describe('Split pending work @smoke', () => {
  test('an input changed during WASM initialization rejects the late result', async ({ page }) => {
    await page.addInitScript(() => {
      Object.defineProperty(window, 'requestIdleCallback', {
        configurable: true,
        value: () => 1,
      })
    })

    let releaseWasm: (() => void) | undefined
    let markWasmStarted: (() => void) | undefined
    const wasmStarted = new Promise<void>((resolve) => {
      markWasmStarted = resolve
    })
    const wasmGate = new Promise<void>((resolve) => {
      releaseWasm = resolve
    })

    await page.route('**/*.wasm', async (route) => {
      markWasmStarted?.()
      await wasmGate
      await route.continue()
    })

    await page.goto('/')
    await waitForWasmReady(page)
    await openSplitOptions(page)
    await splitPanel(page).locator('textarea').fill('synthetic-pending-secret')
    await splitPanel(page).getByRole('button', { name: /^(split|قسم)$/i }).click()
    await wasmStarted

    await splitPanel(page).locator('textarea').fill('changed-while-wasm-pending')
    const wasmResponse = page.waitForResponse((response) => response.url().endsWith('.wasm'))
    releaseWasm?.()
    await wasmResponse
    await page.waitForTimeout(300)

    await expectRecoverySharesInvalidated(page)
    await expect(splitPanel(page).getByRole('button', { name: /^(split|قسم)$/i })).toBeEnabled()
  })
})

test.describe('Split coarse-pointer controls @smoke', () => {
  test('a numeric stepper change invalidates generated Recovery shares', async ({ browser }) => {
    const coarsePointer = await openCoarsePointerPage(browser)
    try {
      await generateRecoveryShares(coarsePointer.page)
      const increaseButtons = splitPanel(coarsePointer.page).getByRole('button', { name: /increase/i })
      await expect(increaseButtons).toHaveCount(2)
      await increaseButtons.first().click()
      await expectRecoverySharesInvalidated(coarsePointer.page)
    } finally {
      await coarsePointer.close()
    }
  })
})

for (const language of ['en', 'ar']) {
  test(`Split uses concise labels and preserves settings and output across Advanced toggles (${language}) @smoke`, async ({ page }) => {
    await page.goto('/')
    await waitForWasmReady(page)
    if (language === 'ar') await page.getByRole('button', { name: 'العربية' }).click()
    const secret = splitPanel(page).getByRole('textbox', { name: language === 'en' ? 'Secret' : 'السر', exact: true })
    await expect(secret).toHaveAttribute('placeholder', language === 'en' ? 'Password, seed phrase, JSON…' : 'كلمة مرور، عبارة استرداد، JSON…')
    await expect(secret).toHaveAccessibleDescription('')
    const disclosures = splitPanel(page).locator('details')
    await expect(disclosures).toHaveCount(1)
    for (const disclosure of await disclosures.all()) await expect(disclosure).not.toHaveAttribute('open')
    await expect(splitPanel(page).locator('#split-k')).toBeVisible()
    await expect(splitPanel(page).locator('#split-n')).toBeVisible()
    const format = disclosures.getByRole('radiogroup', { name: language === 'en' ? 'Share format' : 'صيغة الحصة', exact: true })
    const letters = format.getByRole('radio', { name: language === 'en' ? 'Letters' : 'أحرف', exact: true })
    await expect(format).not.toBeVisible()
    await expect(splitPanel(page).locator('#split-passphrase')).not.toBeVisible()
    await expect(page.getByTestId('split-settings')).toHaveCount(0)
    await expect(disclosures.locator('summary')).toHaveText(language === 'en' ? 'Advanced' : 'متقدم')
    for (const [input, value] of [['#split-k', '3'], ['#split-n', '4']]) {
      await generateRecoveryShares(page)
      await splitPanel(page).locator(input).fill(value)
      await expectRecoverySharesInvalidated(page)
      await expect(disclosures).not.toHaveAttribute('open')
    }
    await splitPanel(page).locator('#split-k').fill('2')
    await splitPanel(page).locator('#split-n').fill('3')
    const advanced = page.getByTestId('split-advanced-options').locator('summary')
    await advanced.focus()
    await page.keyboard.press('Enter')
    await expect(disclosures).toHaveAttribute('open', '')
    await expect(letters).toBeVisible()
    await expect(splitPanel(page).locator('#split-k')).toHaveValue('2')
    await expect(splitPanel(page).locator('#split-n')).toHaveValue('3')
    const passphrase = disclosures.getByLabel(language === 'en' ? 'Passphrase (optional)' : 'عبارة مرور (اختياري)', { exact: true })
    await expect(passphrase).toBeVisible()
    await expect(passphrase).toHaveAccessibleDescription('')
    await expect(splitPanel(page).getByRole('paragraph')).toHaveCount(0)
    await expect(format.getByRole('radio', { name: language === 'en' ? 'Words' : 'كلمات', exact: true })).toBeChecked()
    const noticeText = language === 'en' ? 'Can’t be reset' : 'لا يمكن إعادة تعيينها'
    const notice = disclosures.getByText(noticeText, { exact: true })
    await expect(notice).not.toBeVisible()
    await page.keyboard.press('Space')
    await expect(disclosures).not.toHaveAttribute('open')
    await advanced.click()
    await splitPanel(page).locator('#split-n').fill('4')
    await splitPanel(page).locator('#split-k').fill('3')
    await letters.check()
    await passphrase.fill('synthetic-disclosure-passphrase')
    await expect(notice).toBeVisible()
    const confirmation = splitPanel(page).locator('#split-passphrase-confirmation')
    const mismatch = splitPanel(page).locator('#split-passphrase-mismatch')
    const mismatchText = language === 'en' ? 'Doesn’t match.' : 'غير متطابقة.'
    await expect(mismatch).toHaveCount(0)
    await expect(confirmation).toHaveAccessibleDescription(noticeText)
    await expect(confirmation).toHaveAttribute('aria-invalid', 'false')
    await expect(splitPanel(page).getByRole('button', { name: /^(split|قسم)$/i })).toBeDisabled()
    await confirmation.pressSequentially('synthetic-')
    await expect(mismatch).toHaveCount(0)
    await expect(confirmation).toHaveAttribute('aria-invalid', 'false')
    await confirmation.fill('different')
    await expect(mismatch).toHaveCount(0)
    await confirmation.blur()
    await expect(mismatch).toHaveCount(1)
    await expect(mismatch).toHaveText(mismatchText)
    await expect(mismatch).toHaveAttribute('role', 'alert')
    await expect(confirmation).toHaveAccessibleDescription(`${mismatchText} ${noticeText}`)
    await expect(confirmation).toHaveAttribute('aria-invalid', 'true')
    await page.setViewportSize({ width: 320, height: 800 })
    await expectNoA11yViolations(page)
    expect(await mismatch.evaluate((alert) => {
      const input = document.getElementById('split-passphrase-confirmation')
      if (!input) throw new Error('Missing confirmation input')
      return alert.parentElement === input.parentElement?.parentElement &&
        alert.previousElementSibling === input.parentElement &&
        alert.getBoundingClientRect().top >= input.getBoundingClientRect().bottom
    })).toBe(true)
    await advanced.click()
    await expect(mismatch).not.toBeVisible()
    await expect(splitPanel(page).getByRole('button', { name: /^(split|قسم)$/i })).toBeDisabled()
    await advanced.click()
    await expect(confirmation).toHaveValue('different')
    await expect(mismatch).toBeVisible()
    await confirmation.clear()
    await expect(mismatch).toHaveCount(0)
    await confirmation.fill('synthetic-disclosure-passphrase')
    await expect(splitPanel(page).getByRole('button', { name: /^(split|قسم)$/i })).toBeEnabled()
    await expect(confirmation).toHaveAccessibleDescription(noticeText)
    await advanced.click()
    await generateRecoveryShares(page)
    const output = splitPanel(page).locator('div[dir="ltr"].input')
    const before = await output.allTextContents()
    expect(before).toHaveLength(4)
    for (const disclosure of await disclosures.all()) {
      await disclosure.locator('summary').click()
      await disclosure.locator('summary').click()
    }
    expect(await output.allTextContents()).toEqual(before)
    await page.evaluate(() => {
      Object.defineProperty(navigator, 'clipboard', {
        configurable: true,
        value: { writeText: async (text: string) => {
          Object.defineProperty(window, '__disclosureCopy', { configurable: true, value: text })
        } },
      })
    })
    await splitPanel(page).getByRole('button', { name: /^(Copy Recovery share|نسخ حصة الاسترداد) 1$/ }).click()
    expect(await page.evaluate(() => (window as Window & { __disclosureCopy?: string }).__disclosureCopy)).toBe(before[0])
    await advanced.click()
    await expect(splitPanel(page).locator('#split-passphrase')).toHaveValue('synthetic-disclosure-passphrase')
    await expect(splitPanel(page).locator('#split-passphrase-confirmation')).toHaveValue('synthetic-disclosure-passphrase')
    await advanced.click()
    await splitPanel(page).locator('textarea').fill('synthetic-changed-after-disclosures')
    await expectRecoverySharesInvalidated(page)
  })
}
