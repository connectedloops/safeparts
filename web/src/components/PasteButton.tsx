import { useEffect, useState } from "react";

import { cn } from "../lib/cn";

type PasteButtonProps = {
  label: string;
  disabled?: boolean;
  onPaste: (text: string) => void | Promise<void>;
  onPasteFailure?: () => void;
  className?: string;
};

function PasteIcon() {
  return (
    <svg
      viewBox="0 0 24 24"
      fill="none"
      className="h-4 w-4"
      aria-hidden="true"
      focusable="false"
    >
      <path
        d="M9 4.5h6m-7 2h8a2 2 0 0 1 2 2v9a2 2 0 0 1-2 2H8a2 2 0 0 1-2-2v-9a2 2 0 0 1 2-2Z"
        stroke="currentColor"
        strokeWidth="2"
        strokeLinecap="round"
        strokeLinejoin="round"
      />
      <path
        d="M12 9v5m0 0 2-2m-2 2-2-2"
        stroke="currentColor"
        strokeWidth="2"
        strokeLinecap="round"
        strokeLinejoin="round"
      />
      <path
        d="M9.5 4.5a2.5 2.5 0 0 1 5 0"
        stroke="currentColor"
        strokeWidth="2"
        strokeLinecap="round"
      />
    </svg>
  );
}

export function PasteButton({
  label,
  disabled = false,
  onPaste,
  onPasteFailure,
  className,
}: PasteButtonProps) {
  const [granted, setGranted] = useState(false);
  const canRead = window.isSecureContext && typeof navigator.clipboard?.readText === "function";
  const canPrompt = !!onPasteFailure;

  useEffect(() => {
    if (!canRead || canPrompt || !navigator.permissions?.query) return;
    let cancelled = false;

    async function detectPasteSupport() {
      try {
        const status = await navigator.permissions.query({
          name: "clipboard-read" as PermissionName,
        });
        if (!cancelled) setGranted(status.state === "granted");
      } catch {
        if (!cancelled) setGranted(false);
      }
    }

    void detectPasteSupport();
    return () => {
      cancelled = true;
    };
  }, [canRead, canPrompt]);

  if (!canRead || !(canPrompt || granted)) return null;

  async function onClick({ currentTarget }: React.MouseEvent<HTMLButtonElement>) {
    if (disabled) return;

    let text = "";
    try {
      text = await navigator.clipboard.readText();
    } catch {
      // A denied read and an empty clipboard both need manual paste.
    }
    // Filling or removing the field unmounts its Paste button.
    if (!currentTarget.isConnected) return;
    if (text) await onPaste(text);
    else onPasteFailure?.();
  }

  return (
    <button
      type="button"
      disabled={disabled}
      onClick={onClick}
      aria-label={label}
      title={label}
      className={cn("icon-button", className)}
    >
      <PasteIcon />
      <span className="sr-only">{label}</span>
    </button>
  );
}
