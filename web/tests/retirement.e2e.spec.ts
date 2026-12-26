import { expect, test } from '@playwright/test'

const desktopRelease = 'https://github.com/connectedloops/safeparts/releases/tag/desktop-v0.1.0-beta.5'
const releaseTitle = 'Safeparts Desktop 0.1.0 Beta 5'
const macZip = 'Safeparts-Desktop-0.1.0-beta.5-macos-arm64.zip'
const interfaces = ['web-ui', 'desktop', 'cli', 'tui']

for (const locale of ['', 'ar/']) {
  const root = `/help/${locale}`
  const desktopTitle = locale ? 'تطبيق Safeparts لويندوز وماك (نسخة تجريبية)' : 'Safeparts Desktop for Windows and Mac (beta)'
  const macTitle = locale ? 'تطبيق Safeparts للماك (نسخة تجريبية)' : 'Safeparts Desktop for Mac (beta)'

  test(`downloads distinguish desktop betas from terminal archives and retired installers: ${root} @smoke`, async ({ page }) => {
    await page.goto(`${root}build-and-run/`)
    const main = page.locator('main')
    const terminalDownloads = locale
      ? 'أرشيفات CLI وTUI على Linux وWindows وmacOS'
      : 'CLI and TUI archives for Linux, Windows, and macOS'
    await expect(main.getByRole('link', { name: terminalDownloads })).toHaveAttribute(
      'href', 'https://github.com/connectedloops/safeparts/releases/latest',
    )
    await expect(main).toContainText('safeparts-<version>-<platform>-<arch>')
    await expect(main.locator('#windows-beta')).toBeVisible()
    const releaseLinks = main.locator(`a[href="${desktopRelease}"]`)
    await expect(releaseLinks).toHaveText([releaseTitle, releaseTitle])
    for (const link of await releaseLinks.all()) await expect(link).toBeVisible()
    for (const file of ['Safeparts-Portable-x64.exe', 'Safeparts-folder-x64.zip']) {
      await expect(main).toContainText(`Get-FileHash -Algorithm SHA256 -LiteralPath .\\${file}`)
    }
    await expect(main).toContainText(locale ? 'غير موقّعة' : 'unsigned')
    await expect(main.locator('#mac-beta')).toHaveText(macTitle)
    await expect(main).toContainText('Third-Party-Licenses.txt')
    await expect(main).toContainText(`shasum -a 256 ${macZip}`)
    await expect(main).toContainText('SHA256SUMS.txt')
    await expect(main).toContainText(locale ? 'توقّف عند عدم التطابق أو غياب السطر' : 'Stop on a mismatch or missing entry')
    await expect(main).toContainText(locale ? 'مثبتات الواجهات الرسومية التاريخية غير مدعومة' : 'Historical GUI installers are unsupported')
    await expect(main.locator('a[href="../desktop/"]')).toBeVisible()
    await expect(main.locator('a[href="../desktop/#retired-apps"]')).toBeVisible()
    await expect(main.locator('a[href$="Safeparts.exe"]')).toHaveCount(0)
    await expect(main).not.toContainText(/tauri:|macos:package|AppImage|\.dmg|\.msi|safeparts_uniffi|xattr/)
  })

  test(`Desktop beta discovery and desktop migration: ${root} @smoke`, async ({ page }) => {
    await page.goto(root)
    for (const slug of interfaces) {
      const link = page.locator(`main a[href="${slug}/"]`)
      await expect(link).toBeVisible()
      expect(await link.evaluate((anchor: HTMLAnchorElement) => new URL(anchor.href).pathname)).toBe(`${root}${slug}/`)
    }
    await page.goto(`${root}getting-started/`)
    await expect(page.locator('main a[href="../desktop/"]')).toBeVisible()
    await page.goto(`${root}web-ui/`)
    await expect(page.locator('meta[name="description"]')).not.toHaveAttribute('content', /desktop|Tauri|سطح المكتب/)
    for (const slug of interfaces) {
      await expect(page.locator(`nav.sidebar a[href="${root}${slug}/"]`)).toBeVisible()
    }
    await expect(page.locator('main')).not.toContainText(/native.*workflow|التطبيقات الأصلية|ملفات أصلي/)
    const response = await page.goto(`${root}desktop/`)
    expect(response?.status()).toBe(200)
    await expect(page.getByRole('heading', { level: 1 })).toHaveText(desktopTitle)
    const main = page.locator('main')
    await expect(main.locator(`a[href="${desktopRelease}"]`)).toHaveText(releaseTitle)
    await expect(main.locator('a[href="../build-and-run/#windows-beta"]')).toBeVisible()
    await expect(main).toContainText('Ctrl+O')
    await expect(main).toContainText('Ctrl+S')
    for (const control of ['Needed to recover', 'Shares to create', 'Protect with passphrase', 'Inputs']) {
      await expect(main.locator('samp').filter({ hasText: control }).first()).toBeVisible()
    }
    await expect(main).toContainText(locale ? 'قبل تغيير الوضع' : 'before switching modes')
    await expect(main.locator('a[href="../build-and-run/#mac-beta"]')).toBeVisible()
    await expect(main).toContainText(locale ? 'Apple silicon فقط' : 'Apple silicon only')
    await expect(main).toContainText('macOS 15.5')
    await expect(main).toContainText(locale ? 'لم توثّق Apple' : /Apple hasn['’]t notarized/)
    const fileLimits = main.locator('p').filter({ hasText: locale ? 'ملفاً غير فارغ' : 'nonempty file' })
    await expect(fileLimits).toContainText(/1 MiB.*16 MiB.*32.*512 KiB/)
    await expect(main).toContainText(locale ? 'احتفظ بالنسخة الأصلية' : 'Keep the original')
    await expect(main.locator('h2 #retired-apps')).toBeVisible()
    for (const app of ['Tauri', 'SwiftUI', 'WinUI']) await expect(main).toContainText(app)
    await expect(main).toContainText(locale ? 'لا يبطل حصص الاسترداد' : 'does not invalidate existing recovery shares')
    await expect(main).toContainText(locale ? 'عبارات مرور' : 'passphrases')
    await expect(main).toContainText('UTF-8')
    for (const encoding of ['base64url', 'mnemo-words']) {
      const token = main.getByText(encoding, { exact: true })
      await expect(token).toHaveClass(/\btoken\b/)
      await expect(token).toHaveAttribute('dir', 'ltr')
    }
    await expect(main).toContainText(locale ? 'البايتات بدقة' : 'exact bytes')
    for (const slug of ['web-ui', 'cli', 'tui', 'troubleshooting']) {
      await expect(main.locator(`a[href="../${slug}/"]`)).toBeVisible()
    }
    await expect(main.locator('a[href="../cli/#passphrase-file-bytes"]')).toBeVisible()
    await expect(main.locator('ol a[href="../it-devops-guide/break-glass/#verify-saved-backup"]')).toBeVisible()
    await expect(main.locator('a[href*="releases/download"], a[href$=".dmg"], a[href$=".msi"]')).toHaveCount(0)
  })
}
