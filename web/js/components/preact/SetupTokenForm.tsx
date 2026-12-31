/**
 * SetupTokenForm.tsx
 * First-run step shown on fresh installs (when /api/setup/status reports
 * setup_token_required). The operator pastes the one-time setup token printed
 * in the server log and chooses the administrator password. Completing this
 * step creates the admin account via POST /api/setup/complete.
 */

import { useState } from 'preact/hooks';
import { useI18n } from '../../i18n.ts';
import { useId } from 'preact/hooks';
import { completeSetup, SystemRequestError } from '../../api/system.ts';
import { login } from '../../api/authentication.ts';

export function SetupTokenForm({ onSetupComplete }: { onSetupComplete: () => void }) {
  const { t } = useI18n();
  const [token, setToken] = useState('');
  const [password, setPassword] = useState('');
  const [confirm, setConfirm] = useState('');
  const [submitting, setSubmitting] = useState(false);
  const [error, setError] = useState('');
  const tokenId = useId();
  const passwordId = useId();
  const confirmId = useId();

  const handleSubmit = async (event: Event) => {
    event.preventDefault();
    if (submitting) return;

    const trimmedToken = token.trim();
    if (!trimmedToken || !password) {
      setError(t('setupWizard.setupTokenMissing'));
      return;
    }
    if (password.length < 8) {
      setError(t('setupWizard.adminPasswordTooShort'));
      return;
    }
    if (password !== confirm) {
      setError(t('setupWizard.adminPasswordMismatch'));
      return;
    }

    setSubmitting(true);
    setError('');
    try {
      await completeSetup({ token: trimmedToken, password });
    } catch (err) {
      if (err instanceof SystemRequestError && err.status === 403) {
        setError(t('setupWizard.setupTokenInvalid'));
      } else if (err instanceof SystemRequestError && err.status === 503) {
        setError(t('setupWizard.setupTokenUnavailable'));
      } else {
        setError(t('setupWizard.setupFailed', { error: err instanceof Error ? err.message : String(err) }));
      }
      setSubmitting(false);
      return;
    }

    // Best effort: open a session so the rest of the wizard can load settings.
    // If this fails the wizard still proceeds; the operator can log in afterwards.
    try {
      await login({ username: 'admin', password });
    } catch {
      // Ignored: setup already completed; login can happen later.
    }
    setPassword('');
    setConfirm('');
    setToken('');
    setSubmitting(false);
    onSetupComplete();
  };

  return (
    <form onSubmit={handleSubmit} class="text-start">
      <div class="text-center mb-4">
        <div class="text-5xl mb-4" aria-hidden="true">🔑</div>
        <h2 class="text-2xl font-bold mb-3">{t('setupWizard.setupTokenTitle')}</h2>
        <p class="text-sm text-muted-foreground">
          {t('setupWizard.setupTokenIntro')}
        </p>
      </div>

      {error && (
        <div class="mb-4 rounded-lg border border-red-400 bg-red-50 dark:bg-red-900/20 text-red-800 dark:text-red-200 p-3 text-sm" role="alert">
          {error}
        </div>
      )}

      <div class="mb-4">
        <label for={tokenId} class="block text-sm font-medium mb-1">{t('setupWizard.setupTokenLabel')}</label>
        <input
          id={tokenId}
          type="text"
          autoComplete="off"
          autoCapitalize="off"
          spellcheck={false}
          class="w-full p-2 border border-input rounded bg-background text-foreground font-mono"
          placeholder={t('setupWizard.setupTokenPlaceholder')}
          value={token}
          onInput={e => setToken((e.target as HTMLInputElement).value)}
          disabled={submitting}
        />
        <p class="text-xs text-muted-foreground mt-1">{t('setupWizard.setupTokenHint')}</p>
      </div>

      <div class="mb-4">
        <label for={passwordId} class="block text-sm font-medium mb-1">{t('setupWizard.adminPasswordLabel')}</label>
        <input
          id={passwordId}
          type="password"
          autoComplete="new-password"
          class="w-full p-2 border border-input rounded bg-background text-foreground"
          value={password}
          onInput={e => setPassword((e.target as HTMLInputElement).value)}
          disabled={submitting}
        />
      </div>

      <div class="mb-6">
        <label for={confirmId} class="block text-sm font-medium mb-1">{t('setupWizard.adminPasswordConfirmLabel')}</label>
        <input
          id={confirmId}
          type="password"
          autoComplete="new-password"
          class="w-full p-2 border border-input rounded bg-background text-foreground"
          value={confirm}
          onInput={e => setConfirm((e.target as HTMLInputElement).value)}
          disabled={submitting}
        />
      </div>

      <button
        type="submit"
        disabled={submitting || !token.trim() || !password || !confirm}
        class="w-full px-6 py-2 rounded bg-primary text-primary-foreground hover:bg-primary/90 transition-colors disabled:opacity-50"
      >
        {submitting ? t('setupWizard.setupTokenSubmitting') : t('setupWizard.setupTokenSubmit')}
      </button>
    </form>
  );
}
