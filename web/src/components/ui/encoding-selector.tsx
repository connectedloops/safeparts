import { useId } from "react";

import { cn } from "../../lib/cn";

type Encoding = "base64url" | "mnemo-words";

type EncodingOption = {
  value: Encoding;
  label: string;
  description?: string;
};

type EncodingSelectorProps = {
  value: Encoding;
  onChange: (value: Encoding) => void;
  options: EncodingOption[];
  inlineLabel?: string;
  flash?: boolean;
};

export type { Encoding, EncodingOption };

export function EncodingSelector({
  value,
  onChange,
  options,
  inlineLabel,
  flash,
}: EncodingSelectorProps) {
  const groupId = useId();

  return (
    <div
      role="radiogroup"
      aria-labelledby={inlineLabel ? groupId : undefined}
      className={inlineLabel
        ? "flex flex-wrap items-center gap-x-3 text-sm text-muted"
        : "mt-2 grid grid-cols-1 gap-3 sm:grid-cols-2 sm:gap-6"}
    >
      {inlineLabel && <span id={groupId}>{inlineLabel}</span>}
      {options.map((opt) => {
        const isSelected = opt.value === value;
        const optionId = `${groupId}-${opt.value}`;

        return (
          <label
            key={opt.value}
            htmlFor={optionId}
            className={cn(
              inlineLabel
                ? "flex min-h-11 cursor-pointer items-center gap-1.5 rounded-md hover:text-ink"
                : "encoding-option",
              isSelected && (inlineLabel ? "text-ink" : "selected"),
              flash && isSelected && "bg-mint/15 ring-2 ring-mint",
            )}
          >
            <input
              type="radio"
              id={optionId}
              name={groupId}
              value={opt.value}
              checked={isSelected}
              onChange={() => onChange(opt.value)}
              className={cn("h-4 w-4 accent-mint", !inlineLabel && "mt-0.5")}
            />
            {opt.description ? (
              <span>
                <span className="field-label">{opt.label}</span>
                <span className="field-hint block">{opt.description}</span>
              </span>
            ) : opt.label}
          </label>
        );
      })}
    </div>
  );
}
