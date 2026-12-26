import { useEffect, useState } from 'react'

import type { Lang, Strings } from '../i18n'

type Keytip = {
  id: string
  text: string
  rect: DOMRect
}

function isVisibleRect(rect: DOMRect): boolean {
  return rect.width > 0 && rect.height > 0
}

function collectKeytips(): Keytip[] {
  const nodes = Array.from(document.querySelectorAll<HTMLElement>('[data-keytip]'))

  return nodes
    .map((el, index) => {
      const text = el.dataset.keytip?.trim() ?? ''
      if (!text) return null

      const rect = el.getBoundingClientRect()
      if (!isVisibleRect(rect)) return null

      // Prefer stable ids if present.
      const id = el.id ? `id:${el.id}` : `idx:${index}`
      return { id, text, rect }
    })
    .filter((v): v is Keytip => Boolean(v))
}

type KeytipsOverlayProps = {
  active: boolean
  lang: Lang
  strings: Strings
}

function Keycap({ label }: { label: string }) {
  return (
    <span dir="ltr" className="keycap">
      {label}
    </span>
  )
}

export function KeytipsOverlay({ active, lang, strings }: KeytipsOverlayProps) {
  const [tips, setTips] = useState<Keytip[]>([])

  useEffect(() => {
    if (!active) return

    let raf = 0
    const update = () => {
      if (raf) cancelAnimationFrame(raf)
      raf = requestAnimationFrame(() => setTips(collectKeytips()))
    }

    update()
    window.addEventListener('resize', update)
    window.addEventListener('scroll', update, true)

    const observer = new MutationObserver(update)
    observer.observe(document.body, { subtree: true, childList: true, attributes: true })

    return () => {
      if (raf) cancelAnimationFrame(raf)
      window.removeEventListener('resize', update)
      window.removeEventListener('scroll', update, true)
      observer.disconnect()
    }
  }, [active])

  // Keep mounted for layout stability; only animate opacity.
  const className = [
    'pointer-events-none fixed inset-0 z-[70]',
    'transition-opacity duration-150 ease-out',
    active ? 'opacity-100' : 'opacity-0',
  ].join(' ')

  return (
    <div className={className} aria-hidden="true">
      <div className="absolute inset-0 bg-canvas/60" />

      {tips.map((tip) => {
        // Prefer the top-right corner (reads like a "key hint" badge).
        const left = tip.rect.right - 10
        const top = tip.rect.top + 10

        return (
          <div key={tip.id}>
            <div
              className="fixed rounded-lg border-2 border-mint"
              style={{ left: tip.rect.left - 3, top: tip.rect.top - 3, width: tip.rect.width + 6, height: tip.rect.height + 6 }}
            />
            <div className="fixed -translate-x-full -translate-y-full shadow-sm" style={{ left, top }}>
              <Keycap label={tip.text} />
            </div>
          </div>
        )
      })}

      <div
        dir={lang === 'ar' ? 'rtl' : 'ltr'}
        className="fixed inset-x-4 bottom-4 mx-auto max-w-3xl rounded-xl border border-muted/25 bg-navy p-4 shadow-xl"
      >
        <div className="flex flex-wrap items-center gap-x-5 gap-y-3 text-sm">
          <div className="inline-flex items-center gap-2">
            <Keycap label="1" />
            <span>{strings.shortcutGoToSplit}</span>
          </div>
          <div className="inline-flex items-center gap-2">
            <Keycap label="2" />
            <span>{strings.shortcutGoToCombine}</span>
          </div>
          <div className="inline-flex items-center gap-2">
            <Keycap label="Ctrl/Cmd+Enter" />
            <span>{strings.shortcutSubmitForm}</span>
          </div>
          <div className="inline-flex items-center gap-2">
            <Keycap label="Ctrl/Cmd+Shift+C" />
            <span>{strings.shortcutCopyResult}</span>
          </div>
          <div className="inline-flex items-center gap-2">
            <Keycap label="Ctrl/Cmd+/" />
            <span>{strings.shortcutShowHelp}</span>
          </div>
        </div>
      </div>
    </div>
  )
}
