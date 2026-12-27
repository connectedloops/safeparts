import { useCallback, useEffect, useRef, useState } from "react";

import { useAnnouncement } from "../context/LiveRegionContext";
import type { Lang, Strings } from "../i18n";
import { recoveryFeedback } from "../lib/recovery-error";
import { ensureWasm, recoveredSecretText } from "../wasm";

import { ClearButton } from "./ClearButton";
import { CopyButton } from "./CopyButton";
import { PasteButton } from "./PasteButton";
import { PassphraseInput } from "./PassphraseInput";
import { EncodingSelector, type Encoding } from "./ui/encoding-selector";

type CombineFormProps = {
  lang: Lang;
  strings: Strings;
};

type ShareBox = {
  id: string;
  value: string;
};

function MinusIcon() {
  return (
    <svg viewBox="0 0 24 24" fill="none" className="h-5 w-5" aria-hidden="true">
      <path
        d="M7 12h10"
        stroke="currentColor"
        strokeWidth="2"
        strokeLinecap="round"
        strokeLinejoin="round"
      />
    </svg>
  );
}

function parseSharesFromBox(text: string): string[] {
  return text
    .split(/\n\s*\n/g)
    .map((s) => s.trim())
    .filter(Boolean);
}

function isSupportedEncoding(value: unknown): value is Encoding {
  return value === "base64url" || value === "mnemo-words";
}

function createId(): string {
  if (typeof crypto !== "undefined" && typeof crypto.randomUUID === "function")
    return crypto.randomUUID();
  return `${Date.now()}-${Math.random().toString(16).slice(2)}`;
}

function createShareBox(): ShareBox {
  return { id: createId(), value: "" };
}

export function CombineForm({ lang, strings }: CombineFormProps) {
  const { announce } = useAnnouncement();
  const [encoding, setEncoding] = useState<Encoding>("mnemo-words");
  const [passphrase, setPassphrase] = useState("");
  const [shareBoxes, setShareBoxes] = useState<ShareBox[]>(() => [
    createShareBox(),
    createShareBox(),
  ]);
  const [manualPasteId, setManualPasteId] = useState<string | null>(null);
  const [invalidShareBoxIds, setInvalidShareBoxIds] = useState<string[]>([]);
  const [shareBoxFlashIds, setShareBoxFlashIds] = useState<string[]>([]);
  const [secret, setSecret] = useState("");
  const [error, setError] = useState<string | null>(null);
  const [busy, setBusy] = useState(false);

  const [encodingFlash, setEncodingFlash] = useState(false);
  const pasteRequestedRef = useRef(false);
  const pendingShareBoxFlashIdsRef = useRef<string[] | null>(null);
  const flashTimeoutRef = useRef<number | null>(null);
  const shareBoxFlashTimeoutRef = useRef<number | null>(null);
  const shareTextareasRef = useRef<Record<string, HTMLTextAreaElement>>({});
  const recoveryInputVersionRef = useRef(0);

  const shareBoxCount = shareBoxes.length;

  const invalidateRecoveryResult = useCallback(() => {
    recoveryInputVersionRef.current += 1;
    setSecret("");
    setError(null);
    setBusy(false);
  }, []);

  const triggerEncodingFlash = useCallback(() => {
    setEncodingFlash(true);
    if (flashTimeoutRef.current !== null) {
      window.clearTimeout(flashTimeoutRef.current);
    }
    flashTimeoutRef.current = window.setTimeout(() => {
      setEncodingFlash(false);
    }, 1100);
  }, []);

  const triggerShareBoxFlash = useCallback((ids: string[]) => {
    setShareBoxFlashIds(ids);
    if (shareBoxFlashTimeoutRef.current !== null) {
      window.clearTimeout(shareBoxFlashTimeoutRef.current);
    }
    shareBoxFlashTimeoutRef.current = window.setTimeout(() => {
      setShareBoxFlashIds([]);
    }, 1100);
  }, []);

  const resizeShareTextarea = useCallback((textarea: HTMLTextAreaElement) => {
    textarea.style.height = "auto";
    const border = textarea.offsetHeight - textarea.clientHeight;
    textarea.style.height = `${textarea.scrollHeight + border}px`;
  }, []);

  const setShareTextareaRef = useCallback(
    (id: string, textarea: HTMLTextAreaElement | null) => {
      if (!textarea) {
        delete shareTextareasRef.current[id];
        return;
      }

      shareTextareasRef.current[id] = textarea;
      resizeShareTextarea(textarea);
    },
    [resizeShareTextarea],
  );

  useEffect(() => {
    return () => {
      if (flashTimeoutRef.current !== null) {
        window.clearTimeout(flashTimeoutRef.current);
      }
      if (shareBoxFlashTimeoutRef.current !== null) {
        window.clearTimeout(shareBoxFlashTimeoutRef.current);
      }
    };
  }, []);

  useEffect(() => {
    const ids = pendingShareBoxFlashIdsRef.current;
    if (!ids || ids.length === 0) return;
    if (shareBoxCount < 2) return;
    pendingShareBoxFlashIdsRef.current = null;
    triggerShareBoxFlash(ids);
  }, [shareBoxCount, triggerShareBoxFlash]);

  useEffect(() => {
    function resizeShares() {
      Object.values(shareTextareasRef.current).forEach(resizeShareTextarea);
    }
    window.addEventListener("resize", resizeShares);
    return () => window.removeEventListener("resize", resizeShares);
  }, [resizeShareTextarea]);

  useEffect(() => {
    if (!pasteRequestedRef.current) return;
    pasteRequestedRef.current = false;

    const firstNonEmpty = shareBoxes.find((b) => b.value.trim().length > 0);
    if (!firstNonEmpty) return;

    const firstShare = parseSharesFromBox(firstNonEmpty.value)[0];
    if (!firstShare) return;

    const inspectionVersion = recoveryInputVersionRef.current;

    (async () => {
      try {
        const wasm = await ensureWasm();

        const info =
          typeof wasm.inspect_share_input === "function"
            ? await wasm.inspect_share_input(firstNonEmpty.value, "auto")
            : typeof wasm.inspect_share === "function"
              ? await wasm.inspect_share(firstShare, encoding)
              : typeof wasm.share_threshold === "function"
                ? { k: await wasm.share_threshold(firstShare, encoding), encoding }
                : null;

        if (inspectionVersion !== recoveryInputVersionRef.current) return;

        const detected = info?.encoding;
        if (isSupportedEncoding(detected) && detected !== encoding) {
          setEncoding(detected);
          triggerEncodingFlash();
        }

        const k = Number(info?.k);
        if (!Number.isFinite(k) || k < 2) return;

        setShareBoxes((prev) => {
          if (prev.length >= k) return prev;

          const toAdd = k - prev.length;
          const added = Array.from({ length: toAdd }, () => createShareBox());
          pendingShareBoxFlashIdsRef.current = added.map((b) => b.id);
          return [...prev, ...added];
        });
      } catch {
        // Ignore: auto-expanding share slots is a best-effort UX enhancement.
      }
    })();
  }, [shareBoxes, encoding, triggerEncodingFlash]);

  const shares = shareBoxes.flatMap((box) => parseSharesFromBox(box.value));
  const combinedShareInput = shareBoxes
    .map((box) => box.value.trim())
    .filter(Boolean)
    .join("\n\n");

  function setShareBoxValue(id: string, value: string) {
    if (manualPasteId === id) setManualPasteId(null);
    invalidateRecoveryResult();
    setShareBoxes((prev) =>
      prev.map((b) => (b.id === id ? { ...b, value } : b)),
    );

    if (invalidShareBoxIds.includes(id) && value.trim().length > 0) {
      setInvalidShareBoxIds((prev) => prev.filter((v) => v !== id));
    }
  }

  function addShareBox() {
    invalidateRecoveryResult();
    setShareBoxes((prev) => [...prev, createShareBox()]);
  }

  function removeShareBox(id: string) {
    if (shareBoxes.length <= 2) return;
    invalidateRecoveryResult();
    setShareBoxes((prev) => prev.filter((b) => b.id !== id));
    setInvalidShareBoxIds((prev) => prev.filter((v) => v !== id));
  }

  function updatePassphrase(value: string) {
    if (value === passphrase) return;

    invalidateRecoveryResult();
    setPassphrase(value);
  }

  async function onCombine() {
    const recoveryVersion = recoveryInputVersionRef.current;
    setBusy(true);
    setError(null);
    setSecret("");
    setInvalidShareBoxIds([]);

    try {
      const wasm = await ensureWasm();
      if (recoveryVersion !== recoveryInputVersionRef.current) return;

      const out =
        typeof wasm.combine_share_input === "function"
          ? await wasm.combine_share_input(
              combinedShareInput,
              encoding,
              passphrase ? passphrase : undefined,
            )
          : await wasm.combine_shares(
              shares,
              encoding,
              passphrase ? passphrase : undefined,
            );
      if (recoveryVersion !== recoveryInputVersionRef.current) return;

      const recoveredText = recoveredSecretText(out);
      setInvalidShareBoxIds([]);
      if (recoveredText === null) {
        setError(strings.errorRecoveredSecretNotText);
        return;
      }

      setSecret(recoveredText);
      announce(strings.recoverySuccess, "polite");
    } catch (e) {
      if (recoveryVersion !== recoveryInputVersionRef.current) return;

      const { message, missing } = recoveryFeedback(e, strings);
      setError(message);
      if (missing !== undefined) {
        const emptyBoxIds = shareBoxes
          .filter((b) => parseSharesFromBox(b.value).length === 0)
          .map((b) => b.id);
        setInvalidShareBoxIds(emptyBoxIds.slice(0, missing));
      }
    } finally {
      if (recoveryVersion === recoveryInputVersionRef.current) {
        setBusy(false);
      }
    }
  }

  const canCombine = shares.length > 0;
  const hasLineBreaks = /[\r\n]/.test(passphrase);

  return (
    <section className="operation-panel">
      <div className="flex flex-wrap items-center justify-between gap-x-4">
        <h2 className="operation-heading">{strings.combineTitle}</h2>
        <EncodingSelector
          strings={strings}
          value={encoding}
          onChange={(value) => {
            invalidateRecoveryResult();
            setEncoding(value);
          }}
          flash={encodingFlash}
        />
      </div>

      <div className="mt-4 grid grid-cols-1 gap-5">
        <div>
          <div className="grid grid-cols-1 gap-4">
            {shareBoxes.map((box, i) => {
              const isInvalid = invalidShareBoxIds.includes(box.id);
              const isFlashing = shareBoxFlashIds.includes(box.id);

              return (
                <div key={box.id}>
                  <div className="mb-2 flex items-center justify-between gap-3">
                    <div id={`share-${box.id}-label`} className="field-label">
                      {strings.shareNumber} {i + 1}
                    </div>

                    {shareBoxCount > 2 && (
                      <button
                        type="button"
                        className="group -my-2 grid h-11 w-11 place-items-center rounded-md text-mint"
                        onClick={() => removeShareBox(box.id)}
                        aria-label={strings.removeShare}
                        aria-describedby={`share-${box.id}-label`}
                        title={strings.removeShare}
                      >
                        <span className="grid h-7 w-7 place-items-center rounded-md transition-colors group-hover:bg-mint/10">
                          <MinusIcon />
                        </span>
                      </button>
                    )}
                  </div>

                  <div className="relative">
                    <textarea
                      ref={(textarea) => setShareTextareaRef(box.id, textarea)}
                      dir="ltr"
                      autoCorrect="off"
                      autoCapitalize="none"
                      spellCheck={false}
                      value={box.value}
                      onChange={(e) => {
                        setShareBoxValue(box.id, e.target.value);
                        resizeShareTextarea(e.currentTarget);
                      }}
                      onPaste={() => {
                        pasteRequestedRef.current = true;
                      }}
                      rows={2}
                      className={`input ${lang === "ar" ? "pl-12" : "pr-12"} ${isFlashing ? "flash" : ""}`}
                      aria-labelledby={`share-${box.id}-label`}
                      aria-describedby={
                        isInvalid ? `share-${box.id}-error` : undefined
                      }
                      aria-invalid={isInvalid}
                    />
                    {box.value.length === 0 ? (
                      <span
                        aria-hidden="true"
                        className="pointer-events-none absolute start-3 end-12 top-3 overflow-hidden text-start text-muted"
                      >
                        {strings.sharePlaceholder}
                      </span>
                    ) : null}
                    {box.value.length === 0 ? (
                      <PasteButton
                        label={`${strings.pasteShare} ${i + 1}`}
                        onPaste={(text) => {
                          pasteRequestedRef.current = true;
                          setShareBoxValue(box.id, text);
                        }}
                        onPasteFailure={() => {
                          setManualPasteId(box.id);
                          shareTextareasRef.current[box.id]?.focus();
                        }}
                        className="absolute top-2 end-2 text-muted hover:text-mint focus-visible:text-mint"
                      />
                    ) : (
                      <ClearButton
                        label={`${strings.clearShare} ${i + 1}`}
                        onClick={() => setShareBoxValue(box.id, "")}
                        className="absolute top-2 end-2"
                      />
                    )}
                  </div>
                  {manualPasteId === box.id && (
                    <p className="mt-1 field-hint" role="status">{strings.manualPasteShare}</p>
                  )}
                  {isInvalid && (
                    <p className="mt-1 field-error" id={`share-${box.id}-error`} role="alert">
                      {strings.shareRequired}
                    </p>
                  )}
                </div>
              );
            })}
          </div>
          <button
            type="button"
            className="btn-secondary mt-3 w-full sm:w-auto"
            onClick={addShareBox}
          >
            {strings.addShare}
          </button>
        </div>

        <div className="block text-start">
          <label
            className="field-label"
            id="recover-passphrase-label"
            htmlFor="recover-passphrase"
          >
            {strings.passphraseLabel}
          </label>
          <PassphraseInput
            id="recover-passphrase"
            value={hasLineBreaks
              ? passphrase.replaceAll("\\", "\\\\").replaceAll("\r", "\\r").replaceAll("\n", "\\n")
              : passphrase}
            readOnly={hasLineBreaks}
            onChange={updatePassphrase}
            autoComplete="current-password"
            labelledBy="recover-passphrase-label"
            describedBy={hasLineBreaks ? "recover-passphrase-breaks" : undefined}
            showLabel={strings.showPassphrase}
            hideLabel={strings.hidePassphrase}
            pasteLabel={strings.pastePassphrase}
            clearLabel={strings.clearPassphrase}
          />
          {hasLineBreaks ? (
            <p className="field-hint mt-1" id="recover-passphrase-breaks" role="status">
              {strings.passphraseLineBreakNotice}
            </p>
          ) : null}
        </div>

        <button
          type="button"
          data-shortcut="submit"
          data-keytip="Ctrl/Cmd+Enter"
          disabled={!canCombine || busy}
          onClick={onCombine}
          className="btn-primary"
        >
          {busy ? strings.working : strings.combineCta}
        </button>

        {error ? (
          <div className="alert-error" role="alert" aria-live="assertive">
            {error}
          </div>
        ) : null}
      </div>

      {secret ? (
        <div className="results">
          <div className="flex flex-wrap items-start justify-between gap-3">
            <div className="text-start">
              <h3 className="section-heading">
                {strings.recoveredTitle}
              </h3>
              <p className="field-hint mt-1">
                {strings.recoveredHint}
              </p>
            </div>

            <CopyButton
              value={secret}
              shortcut="copy-result"
              announceCopied={strings.copied}
              copyLabel={strings.copy}
              copiedLabel={strings.copied}
              copyFailedLabel={strings.copyFailed}
              accessibleLabel={strings.copyRecovered}
              className="shrink-0"
            />
          </div>

          <div
            dir="auto"
            className="input result-text mt-3 min-h-[120px] resize-y"
          >
            {secret}
          </div>
        </div>
      ) : null}
    </section>
  );
}
