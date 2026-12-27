import {
  useCallback,
  useEffect,
  useRef,
  useState,
  type FocusEvent,
  type MouseEvent as ReactMouseEvent,
} from "react";

import type { Strings } from "../i18n";
import { ensureWasm } from "../wasm";

import { ClearButton } from "./ClearButton";
import { CopyButton } from "./CopyButton";
import { PasteButton } from "./PasteButton";
import { PassphraseInput } from "./PassphraseInput";
import { EncodingSelector, type Encoding } from "./ui/encoding-selector";

type SplitFormProps = {
  strings: Strings;
};

function resizeTextarea(textarea: HTMLTextAreaElement) {
  textarea.style.height = "auto";
  textarea.style.height = `${textarea.scrollHeight}px`;
}

function isValidCount(value: number): boolean {
  return Number.isInteger(value) && value >= 2 && value <= 255;
}

export function SplitForm({ strings }: SplitFormProps) {
  const secretTextareaRef = useRef<HTMLTextAreaElement | null>(null);
  const splitOperationRef = useRef(0);
  const [secret, setSecret] = useState("");
  const [kInput, setKInput] = useState("2");
  const [nInput, setNInput] = useState("3");
  const [isCoarsePointer, setIsCoarsePointer] = useState(() => {
    const media = typeof window !== "undefined" ? window.matchMedia?.("(pointer: coarse)") : null;
    return media?.matches ?? false;
  });

  useEffect(() => {
    const media = typeof window !== "undefined" ? window.matchMedia?.("(pointer: coarse)") : null;
    if (!media) return;

    const update = () => setIsCoarsePointer(media.matches);
    update();

    if (typeof media.addEventListener === "function") {
      media.addEventListener("change", update);
      return () => media.removeEventListener("change", update);
    }

    // Safari < 14
    media.addListener(update);
    return () => media.removeListener(update);
  }, []);

  const setSecretTextareaRef = useCallback((textarea: HTMLTextAreaElement | null) => {
    secretTextareaRef.current = textarea;
    if (textarea) resizeTextarea(textarea);
  }, []);

  function selectAllOnFocus(e: FocusEvent<HTMLInputElement>) {
    if (!isCoarsePointer) return;
    // Makes it easy to replace the value on mobile.
    const input = e.currentTarget;
    requestAnimationFrame(() => {
      if (input.isConnected && input.ownerDocument.activeElement === input) {
        input.select();
      }
    });
  }

  function selectAllOnClick(e: ReactMouseEvent<HTMLInputElement>) {
    if (!isCoarsePointer) return;
    e.currentTarget.select();
  }
  const [encoding, setEncoding] = useState<Encoding>("mnemo-words");
  // A rejected paste (null) must never mean “split without protection” ("").
  const [passphrase, setPassphrase] = useState<string | null>("");
  const [passphraseConfirmation, setPassphraseConfirmation] = useState<string | null>("");
  const [editingConfirmation, setEditingConfirmation] = useState(false);
  const [shares, setShares] = useState<string[]>([]);
  const [error, setError] = useState<"errorWasmMissing" | "errorSplitFailed" | null>(null);
  const [busy, setBusy] = useState(false);

  const k = Number(kInput);
  const n = Number(nInput);
  const validK = isValidCount(k);
  const validN = isValidCount(n);
  const maxK = validN ? n : 255;
  const countsValid = validK && validN && k <= n;
  const countErrorId = countsValid ? undefined : "split-count-error";
  const passphrasesMatch =
    passphrase !== null && passphrase === passphraseConfirmation;
  const confirmationInvalid = passphraseConfirmation === null ||
    (!editingConfirmation && passphraseConfirmation !== "" && !passphrasesMatch);
  const canSplit = secret.length > 0 && countsValid && passphrasesMatch;

  function invalidateGeneratedShares() {
    splitOperationRef.current += 1;
    setShares([]);
    setError(null);
    setBusy(false);
  }

  function updateSecret(value: string) {
    if (value === secret) return;
    invalidateGeneratedShares();
    setSecret(value);
  }

  function updateK(value: string) {
    if (value === kInput) return;
    invalidateGeneratedShares();
    setKInput(value);
  }

  function updateN(value: string) {
    if (value === nInput) return;
    invalidateGeneratedShares();
    setNInput(value);
  }

  function updateEncoding(value: Encoding) {
    if (value === encoding) return;
    invalidateGeneratedShares();
    setEncoding(value);
  }

  function updatePassphrase(value: string) {
    if (value === passphrase) return;
    invalidateGeneratedShares();
    const next = /[\r\n]/.test(value) ? null : value;
    setPassphrase(next);
    if (!next) setPassphraseConfirmation("");
  }

  function updatePassphraseConfirmation(value: string) {
    if (value === passphraseConfirmation) return;
    invalidateGeneratedShares();
    setPassphraseConfirmation(/[\r\n]/.test(value) ? null : value);
  }

  async function onSplit() {
    if (!canSplit || busy) return;

    const operationId = splitOperationRef.current + 1;
    splitOperationRef.current = operationId;
    setBusy(true);
    setError(null);
    setShares([]);

    try {
      const wasm = await ensureWasm();
      const bytes = new TextEncoder().encode(secret);
      const out = await wasm.split_secret(
        bytes,
        k,
        n,
        encoding,
        passphrase ? passphrase : undefined,
      );
      if (operationId !== splitOperationRef.current) return;

      const outShares = Array.from(out).map((v) => String(v));
      setShares(outShares);
    } catch (e) {
      if (operationId === splitOperationRef.current) {
        const message = e instanceof Error ? e.message : String(e);
        setError(/wasm_pkg|safeparts_wasm|Cannot find module/i.test(message) ? "errorWasmMissing" : "errorSplitFailed");
      }
    } finally {
      if (operationId === splitOperationRef.current) {
        setBusy(false);
      }
    }
  }

  return (
    <section className="operation-panel">
      <h2 className="operation-heading">{strings.splitTitle}</h2>

      <div className="mt-4 grid grid-cols-1 gap-5">
        <div>
          <label className="field-label" htmlFor="split-secret">{strings.secretLabel}</label>
          <div className="relative mt-2">
            <textarea
              id="split-secret"
              ref={setSecretTextareaRef}
              placeholder={strings.secretPlaceholder}
              autoCorrect="off"
              autoCapitalize="none"
              spellCheck={false}
              value={secret}
              onChange={(e) => {
                updateSecret(e.target.value);
                resizeTextarea(e.currentTarget);
              }}
              rows={4}
              className="input input-with-clear min-h-[120px] placeholder:font-sans placeholder:text-base placeholder:text-muted"
            />
            {secret.length === 0 ? (
              <PasteButton
                label={strings.pasteSecret}
                onPaste={(text) => {
                  updateSecret(text);
                  requestAnimationFrame(() => {
                    if (secretTextareaRef.current) {
                      resizeTextarea(secretTextareaRef.current);
                    }
                  });
                }}
                className="absolute top-2 end-2"
              />
            ) : (
              <ClearButton
                label={strings.clearSecret}
                onClick={() => {
                  updateSecret("");
                  requestAnimationFrame(() => {
                    if (secretTextareaRef.current) {
                      resizeTextarea(secretTextareaRef.current);
                    }
                  });
                }}
                className="absolute top-2 end-2"
              />
            )}
          </div>
        </div>

        <div>
          <div className="grid grid-cols-1 items-end gap-4 sm:grid-cols-2 sm:gap-6">
            <label className="block" htmlFor="split-k">
              <span className="field-label" id="k-label">
                {strings.kLabel}
              </span>
              {isCoarsePointer ? (
                <div className="input-stepper-shell mt-2">
                  <input
                    id="split-k"
                    type="number"
                    inputMode="numeric"
                    min={2}
                    max={maxK}
                    value={kInput}
                    onChange={(e) => updateK(e.target.value)}
                    aria-invalid={!validK || k > maxK}
                    aria-describedby={countErrorId}
                    onFocus={selectAllOnFocus}
                    onClick={selectAllOnClick}
                    className="input-stepper-field"
                    aria-labelledby="k-label"
                  />
                  <div className="stepper-controls items-center gap-1 p-1">
                    <button
                      type="button"
                      className="stepper-button"
                      onClick={() => updateK(String(k - 1))}
                      disabled={!validK || k <= 2}
                      aria-label={strings.decrement}
                      title={strings.decrement}
                    >
                      −
                    </button>
                    <button
                      type="button"
                      className="stepper-button"
                      onClick={() => updateK(String(k + 1))}
                      disabled={!validK || k >= maxK}
                      aria-label={strings.increment}
                      title={strings.increment}
                    >
                      +
                    </button>
                  </div>
                </div>
              ) : (
                <input
                  id="split-k"
                  type="number"
                  min={2}
                  max={maxK}
                  value={kInput}
                  onChange={(e) => updateK(e.target.value)}
                  aria-invalid={!validK || k > maxK}
                  aria-describedby={countErrorId}
                  className="input mt-2"
                  aria-labelledby="k-label"
                />
              )}
            </label>

            <label className="block" htmlFor="split-n">
              <span className="field-label" id="n-label">
                {strings.nLabel}
              </span>
              {isCoarsePointer ? (
                <div className="input-stepper-shell mt-2">
                  <input
                    id="split-n"
                    type="number"
                    inputMode="numeric"
                    min={2}
                    max={255}
                    value={nInput}
                    onChange={(e) => updateN(e.target.value)}
                    aria-invalid={!validN || (validK && n < k)}
                    aria-describedby={countErrorId}
                    onFocus={selectAllOnFocus}
                    onClick={selectAllOnClick}
                    className="input-stepper-field"
                    aria-labelledby="n-label"
                  />
                  <div className="stepper-controls items-center gap-1 p-1">
                    <button
                      type="button"
                      className="stepper-button"
                      onClick={() => updateN(String(n - 1))}
                      disabled={!validN || n <= 2}
                      aria-label={strings.decrement}
                      title={strings.decrement}
                    >
                      −
                    </button>
                    <button
                      type="button"
                      className="stepper-button"
                      onClick={() => updateN(String(n + 1))}
                      disabled={!validN || n >= 255}
                      aria-label={strings.increment}
                      title={strings.increment}
                    >
                      +
                    </button>
                  </div>
                </div>
              ) : (
                <input
                  id="split-n"
                  type="number"
                  min={2}
                  max={255}
                  value={nInput}
                  onChange={(e) => updateN(e.target.value)}
                  aria-invalid={!validN || (validK && n < k)}
                  aria-describedby={countErrorId}
                  className="input mt-2"
                  aria-labelledby="n-label"
                />
              )}
            </label>
          </div>
          {!countsValid ? (
            <p id={countErrorId} role="alert" className="mt-2 field-error">
              {validK && validN ? strings.tooFewShares.replace("{minimum}", String(k)) : strings.invalidCounts}
            </p>
          ) : null}
        </div>

        <div className="split-options grid grid-cols-1 gap-3">
          <details data-testid="split-advanced-options">
            <summary>{strings.advancedLabel}</summary>
            <div className="grid gap-4 pt-2">
              <div className="block">
                <label className="field-label" id="split-passphrase-label" htmlFor="split-passphrase">
                  {strings.passphraseLabel}
                </label>
                <PassphraseInput
                  id="split-passphrase"
                  value={passphrase}
                  onChange={updatePassphrase}
                  autoComplete="new-password"
                  labelledBy="split-passphrase-label"
                  describedBy={passphrase === null ? "split-passphrase-error" : undefined}
                  invalid={passphrase === null}
                  showLabel={strings.showPassphrase}
                  hideLabel={strings.hidePassphrase}
                  pasteLabel={strings.pastePassphrase}
                  clearLabel={strings.clearPassphrase}
                />
                {passphrase === null ? (
                  <p className="mt-1 field-error" id="split-passphrase-error" role="alert">
                    {strings.passphraseLineBreakError}
                  </p>
                ) : null}
              </div>

              {passphrase ? (
                <div
                  className="block"
                  onInput={() => setEditingConfirmation(true)}
                  onBlur={() => setEditingConfirmation(false)}
                >
                  <div className="flex flex-wrap items-baseline gap-x-3">
                    <label
                      className="field-label"
                      id="split-passphrase-confirmation-label"
                      htmlFor="split-passphrase-confirmation"
                    >
                      {strings.confirmPassphraseLabel}
                    </label>
                    <span className="text-sm text-muted" id="split-passphrase-notice">
                      {strings.passphraseNoReset}
                    </span>
                  </div>
                  <PassphraseInput
                    id="split-passphrase-confirmation"
                    value={passphraseConfirmation}
                    onChange={updatePassphraseConfirmation}
                    autoComplete="new-password"
                    labelledBy="split-passphrase-confirmation-label"
                    describedBy={
                      confirmationInvalid
                        ? "split-passphrase-mismatch split-passphrase-notice"
                        : "split-passphrase-notice"
                    }
                    showLabel={strings.showPassphraseConfirmation}
                    hideLabel={strings.hidePassphraseConfirmation}
                    pasteLabel={strings.pastePassphraseConfirmation}
                    clearLabel={strings.clearPassphraseConfirmation}
                    invalid={confirmationInvalid}
                  />
                  {confirmationInvalid ? (
                    <p className="mt-1 field-error" id="split-passphrase-mismatch" role="alert">
                      {passphraseConfirmation === null ? strings.passphraseLineBreakError : strings.passphraseMismatch}
                    </p>
                  ) : null}
                </div>
              ) : null}
            </div>

            <div className="py-2">
              <EncodingSelector strings={strings} value={encoding} onChange={updateEncoding} />
            </div>
          </details>

          <button
            type="button"
            data-shortcut="submit"
            data-keytip="Ctrl/Cmd+Enter"
            disabled={!canSplit || busy}
            onClick={onSplit}
            className="btn-primary"
          >
            {busy ? strings.working : strings.splitCta}
          </button>
        </div>

        {error ? (
          <p className="field-error sm:justify-self-end" role="alert">
            {strings[error]}
          </p>
        ) : null}
      </div>

      {shares.length > 0 ? (
        <div className="results">
          <div role="status" className="sr-only">
            {strings.recoverySharesReady.replace("{count}", String(shares.length))}
          </div>
          <h3 className="section-heading">{strings.sharesTitle}</h3>
          <p className="field-hint mt-1">{strings.sharesHint}</p>

          <div className="mt-4 divide-y divide-muted/25">
            {shares.map((s, i) => (
              <div
                key={`${i}-${s.slice(0, 16)}`}
                className="py-4 first:pt-0 last:pb-0"
              >
                <div className="flex items-center justify-between gap-3">
                  <div className="field-label">
                    {strings.shareNumber} {i + 1}
                  </div>
                  <CopyButton
                    value={s}
                    copyLabel={strings.copy}
                    copiedLabel={strings.copied}
                    copyFailedLabel={strings.copyFailed}
                    accessibleLabel={strings.copyShare.replace("{number}", String(i + 1))}
                  />
                </div>

                <div
                  dir="ltr"
                  className="input result-text mt-2"
                >
                  {s}
                </div>
              </div>
            ))}
          </div>
        </div>
      ) : null}
    </section>
  );
}
