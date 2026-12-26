import fs from 'node:fs'
import path from 'node:path'

import { expect, type Page, test } from '@playwright/test'

import { expectNoA11yViolations } from './a11y-utils'

const DOCS_EXTENSIONS = ['.md', '.mdx']

type DocsRouteSets = {
  english: string[]
  arabic: string[]
  englishSlugs: string[]
  arabicSlugs: string[]
}

function listDocsSlugs(dir: string): string[] {
  const out: string[] = []

  const walk = (currentDir: string, prefix: string) => {
    for (const entry of fs.readdirSync(currentDir, { withFileTypes: true })) {
      if (entry.name.startsWith('.') || entry.name.startsWith('_')) continue

      const fullPath = path.join(currentDir, entry.name)
      if (entry.isDirectory()) {
        walk(fullPath, prefix ? `${prefix}/${entry.name}` : entry.name)
        continue
      }

      const extension = DOCS_EXTENSIONS.find((ext) => entry.name.endsWith(ext))
      if (!entry.isFile() || !extension) continue

      const name = entry.name.slice(0, -extension.length)
      const slug = prefix ? `${prefix}/${name}` : name
      out.push(slug)
    }
  }

  walk(dir, '')
  return out.sort()
}

function getDocsRouteSets(): DocsRouteSets {
  // Tests run from `web/` in CI.
  const docsRoot = path.resolve(process.cwd(), 'help/src/content/docs')
  const arRoot = path.join(docsRoot, 'ar')

  const englishSlugs = listDocsSlugs(docsRoot).filter((slug) => !slug.startsWith('ar/'))
  const arabicSlugs = listDocsSlugs(arRoot)

  const toRoute = (base: string, slug: string) => {
    return `${base}/${slug}/`.replace(/\/index\/$/, '/')
  }

  const english = englishSlugs.map((slug) => toRoute('/help', slug))
  const arabic = arabicSlugs.map((slug) => toRoute('/help/ar', slug))

  return { english, arabic, englishSlugs, arabicSlugs }
}

const routes = getDocsRouteSets()

async function gotoDocs(page: Page, route: string) {
  const response = await page.goto(route)
  expect(response?.status(), `GET ${route}`).toBe(200)
}

test.describe('Docs Site Accessibility @full', () => {
  test('Docs routes are in sync (EN/AR)', async () => {
    // We keep the docs bilingual; Arabic must mirror English route set.
    expect(routes.arabicSlugs).toEqual(routes.englishSlugs)
  })

  for (const route of routes.english) {
    test(`No accessibility violations (EN): ${route}`, async ({ page }) => {
      await gotoDocs(page, route)
      await page.waitForLoadState('networkidle')
      await expectNoA11yViolations(page)
    })
  }

  for (const route of routes.arabic) {
    test(`No accessibility violations (AR): ${route}`, async ({ page }) => {
      await gotoDocs(page, route)
      await page.waitForLoadState('networkidle')
      await expectNoA11yViolations(page)
    })
  }

  test('Arabic inline API and shortcut expressions retain LTR isolation', async ({ page }) => {
    await gotoDocs(page, '/help/ar/developer-guide/library-api/')
    const signature = page.locator('main code').filter({ hasText: /^split_secret\(secret, k, n, passphrase\)$/ })
    await expect(signature).toHaveCount(1)
    await expect(signature).toHaveCSS('direction', 'ltr')
    await expect(signature).toHaveCSS('unicode-bidi', 'isolate')
    await gotoDocs(page, '/help/ar/tui/')
    const shortcut = page.locator('main table span[dir="ltr"]').filter({ hasText: /^Ctrl\+L$/ })
    await expect(shortcut).toHaveCount(1)
    await expect(shortcut).toHaveCSS('direction', 'ltr')
    await gotoDocs(page, '/help/ar/technical-design/')
    await expect(page.locator('main span[dir="ltr"]').filter({ hasText: /^k - 1$/ })).toBeVisible()
  })

  test('Arabic search controls fit at 320px', async ({ page }) => {
    test.skip(!process.env.PLAYWRIGHT_BASE_URL, 'Pagefind is only available in the built help site')
    await page.setViewportSize({ width: 320, height: 640 })
    await gotoDocs(page, '/help/ar/')
    await page.getByRole('button', { name: 'ابحث' }).click()
    const dialog = page.getByRole('dialog', { name: 'ابحث' })
    await dialog.getByPlaceholder('ابحث').fill('استرداد')
    await expect(dialog.locator('.pagefind-ui__search-clear')).toBeVisible()

    const bounds = await dialog.evaluate(async (root) => {
      await document.fonts.ready
      const form = root.querySelector('.pagefind-ui__form')!
      const icon = getComputedStyle(form, '::before')
      const input = form.querySelector('input')!
      const padding = getComputedStyle(input)
      const { left, right } = input.getBoundingClientRect()
      const clear = form.querySelector('.pagefind-ui__search-clear')!.getBoundingClientRect()
      const cancel = root.querySelector('[data-close-modal]')!.getBoundingClientRect()
      const iconRight = form.getBoundingClientRect().right - parseFloat(icon.right)
      return {
        iconInset: right - iconRight,
        iconWidth: parseFloat(icon.width),
        rightPadding: parseFloat(padding.paddingRight),
        clearInset: clear.left - left,
        clearWidth: clear.width,
        leftPadding: parseFloat(padding.paddingLeft),
        cancelGap: left - cancel.right,
      }
    })
    expect(bounds.iconInset).toBeGreaterThanOrEqual(0)
    expect(bounds.iconInset + bounds.iconWidth).toBeLessThanOrEqual(bounds.rightPadding)
    expect(bounds.clearInset).toBeGreaterThanOrEqual(0)
    expect(bounds.clearInset + bounds.clearWidth).toBeLessThanOrEqual(bounds.leftPadding)
    expect(bounds.cancelGap).toBeGreaterThanOrEqual(0)
  })

  test('Docs are dark-only (no light theme toggle)', async ({ page }) => {
    await gotoDocs(page, '/help/')
    
    // Wait for page to fully load
    await page.waitForLoadState('networkidle')
    
    // There should be no theme toggle button
    const themeToggle = page.locator('starlight-theme-select, [aria-label*="theme" i], [aria-label*="مظهر" i]')
    await expect(themeToggle).toHaveCount(0)
    
    // Verify dark theme is enforced via localStorage
    const starlightTheme = await page.evaluate(() => localStorage.getItem('starlight-theme'))
    expect(starlightTheme).toBe('dark')
    
    // Verify the page has dark theme styling applied
    const htmlDataTheme = await page.locator('html').getAttribute('data-theme')
    expect(htmlDataTheme).toBe('dark')
  })

  for (const locale of ['', 'ar/']) {
    test(`Full help title fits at 320px: ${locale || 'en'}`, async ({ page }) => {
      await page.setViewportSize({ width: 320, height: 640 })
      await gotoDocs(page, `/help/${locale}`)
      // Reserve the space a non-overlay scrollbar takes in a desktop browser.
      await page.addStyleTag({ content: 'html { scrollbar-gutter: stable }' })
      const title = page.locator('header .site-title span')
      await expect(title).toBeVisible()
      await expect(title).toHaveText(locale ? 'مساعدة Safeparts' : 'Safeparts Help')
      const { scrollWidth, clientWidth } = await title.evaluate(async (element) => {
        await document.fonts.ready
        return { scrollWidth: element.scrollWidth, clientWidth: element.clientWidth }
      })
      expect(scrollWidth).toBeLessThanOrEqual(clientWidth)
    })

    const notice = locale ? 'علامة تبويب جديدة' : 'new tab'
    for (const slug of ['', 'getting-started/', 'recover/', 'web-ui/', 'technical-design/']) {
      test(`Predictable localized links: ${locale}${slug || 'index'}`, async ({ page }) => {
        await gotoDocs(page, `/help/${locale}${slug}`)
        const appLinks = page.locator('a[href="/"][target="_blank"]')
        expect(await appLinks.count()).toBeGreaterThan(0)
        for (const link of await appLinks.all()) {
          await expect(link).toContainText(notice)
          // Starlight also renders a hidden mobile copy of the social links.
          if (await link.isVisible()) {
            await expect(link).toHaveAccessibleName(new RegExp(notice))
          }
          await expect(link).toHaveAttribute('rel', /noopener/)
          await expect(link).toHaveAttribute('rel', /noreferrer/)
        }
        await expect(page.locator('a[target="_blank"]:not([href="/"])')).toHaveCount(0)
        const references = page.locator('a[href^="https://"]')
        expect(await references.count()).toBeGreaterThan(0)
        for (const link of await references.all()) {
          await expect(link).not.toHaveAttribute('target', '_blank')
        }
        const headerApp = page.locator('header a.app-link')
        await expect(headerApp).toHaveAccessibleName(
          locale ? 'افتح التطبيق (علامة تبويب جديدة)' : 'Open app (new tab)',
        )
      })
    }

    test(`App link preserves help with no opener: ${locale || 'en'}`, async ({ page, context }) => {
      await gotoDocs(page, `/help/${locale}web-ui/`)
      const helpUrl = page.url()
      const opened = context.waitForEvent('page')
      await page.locator('header a.app-link').click()
      const app = await opened
      await app.waitForLoadState('domcontentloaded')
      expect(new URL(app.url()).pathname).toBe('/')
      expect(await app.evaluate(() => window.opener === null)).toBe(true)
      await expect(page).toHaveURL(helpUrl)
      await app.close()
    })
  }
})
