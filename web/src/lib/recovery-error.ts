import type { Strings } from '../i18n'

export type RecoveryFeedback = { key: keyof Strings; missing?: number }

// Store only a translation key and validated count, never exception text.
export function recoveryFeedback(error: unknown): RecoveryFeedback {
  const fallback = { key: 'errorRecoveryFailed' } as const
  if (typeof error !== 'object' || error === null || !('code' in error)) return fallback
  switch (error.code) {
    case 'invalid_share': return { key: 'errorInvalidShare' }
    case 'insufficient_shares': {
      if (!('required' in error) || !('provided' in error)) return fallback
      const { required, provided } = error
      if (typeof required !== 'number' || typeof provided !== 'number' ||
          !Number.isInteger(required) || !Number.isInteger(provided) ||
          required < 1 || required > 255 || provided < 0 || provided >= required) return fallback
      const missing = required - provided
      return {
        key: missing === 1 ? 'errorNotEnoughSharesOne' : 'errorNotEnoughSharesMany',
        missing,
      }
    }
    case 'duplicate_share': return { key: 'errorDuplicateShare' }
    case 'inconsistent_shares': return { key: 'errorInconsistentShares' }
    case 'passphrase_required': return { key: 'errorPassphraseRequired' }
    case 'decryption_failed': return { key: 'errorDecryptionFailed' }
    case 'unsupported_parameters': return { key: 'errorUnsupportedParameters' }
    case 'unsupported_encoding': return { key: 'errorUnsupportedEncoding' }
    default: return fallback
  }
}
