import { useId } from "react";

import { cn } from "../../lib/cn";

type Encoding = "base64url" | "mnemo-words";

type EncodingOption = {
  value: Encoding;
  label: string;
  description: string;
};

type EncodingSelectorProps = {
  value: Encoding;
  onChange: (value: Encoding) => void;
  options: EncodingOption[];
  flash?: boolean;
};

export type { Encoding, EncodingOption };

export function EncodingSelector({
  value,
  onChange,
  options,
  flash,
}: EncodingSelectorProps) {
  const groupId = useId();

  return (
    <div className="mt-2 grid grid-cols-1 gap-3 sm:grid-cols-2 sm:gap-6" role="radiogroup">
      {options.map((opt) => {
        const isSelected = opt.value === value;
        const optionId = `${groupId}-${opt.value}`;

        return (
          <label
            key={opt.value}
            htmlFor={optionId}
            className={cn(
              "encoding-option",
              isSelected && "selected",
              flash && isSelected && "flash",
            )}
          >
            <input
              type="radio"
              id={optionId}
              name={groupId}
              value={opt.value}
              checked={isSelected}
              onChange={() => onChange(opt.value)}
              className="mt-0.5 h-4 w-4 accent-action"
            />
            <span>
              <span className="field-label">{opt.label}</span>
              <span className="field-hint block">{opt.description}</span>
            </span>
          </label>
        );
      })}
    </div>
  );
}
