/**
 * SetupTokenForm.tsx
 * Shown when /api/setup/status reports setup_token_required: as the first-run
 * step on fresh installs, and from the login page (`recovery`) when accounts
 * exist but no administrator does. The operator pastes the one-time setup token
 * printed in the server log and chooses the administrator password. Completing
 * this step creates the admin account via POST /api/setup/complete.
 */

import { useEffect, useId, useRef, useState } from 'preact/hooks';
import { useI18n } from '../../i18n.ts';
import { completeSetup, SystemRequestError } from '../../api/system.ts';
import { login } from '../../api/authentication.ts';

export function SetupTokenForm({ onSetupComplete, onBack, pendingLogout }: {
  onSetupComplete: () => void;
  onBack?: () => void;
  pendingLogout?: Promise<unknown> | null;
}) {
  const recovery = Boolean(onBack);
  const { t } = useI18n();
  const [token, setToken] = useState('');
  const [password, setPassword] = useState('');
  const [confirm, setConfirm] = useState('');
  const [submitting, setSubmitting] = useState(false);
  const [error, setError] = useState('');
  const [needsLogin, setNeedsLogin] = useState(false);
  const alertRef = useRef<HTMLDivElement>(null);
  const loginRef = useRef<HTMLAnchorElement>(null);
  useEffect(() => {
    if (error) alertRef.current?.focus();
    if (needsLogin) loginRef.current?.focus();
  }, [error, needsLogin]);
  const tokenHintId = useId();
  const tokenId = useId();
  const usernameId = useId();
  const passwordId = useId();
  const passwordHintId = useId();
  const confirmId = useId();

  const bytes = new TextEncoder().encode(password).length;
  const handleSubmit = async (event: Event) => {
    event.preventDefault();
    if (submitting) return;

    // Log viewers wrap long lines, so a pasted token may contain whitespace.
    const trimmedToken = token.replace(/\s+/g, '').toLowerCase();
    if (!trimmedToken || !password) {
      setError(t('setupWizard.setupTokenMissing'));
      return;
    }
    if (bytes < 8 || bytes > 63) {
      setError(t('setupWizard.adminPasswordLength'));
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
      } else if (err instanceof SystemRequestError && err.status === 400) {
        // Length was checked above, so the server refused a well-known password.
        setError(t('setupWizard.adminPasswordCommon'));
      } else {
        setError(t('setupWizard.setupFailed', { error: err instanceof Error ? err.message : String(err) }));
      }
      setSubmitting(false);
      return;
    }

    // The account already exists. Never ask for the consumed token again.
    setPassword('');
    setConfirm('');
    setToken('');
    let authenticated = false;
    try {
      await pendingLogout;
      const result = await login({ username: 'admin', password });
      authenticated = result.kind === 'authenticated';
    } catch {
      // Network errors and MFA both require a manual sign-in.
    }
    if (authenticated) onSetupComplete();
    else setNeedsLogin(true);
  };

  if (needsLogin) {
    return (
      <div class="text-center">
        <p role="status" class="mb-4">{t('setupWizard.signInAfterSetup')}</p>
        <a ref={loginRef} href="/login.html" class="btn btn-primary">{t('login.signIn')}</a>
      </div>
    );
  }

  return (
    <form onSubmit={handleSubmit} onInput={() => setError('')} class="text-start">
      <div class="text-center sm:mb-4">
        <div class="hidden sm:block text-5xl mb-4" aria-hidden="true">🔑</div>
        <h2 class="text-xl sm:text-2xl font-bold mb-3">{t(recovery ? 'setupWizard.recoveryTitle' : 'setupWizard.setupTokenTitle')}</h2>
        <p class="text-sm text-muted-foreground">
          {t(recovery ? 'setupWizard.recoveryIntro' : 'setupWizard.setupTokenIntro')}
        </p>
      </div>

      {error && (
        <div class="mb-4 rounded-lg border border-red-400 bg-red-50 dark:bg-red-900/20 text-red-800 dark:text-red-200 p-3 text-sm" ref={alertRef} tabIndex={-1} role="alert">
          {error}
        </div>
      )}

      <div class="sm:mb-4">
        <label for={tokenId} class="flex items-end sm:items-center text-sm font-medium mb-1">{t('setupWizard.setupTokenLabel')}</label>
        <input
          id={tokenId}
          aria-describedby={tokenHintId}
          type="text"
          autoComplete="off"
          autoCapitalize="off"
          spellcheck={false}
          class="w-full p-2 border border-input rounded bg-background text-foreground font-mono text-ellipsis placeholder:text-xs placeholder:font-sans"
          placeholder={t('setupWizard.setupTokenPlaceholder')}
          value={token}
          onInput={e => setToken((e.target as HTMLInputElement).value)}
          required
          disabled={submitting}
        />
        <p id={tokenHintId} class="text-xs text-muted-foreground mt-1">{t('setupWizard.setupTokenHint')}</p>
      </div>

      {/* Read-only so password managers save the new password under the right account. */}
      <div class="sm:mb-4">
        <label for={usernameId} class="flex items-end sm:items-center text-sm font-medium mb-1">{t('login.username')}</label>
        <input
          id={usernameId}
          type="text"
          autoComplete="username"
          class="w-full p-2 border border-input rounded bg-background text-foreground"
          value="admin"
          readOnly
        />
      </div>

      <div class="sm:mb-4">
        <label for={passwordId} class="flex items-end sm:items-center text-sm font-medium mb-1">{t('setupWizard.adminPasswordLabel')}</label>
        <input
          id={passwordId}
          type="password"
          autoComplete="new-password"
          aria-describedby={passwordHintId}
          class="w-full p-2 border border-input rounded bg-background text-foreground"
          value={password}
          onInput={e => setPassword((e.target as HTMLInputElement).value)}
          required
          disabled={submitting}
        />
        <div id={passwordHintId} class="text-xs text-muted-foreground mt-1">
          <p>{t('setupWizard.adminPasswordHint')}</p>
          <p class="flex justify-between gap-2">
            {t('setupWizard.adminPasswordLength')}
            <bdi class="tabular-nums">{bytes}/63</bdi>
          </p>
        </div>
      </div>

      <div class="mb-6">
        <label for={confirmId} class="flex items-end sm:items-center text-sm font-medium mb-1">{t('setupWizard.adminPasswordConfirmLabel')}</label>
        <input
          id={confirmId}
          type="password"
          autoComplete="new-password"
          class="w-full p-2 border border-input rounded bg-background text-foreground"
          value={confirm}
          onInput={e => setConfirm((e.target as HTMLInputElement).value)}
          required
          disabled={submitting}
        />
      </div>

      <button
        type="submit"
        disabled={submitting || !token.trim() || !password || !confirm}
        class="w-full px-3 sm:px-6 py-2 rounded bg-primary text-primary-foreground hover:bg-primary/90 transition-colors disabled:opacity-50"
      >
        {submitting ? t('setupWizard.setupTokenSubmitting') : t('setupWizard.setupTokenSubmit')}
      </button>
      {onBack && (
        <div class="mt-4 text-center">
          <button type="button" disabled={submitting} class="text-sm text-muted-foreground hover:underline" onClick={onBack}>
            {t('login.backToLogin')}
          </button>
        </div>
      )}
    </form>
  );
}
