import { useId } from "react";

import type { Strings } from "../../i18n";
import { cn } from "../../lib/cn";

export type Encoding = "base64url" | "mnemo-words";

type EncodingSelectorProps = {
  strings: Strings;
  value: Encoding;
  onChange: (value: Encoding) => void;
  flash?: boolean;
};

export function EncodingSelector({
  strings,
  value,
  onChange,
  flash,
}: EncodingSelectorProps) {
  const groupId = useId();
  const options = [
    { value: "mnemo-words", label: strings.encodingMnemoWords },
    { value: "base64url", label: strings.encodingBase64url },
  ] as const;

  return (
    <div
      role="radiogroup"
      aria-labelledby={groupId}
      className="flex flex-wrap items-center gap-x-3 text-sm text-muted"
    >
      <span id={groupId}>{strings.encodingLabel}</span>
      {options.map((opt) => {
        const isSelected = opt.value === value;
        const optionId = `${groupId}-${opt.value}`;

        return (
          <label
            key={opt.value}
            htmlFor={optionId}
            className={cn(
              "flex min-h-11 cursor-pointer items-center gap-1.5 rounded-md hover:text-ink",
              isSelected && "text-ink",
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
              className="h-4 w-4 accent-mint"
            />
            {opt.label}
          </label>
        );
      })}
    </div>
  );
}
