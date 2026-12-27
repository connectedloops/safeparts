export type Lang = "en" | "ar";

export const STRINGS = {
  en: {
    appName: "Safeparts",
    tagline: "Recover critical secrets without keeping them in one place.",

    splitTab: "Split",
    combineTab: "Combine",

    theme: "Theme",
    dark: "Dark",
    light: "Light",

    language: "Language",
    english: "English",
    arabic: "العربية",
    github: "GitHub",
    discord: "Discord",
    help: "Docs",
    changelog: "Changelog",
    privacyNote:
      "Runs locally in your browser. Your secret never leaves your device.",

    splitTitle: "Split",
    combineTitle: "Combine",

    secretLabel: "Secret",
    secretPlaceholder: "Password, seed phrase, JSON…",

    kLabel: "Minimum shares to recover (k)",
    nLabel: "Total shares to create (n)",
    invalidCounts: "Use whole numbers from 2 to 255.",
    tooFewShares: "Use at least {minimum} shares.",
    encodingLabel: "Share format",
    encodingBase64url: "Letters",
    encodingMnemoWords: "Words",
    advancedLabel: "Advanced",
    passphraseLabel: "Passphrase (optional)",
    passphraseNoReset: "Can’t be reset",
    confirmPassphraseLabel: "Confirm passphrase",
    requiredPassphraseLabel: "Passphrase",
    passphraseMismatch: "Doesn’t match.",
    passphraseLineBreakError: "Paste rejected. Remove line breaks. Clearing the first field turns off protection.",
    passphraseLineBreakNotice: "Line breaks preserved. Shown as \\r or \\n, backslashes as \\\\. Clear to edit.",
    showPassphrase: "Show passphrase",
    hidePassphrase: "Hide passphrase",
    showPassphraseConfirmation: "Show passphrase confirmation",
    hidePassphraseConfirmation: "Hide passphrase confirmation",

    clearSecret: "Clear secret",
    clearPassphrase: "Clear passphrase",
    clearPassphraseConfirmation: "Clear passphrase confirmation",
    clearShare: "Clear share",
    pasteSecret: "Paste secret",
    pastePassphrase: "Paste passphrase",
    pastePassphraseConfirmation: "Paste passphrase confirmation",
    pasteShare: "Paste share",
    manualPasteShare: "Paste manually.",

    splitCta: "Split",
    combineCta: "Combine",
    working: "Working…",

    sharesTitle: "Recovery shares",
    sharesHint:
      "Keep fewer Recovery shares than the Threshold in every account, device, location, administrator domain, and transport channel.",
    shareNumber: "Recovery share",
    recoverySharesReady: "{count} Recovery shares ready.",

    sharePlaceholder: "Paste a share here…",
    addShare: "Add share",
    removeShare: "Remove",

    recoveredTitle: "Recovered secret",
    recoveredHint: "Keep this secret private.",
    recoverySuccess: "Secret recovered.",

    copy: "Copy",
    copied: "Copied",
    copyFailed: "Copy failed. Copy manually.",
    copyShare: "Copy Recovery share {number}",
    copyRecovered: "Copy recovered Secret",
    increment: "Increase",
    decrement: "Decrease",

    wasmHint: "Before using this UI, run",
    wasmCommand: "bun run build:wasm",

    errorWasmMissing: "WASM module not found. Run bun run build:wasm.",
    errorSplitFailed: "Split failed. Check your inputs and retry.",
    errorInvalidShare: "Check for incomplete shares or the wrong format.",
    errorDuplicateShare: "Replace duplicate shares.",
    errorInconsistentShares: "Use shares from the same set.",
    errorPassphraseRequired: "Enter the original passphrase. It can’t be reset.",
    errorDecryptionFailed: "Check the passphrase and shares.",
    errorUnsupportedParameters: "Unsupported settings. Use a compatible Safeparts version.",
    errorUnsupportedEncoding: "Select the original share format.",
    errorRecoveryFailed: "Recovery failed. Check the shares and retry.",
    errorRecoveredSecretNotText:
      "Not UTF-8 text. Use CLI or TUI file output to recover the exact bytes.",
    errorNotEnoughSharesOne: "Add 1 more share.",
    errorNotEnoughSharesMany: "Add {missing} more shares.",

    keyboardShortcuts: "Keyboard shortcuts",
    shortcutClose: "Close",
    shortcutGoToSplit: "Go to Split",
    shortcutGoToCombine: "Go to Combine",
    shortcutSubmitForm: "Split/Combine",
    shortcutCopyResult: "Copy recovered Secret (Combine only)",
    shortcutShowHelp: "Show shortcuts",
    shortcutShowKeytips: "Show keytips overlay",
  },
  ar: {
    appName: "Safeparts",
    tagline: "استعد أسرارك المهمة دون إبقائها في مكان واحد.",

    splitTab: "تقسيم",
    combineTab: "استعادة",

    theme: "المظهر",
    dark: "داكن",
    light: "فاتح",

    language: "اللغة",
    english: "English",
    arabic: "العربية",
    github: "GitHub",
    discord: "ديسكورد",
    help: "مساعدة",
    changelog: "سجل التغييرات",
    privacyNote: "يعمل محليا في المتصفح. الأسرار لا تغادر جهازك.",

    splitTitle: "تقسيم",
    combineTitle: "استعادة",

    secretLabel: "السر",
    secretPlaceholder: "كلمة مرور، عبارة استرداد، JSON…",

    kLabel: "الحد الأدنى للاستعادة (k)",
    nLabel: "إجمالي الحصص (n)",
    invalidCounts: "أدخل أعدادًا صحيحة من 2 إلى 255.",
    tooFewShares: "الحد الأدنى لعدد الحصص: {minimum}.",
    encodingLabel: "صيغة الحصة",
    encodingBase64url: "أحرف",
    encodingMnemoWords: "كلمات",
    advancedLabel: "متقدم",
    passphraseLabel: "عبارة مرور (اختياري)",
    passphraseNoReset: "لا يمكن إعادة تعيينها",
    confirmPassphraseLabel: "تأكيد عبارة المرور",
    requiredPassphraseLabel: "عبارة المرور",
    passphraseMismatch: "غير متطابقة.",
    passphraseLineBreakError: "رُفض اللصق. أزل فواصل الأسطر. مسح الحقل الأول يلغي الحماية.",
    passphraseLineBreakNotice: "حُفظت فواصل الأسطر كما هي. تظهر بصيغة \u2066\\r\u2069 أو \u2066\\n\u2069 والشرطة العكسية بصيغة \u2066\\\\\u2069. امسح الحقل لتعديله.",
    showPassphrase: "إظهار عبارة المرور",
    hidePassphrase: "إخفاء عبارة المرور",
    showPassphraseConfirmation: "إظهار تأكيد عبارة المرور",
    hidePassphraseConfirmation: "إخفاء تأكيد عبارة المرور",

    clearSecret: "مسح السر",
    clearPassphrase: "مسح عبارة المرور",
    clearPassphraseConfirmation: "مسح تأكيد عبارة المرور",
    clearShare: "مسح الحصة",
    pasteSecret: "لصق السر",
    pastePassphrase: "لصق عبارة المرور",
    pastePassphraseConfirmation: "لصق تأكيد عبارة المرور",
    pasteShare: "لصق الحصة",
    manualPasteShare: "الصق يدويًا.",

    splitCta: "قسم",
    combineCta: "استعادة",
    working: "جار العمل…",

    sharesTitle: "حصص الاسترداد",
    sharesHint:
      "احتفظ بعدد من حصص الاسترداد أقل من العتبة في كل حساب وجهاز وموقع ونطاق إدارة وقناة نقل.",
    shareNumber: "حصة استرداد",
    recoverySharesReady: "{count} حصص استرداد جاهزة.",

    sharePlaceholder: "الصق الحصة هنا…",
    addShare: "إضافة حصة",
    removeShare: "حذف",

    recoveredTitle: "السر المستعاد",
    recoveredHint: "حافظ على سرّيته.",
    recoverySuccess: "تمت استعادة السر.",

    copy: "نسخ",
    copied: "تم النسخ",
    copyFailed: "تعذّر النسخ. انسخ يدويًا.",
    copyShare: "نسخ حصة الاسترداد {number}",
    copyRecovered: "نسخ السر المستعاد",
    increment: "زيادة",
    decrement: "تقليل",

    wasmHint: "قبل استخدام الواجهة، شغل",
    wasmCommand: "bun run build:wasm",

    errorWasmMissing: "لم يتم العثور على WASM. شغل bun run build:wasm.",
    errorSplitFailed: "تعذّر التقسيم. راجع المدخلات وحاول مجددًا.",
    errorInvalidShare: "تحقّق من اكتمال الحصص وصيغتها.",
    errorDuplicateShare: "استبدل الحصص المكرّرة.",
    errorInconsistentShares: "استخدم حصصًا من المجموعة نفسها.",
    errorPassphraseRequired: "أدخل عبارة المرور الأصلية. لا يمكن إعادة تعيينها.",
    errorDecryptionFailed: "تحقّق من عبارة المرور والحصص.",
    errorUnsupportedParameters: "إعدادات غير مدعومة. استخدم إصدارًا متوافقًا من Safeparts.",
    errorUnsupportedEncoding: "اختر صيغة الحصص الأصلية.",
    errorRecoveryFailed: "تعذّرت الاستعادة. راجع الحصص وحاول مجددًا.",
    errorRecoveredSecretNotText:
      "السر ليس نصًا بترميز UTF-8. استخدم CLI أو TUI لاستعادة البايتات بدقة في ملف.",
    errorNotEnoughSharesOne: "أضف حصة أخرى.",
    errorNotEnoughSharesMany: "عدد الحصص المتبقية: {missing}.",

    keyboardShortcuts: "اختصارات لوحة المفاتيح",
    shortcutClose: "إغلاق",
    shortcutGoToSplit: "الذهاب للتقسيم",
    shortcutGoToCombine: "الذهاب للاستعادة",
    shortcutSubmitForm: "إرسال النموذج",
    shortcutCopyResult: "نسخ السر المستعاد (الاستعادة فقط)",
    shortcutShowHelp: "عرض الاختصارات",
    shortcutShowKeytips: "إظهار تلميحات الاختصارات",
  },
} as const;

type StringsShape = (typeof STRINGS)["en"];

export type Strings = {
  [K in keyof StringsShape]: string;
};
