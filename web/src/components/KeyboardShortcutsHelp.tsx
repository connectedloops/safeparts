import { useEffect, useRef } from "react";

import type { Lang, Strings } from "../i18n";

type ShortcutRow = {
  keys: string;
  action: string;
};

type KeyboardShortcutsHelpProps = {
  open: boolean;
  lang: Lang;
  strings: Strings;
  onClose: () => void;
};

function kbdLabel(keys: string) {
  return (
    <span
      dir="ltr"
      className="inline-flex flex-wrap items-center gap-1"
    >
      {keys.split("+").map((k, i) => (
        <span
          key={`${i}-${k}`}
          className="keycap"
        >
          {k.trim()}
        </span>
      ))}
    </span>
  );
}

function focusableElements(container: HTMLElement): HTMLElement[] {
  const nodes = container.querySelectorAll<HTMLElement>(
    'a[href], button:not([disabled]), textarea, input, select, [tabindex]:not([tabindex="-1"])'
  );
  return Array.from(nodes).filter((el) => !el.hasAttribute("disabled"));
}

export function KeyboardShortcutsHelp({
  open,
  lang,
  strings,
  onClose,
}: KeyboardShortcutsHelpProps) {
  const dialogRef = useRef<HTMLDivElement>(null);
  const closeButtonRef = useRef<HTMLButtonElement>(null);
  const lastFocusedRef = useRef<HTMLElement | null>(null);

  const ctrlOrCmd = "Ctrl/Cmd";
  const rows: ShortcutRow[] = [
    { keys: "1", action: strings.shortcutGoToSplit },
    { keys: "2", action: strings.shortcutGoToCombine },
    { keys: "Hold ?", action: strings.shortcutShowKeytips },
    { keys: `${ctrlOrCmd}+/`, action: strings.shortcutShowHelp },
    { keys: `${ctrlOrCmd}+Enter`, action: strings.shortcutSubmitForm },
    { keys: `${ctrlOrCmd}+Shift+C`, action: strings.shortcutCopyResult },
  ];

  useEffect(() => {
    if (!open) return;
    lastFocusedRef.current = document.activeElement as HTMLElement | null;
    closeButtonRef.current?.focus();
    return () => {
      lastFocusedRef.current?.focus();
    };
  }, [open]);

  useEffect(() => {
    if (!open) return;

    function onKeyDown(e: KeyboardEvent) {
      if (e.key === "Escape") {
        e.preventDefault();
        onClose();
        return;
      }

      if (e.key !== "Tab") return;
      const dialog = dialogRef.current;
      if (!dialog) return;

      const items = focusableElements(dialog);
      if (items.length === 0) return;

      const first = items[0];
      const last = items[items.length - 1];

      const active = document.activeElement as HTMLElement | null;
      if (!active) return;

      if (!e.shiftKey && active === last) {
        e.preventDefault();
        first.focus();
        return;
      }

      if (e.shiftKey && active === first) {
        e.preventDefault();
        last.focus();
      }
    }

    document.addEventListener("keydown", onKeyDown);
    return () => document.removeEventListener("keydown", onKeyDown);
  }, [onClose, open]);

  if (!open) return null;

  return (
    <div className="fixed inset-0 z-[60]" aria-hidden={false}>
      <button
        type="button"
        aria-label={strings.shortcutClose}
        tabIndex={-1}
        className="absolute inset-0 bg-canvas/80"
        onClick={onClose}
      />

      <div className="relative mx-auto flex min-h-full max-w-2xl items-center px-4 py-6">
        <div
          ref={dialogRef}
          role="dialog"
          aria-modal="true"
          aria-label={strings.keyboardShortcuts}
          className="max-h-[calc(100dvh-3rem)] w-full overflow-y-auto rounded-xl border border-muted/25 bg-navy p-4 shadow-xl sm:p-6"
        >
          <div className="flex items-start justify-between gap-3">
            <div className="text-start">
              <h2 className="section-heading">
                {strings.keyboardShortcuts}
              </h2>
              <p className="mt-1 text-muted">
                {lang === "en"
                  ? "These shortcuts work on desktop keyboards."
                  : "تعمل هذه الاختصارات على لوحات المفاتيح."}
              </p>
            </div>
            <button
              ref={closeButtonRef}
              type="button"
              onClick={onClose}
              className="btn-secondary shrink-0"
            >
              {strings.shortcutClose}
            </button>
          </div>

          <div className="mt-4 divide-y divide-muted/25 border-y border-muted/25">
            {rows.map((row) => (
              <div
                key={`${row.keys}-${row.action}`}
                className="grid items-center gap-x-4 gap-y-1 py-3 sm:grid-cols-[13rem_1fr]"
              >
                <div>{kbdLabel(row.keys)}</div>
                <div>{row.action}</div>
              </div>
            ))}
          </div>

          <p className="mt-4 text-muted">
            {lang === "en"
              ? "Tip: use Left/Right arrows on the Split/Combine tabs."
              : "تلميح: استخدم السهمين يمينا ويسارا على تبويبات التقسيم والاستعادة."}
          </p>
        </div>
      </div>
    </div>
  );
}
