import { useCallback, useEffect, useRef, useState } from "react";

import logoUrl from "./assets/logo.svg";

import { CombineForm } from "./components/CombineForm";
import { KeytipsOverlay } from "./components/KeytipsOverlay";
import { KeyboardShortcutsHelp } from "./components/KeyboardShortcutsHelp";
import { LiveRegion } from "./components/LiveRegion";
import { SplitForm } from "./components/SplitForm";
import { EncryptedText } from "./components/ui/encrypted-text";
import { LiveRegionProvider } from "./context/LiveRegionContext";
import { useKeyboardShortcuts } from "./hooks/useKeyboardShortcuts";
import { useLiveRegion } from "./hooks/useLiveRegion";
import { STRINGS, type Lang } from "./i18n";

type Tab = "split" | "combine";

const LANG_KEY = "sp_lang";

function safeRead(key: string): string | null {
  try {
    return localStorage.getItem(key);
  } catch {
    return null;
  }
}

function safeWrite(key: string, value: string) {
  try {
    localStorage.setItem(key, value);
  } catch {
    // ignore
  }
}

function applyDocumentPrefs(lang: Lang) {
  const html = document.documentElement;
  html.lang = lang;
  html.dir = lang === "ar" ? "rtl" : "ltr";
}

function getInitialLang(): Lang {
  const stored = safeRead(LANG_KEY);
  return stored === "ar" ? "ar" : "en";
}

function Background() {
  return (
    <div
      data-testid="background-gradient"
      className="pointer-events-none fixed inset-0 -z-10 bg-white"
      aria-hidden="true"
    />
  );
}

function GitHubIcon() {
  return (
    <svg
      viewBox="0 0 24 24"
      fill="currentColor"
      className="h-5 w-5"
      aria-hidden="true"
    >
      <path d="M12 2C6.477 2 2 6.565 2 12.196c0 4.508 2.865 8.333 6.839 9.681.5.095.682-.22.682-.49 0-.24-.009-.876-.014-1.72-2.782.62-3.369-1.368-3.369-1.368-.454-1.176-1.11-1.49-1.11-1.49-.908-.64.069-.627.069-.627 1.004.073 1.532 1.052 1.532 1.052.892 1.558 2.341 1.108 2.913.847.091-.664.35-1.108.636-1.363-2.22-.263-4.555-1.137-4.555-5.06 0-1.118.39-2.031 1.029-2.747-.103-.262-.446-1.318.098-2.749 0 0 .84-.276 2.75 1.05A9.29 9.29 0 0 1 12 7.07c.851.004 1.708.117 2.507.344 1.909-1.326 2.748-1.05 2.748-1.05.546 1.431.203 2.487.1 2.749.64.716 1.028 1.629 1.028 2.747 0 3.932-2.339 4.794-4.566 5.053.359.314.678.93.678 1.874 0 1.353-.012 2.444-.012 2.777 0 .272.18.59.688.489C19.138 20.525 22 16.7 22 12.196 22 6.565 17.523 2 12 2Z" />
    </svg>
  );
}

function DiscordIcon() {
  return (
    <svg
      viewBox="0 0 24 24"
      fill="currentColor"
      className="h-5 w-5"
      aria-hidden="true"
    >
      <path d="M20.317 4.369A19.791 19.791 0 0 0 15.467 3c-.21.375-.445.88-.609 1.275a18.27 18.27 0 0 0-5.716 0A12.945 12.945 0 0 0 8.533 3a19.736 19.736 0 0 0-4.85 1.369C.61 9.007-.22 13.53.195 17.989a19.896 19.896 0 0 0 5.948 2.989c.48-.675.908-1.388 1.275-2.134a12.74 12.74 0 0 1-2.008-.969c.164-.117.324-.241.477-.371 3.873 1.822 8.084 1.822 11.912 0 .156.13.316.254.477.371a12.78 12.78 0 0 1-2.011.971c.366.744.794 1.457 1.275 2.132a19.832 19.832 0 0 0 5.949-2.989c.487-5.165-.83-9.646-3.172-13.62ZM8.02 15.271c-1.155 0-2.102-1.054-2.102-2.349 0-1.294.927-2.348 2.102-2.348 1.185 0 2.113 1.064 2.102 2.348 0 1.295-.927 2.349-2.102 2.349Zm7.959 0c-1.155 0-2.102-1.054-2.102-2.349 0-1.294.927-2.348 2.102-2.348 1.185 0 2.113 1.064 2.102 2.348 0 1.295-.917 2.349-2.102 2.349Z" />
    </svg>
  );
}

function ShieldIcon() {
  return (
    <svg
      viewBox="0 0 24 24"
      fill="none"
      className="h-5 w-5 shrink-0 text-graphic"
      aria-hidden="true"
    >
      <path
        d="M12 2 4.5 5.5v6.1c0 5.2 3.3 9.9 7.5 10.9 4.2-1 7.5-5.7 7.5-10.9V5.5L12 2Z"
        stroke="currentColor"
        strokeWidth="2"
        strokeLinejoin="round"
      />
      <path
        d="M9.5 12.4 11 14l3.5-4"
        stroke="currentColor"
        strokeWidth="2"
        strokeLinecap="round"
        strokeLinejoin="round"
      />
    </svg>
  );
}

export function App() {
  const [tab, setTab] = useState<Tab>("split");
  const [lang, setLang] = useState<Lang>(() => getInitialLang());
  const [shortcutsOpen, setShortcutsOpen] = useState(false);
  const [keytipsActive, setKeytipsActive] = useState(false);
  const { announcements, announce } = useLiveRegion();

  const splitTabRef = useRef<HTMLButtonElement>(null);
  const combineTabRef = useRef<HTMLButtonElement>(null);

  const helpUrl =
    import.meta.env.VITE_HELP_URL ?? (lang === "ar" ? "/help/ar/" : "/help/");

  const helpBaseUrl = helpUrl.replace(/\/(?:ar\/?)?$/, "");
  const changelogUrl = `${helpBaseUrl}/${lang === "ar" ? "ar/" : ""}changelog/`;

  const strings = STRINGS[lang];

  const focusTab = useCallback((next: Tab) => {
    const el = next === "split" ? splitTabRef.current : combineTabRef.current;
    el?.focus();
  }, []);

  useKeyboardShortcuts({
    tab,
    setTab,
    focusTab,
    helpOpen: shortcutsOpen,
    openHelp: () => setShortcutsOpen(true),
    closeHelp: () => setShortcutsOpen(false),
    keytipsActive,
    showKeytips: () => setKeytipsActive(true),
    hideKeytips: () => setKeytipsActive(false),
  });

  useEffect(() => {
    applyDocumentPrefs(lang);
    safeWrite(LANG_KEY, lang);
  }, [lang]);

  return (
    <div className="relative isolate min-h-screen">
      <Background />

      <LiveRegionProvider announce={announce}>
        <header>
          <div className="bg-navy text-white">
            <div className="page-width masthead">
              <h1 className="wordmark" dir="ltr">
                <img
                  src={logoUrl}
                  alt="Safeparts"
                  aria-hidden="true"
                  className="h-full w-auto shrink-0 brightness-0 invert"
                  width={36}
                  height={36}
                  decoding="async"
                />
                {strings.appName}
              </h1>
              {lang === "en" ? (
                <EncryptedText
                  className="tagline"
                  text={strings.tagline}
                  revealDelayMs={20}
                  flipDelayMs={20}
                  encryptedClassName="text-mint/75"
                />
              ) : (
                <p className="tagline">{strings.tagline}</p>
              )}

              <div className="utilities">
                <a
                  href={helpUrl}
                  target="_blank"
                  rel="noopener noreferrer"
                  className="utility px-1 sm:px-3"
                  aria-label={strings.help}
                  title={strings.help}
                >
                  {strings.help}
                </a>
                <a
                  href="https://github.com/connectedloops/safeparts"
                  target="_blank"
                  rel="noopener noreferrer"
                  className="utility"
                  aria-label={strings.github}
                  title={strings.github}
                >
                  <GitHubIcon />
                </a>
                <a
                  href="https://discord.gg/ZaSfpcy8At"
                  target="_blank"
                  rel="noopener noreferrer"
                  className="utility"
                  aria-label={strings.discord}
                  title={strings.discord}
                >
                  <DiscordIcon />
                </a>
                <button
                  type="button"
                  onMouseDown={() => setKeytipsActive(true)}
                  onMouseUp={() => setKeytipsActive(false)}
                  onMouseLeave={() => setKeytipsActive(false)}
                  onTouchStart={() => setKeytipsActive(true)}
                  onTouchEnd={() => setKeytipsActive(false)}
                  className="utility hidden text-lg sm:grid"
                  aria-label={strings.keyboardShortcuts}
                  title={strings.keyboardShortcuts}
                >
                  ?
                </button>
                <div className="languages">
                  <button
                    type="button"
                    className="utility"
                    onClick={() => setLang("en")}
                    aria-label={strings.english}
                    aria-pressed={lang === "en"}
                    title={strings.english}
                  >
                    EN
                  </button>
                  <button
                    type="button"
                    className="utility"
                    onClick={() => setLang("ar")}
                    aria-label={strings.arabic}
                    aria-pressed={lang === "ar"}
                    title={strings.arabic}
                  >
                    AR
                  </button>
                </div>
              </div>
            </div>
          </div>

          <div className="page-width">
            <div className="operations">
              <div
                className="flex gap-1"
                role="tablist"
                aria-label={lang === "en" ? "Operation mode" : "وضع التشغيل"}
                onKeyDown={(e) => {
                  const isRtl = lang === "ar";
                  const current: Tab = tab;
                  const next = (dir: "prev" | "next"): Tab => {
                    if (current === "split") return dir === "next" ? "combine" : "split";
                    return dir === "next" ? "combine" : "split";
                  };

                  if (e.key === "Home") {
                    e.preventDefault();
                    setTab("split");
                    focusTab("split");
                    return;
                  }

                  if (e.key === "End") {
                    e.preventDefault();
                    setTab("combine");
                    focusTab("combine");
                    return;
                  }

                  if (e.key === "ArrowRight") {
                    e.preventDefault();
                    const target = next(isRtl ? "prev" : "next");
                    setTab(target);
                    focusTab(target);
                    return;
                  }

                  if (e.key === "ArrowLeft") {
                    e.preventDefault();
                    const target = next(isRtl ? "next" : "prev");
                    setTab(target);
                    focusTab(target);
                  }
                }}
              >
                <button
                  type="button"
                  role="tab"
                  aria-selected={tab === "split"}
                  aria-controls="split-panel"
                  id="split-tab"
                  tabIndex={tab === "split" ? 0 : -1}
                  data-keytip="1"
                  className="operation-tab"
                  onClick={() => setTab("split")}
                  ref={splitTabRef}
                >
                  {strings.splitTab}
                </button>
                <button
                  type="button"
                  role="tab"
                  aria-selected={tab === "combine"}
                  aria-controls="combine-panel"
                  id="combine-tab"
                  tabIndex={tab === "combine" ? 0 : -1}
                  data-keytip="2"
                  className="operation-tab"
                  onClick={() => setTab("combine")}
                  ref={combineTabRef}
                >
                  {strings.combineTab}
                </button>
              </div>

              <div className="flex items-center gap-2 text-sm text-muted">
                <ShieldIcon />
                <span>{strings.privacyNote}</span>
              </div>
            </div>
          </div>
        </header>

        <div className="page-width">
          <main>
            {tab === "split" ? (
              <div role="tabpanel" id="split-panel" aria-labelledby="split-tab">
                <SplitForm strings={strings} />
              </div>
            ) : (
              <div role="tabpanel" id="combine-panel" aria-labelledby="combine-tab">
                <CombineForm lang={lang} strings={strings} />
              </div>
            )}
          </main>

          <footer className="flex flex-wrap items-center justify-between gap-2 py-6 text-sm text-muted">
            <div>
              © Mustafa Mohsen ·{' '}
              <a
                className="footer-link"
                href="https://github.com/connectedloops/safeparts/blob/main/LICENSE"
                target="_blank"
                rel="noreferrer"
              >
                MIT
              </a>
            </div>
            <a
              className="footer-link"
              href={changelogUrl}
              target="_blank"
              rel="noopener noreferrer"
            >
              {strings.changelog}
            </a>
          </footer>

          <LiveRegion announcements={announcements} />

          <KeytipsOverlay active={keytipsActive} lang={lang} strings={strings} />

          <KeyboardShortcutsHelp
            open={shortcutsOpen}
            lang={lang}
            strings={strings}
            onClose={() => setShortcutsOpen(false)}
          />
        </div>
      </LiveRegionProvider>
    </div>
  );
}
