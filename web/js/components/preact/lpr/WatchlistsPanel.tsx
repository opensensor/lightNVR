import { useEffect, useState } from 'preact/hooks';

import { useI18n } from '../../../i18n.ts';
import { ConfirmDialog } from '../common/ModalDialog.tsx';
import { showStatusMessage } from '../ToastContainer.tsx';
import {
  addWatchlistEntry,
  createWatchlist,
  deleteWatchlist,
  deleteWatchlistEntry,
  listWatchlists,
  validateWatchlistName,
  validateWatchlistPlate,
} from './lprSearch.ts';
import type {
  LprValidationError,
  LprWatchlist,
  LprWatchlistEntry,
  LprWatchlistKind,
} from '../../../types/investigation.ts';

const INPUT_CLASS = 'w-full rounded-md border border-input bg-background px-3 py-2 text-sm text-foreground '
  + 'focus:outline-none focus:ring-2 focus:ring-[hsl(var(--primary))]';
const LABEL_CLASS = 'mb-1 block text-sm font-medium';

interface SessionEntry extends LprWatchlistEntry {
  listName: string;
}

function kindBadgeClass(kind: LprWatchlistKind) {
  return kind === 'allow'
    ? 'rounded-full badge-success px-2 py-0.5 text-xs font-semibold'
    : 'rounded-full badge-danger px-2 py-0.5 text-xs font-semibold';
}

function FieldErrors({ errors, t }: { errors: LprValidationError[]; t: (key: string, params?: Record<string, unknown>) => string }) {
  if (!errors.length) return null;
  return (
    <p className="mt-1 text-xs text-red-600 dark:text-red-400">
      {errors.map((error) => t(error.key, error.params)).join(' ')}
    </p>
  );
}

export function WatchlistsPanel() {
  const { t } = useI18n();
  const [watchlists, setWatchlists] = useState<LprWatchlist[] | null>(null);
  const [loadError, setLoadError] = useState(false);
  const [name, setName] = useState('');
  const [kind, setKind] = useState<LprWatchlistKind>('deny');
  const [nameErrors, setNameErrors] = useState<LprValidationError[]>([]);
  const [creating, setCreating] = useState(false);
  const [deleteCandidate, setDeleteCandidate] = useState<LprWatchlist | null>(null);
  const [sessionEntries, setSessionEntries] = useState<SessionEntry[]>([]);
  const [entryPlate, setEntryPlate] = useState<Record<string, string>>({});
  const [entryLabel, setEntryLabel] = useState<Record<string, string>>({});
  const [entryErrors, setEntryErrors] = useState<Record<string, LprValidationError[]>>({});
  const [addingEntry, setAddingEntry] = useState<string | null>(null);

  const load = async () => {
    setLoadError(false);
    try {
      const result = await listWatchlists();
      if (result.outcome === 'ok') {
        setWatchlists(result.watchlists);
      } else if (result.outcome === 'unauthorized' || result.outcome === 'forbidden') {
        setLoadError(true);
        setWatchlists([]);
      } else {
        setLoadError(true);
        setWatchlists([]);
      }
    } catch {
      setLoadError(true);
      setWatchlists([]);
    }
  };

  useEffect(() => {
    load();
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, []);

  const handleCreate = async (event: Event) => {
    event.preventDefault();
    const errors = validateWatchlistName(name);
    setNameErrors(errors);
    if (errors.length) return;
    setCreating(true);
    try {
      const result = await createWatchlist({ name: name.trim(), kind });
      if (result.outcome === 'ok') {
        const created = result.watchlist;
        setWatchlists((current) => [...(current ?? []), {
          uuid: created.uuid,
          name: created.name,
          kind: created.kind,
          created_by: null,
          created_at: created.created_at ?? Date.now(),
          entry_count: created.entry_count ?? 0,
        }]);
        setName('');
        setKind('deny');
        setNameErrors([]);
        showStatusMessage(t('lpr.watchlists.created'), 'success');
      } else if (result.outcome === 'unauthorized') {
        showStatusMessage(t('lpr.error.searchForbidden'), 'error');
      } else {
        showStatusMessage(t('lpr.watchlists.createFailed'), 'error');
      }
    } catch {
      showStatusMessage(t('lpr.watchlists.createFailed'), 'error');
    } finally {
      setCreating(false);
    }
  };

  const handleDelete = async () => {
    const candidate = deleteCandidate;
    if (!candidate) return;
    try {
      const result = await deleteWatchlist(candidate.uuid);
      if (result.outcome === 'ok' || result.outcome === 'not_found') {
        setWatchlists((current) => (current ?? []).filter((item) => item.uuid !== candidate.uuid));
        setSessionEntries((current) => current.filter((entry) => entry.list_uuid !== candidate.uuid));
        showStatusMessage(t('lpr.watchlists.deleted'), 'success');
      } else {
        showStatusMessage(t('lpr.watchlists.deleteFailed'), 'error');
      }
    } catch {
      showStatusMessage(t('lpr.watchlists.deleteFailed'), 'error');
    }
  };

  const handleAddEntry = async (list: LprWatchlist) => {
    const plate = entryPlate[list.uuid] ?? '';
    const errors = validateWatchlistPlate(plate);
    setEntryErrors((current) => ({ ...current, [list.uuid]: errors }));
    if (errors.length) return;
    setAddingEntry(list.uuid);
    try {
      const result = await addWatchlistEntry(list.uuid, { plate, label: entryLabel[list.uuid] });
      if (result.outcome === 'ok') {
        setSessionEntries((current) => [
          ...current,
          { ...result.entry, listName: list.name },
        ]);
        setWatchlists((current) => (current ?? []).map((item) => (
          item.uuid === list.uuid ? { ...item, entry_count: item.entry_count + 1 } : item
        )));
        setEntryPlate((current) => ({ ...current, [list.uuid]: '' }));
        setEntryLabel((current) => ({ ...current, [list.uuid]: '' }));
        showStatusMessage(t('lpr.watchlists.added'), 'success');
      } else if (result.outcome === 'conflict') {
        setEntryErrors((current) => ({ ...current, [list.uuid]: [{ field: 'plate', key: 'lpr.watchlists.duplicate' }] }));
      } else if (result.outcome === 'invalid') {
        setEntryErrors((current) => ({ ...current, [list.uuid]: [{ field: 'plate', key: 'lpr.validation.plateAscii' }] }));
      } else {
        showStatusMessage(t('lpr.watchlists.addFailed'), 'error');
      }
    } catch {
      showStatusMessage(t('lpr.watchlists.addFailed'), 'error');
    } finally {
      setAddingEntry(null);
    }
  };

  const handleRemoveEntry = async (entry: SessionEntry) => {
    try {
      const result = await deleteWatchlistEntry(entry.list_uuid, entry.uuid);
      if (result.outcome === 'ok' || result.outcome === 'not_found') {
        setSessionEntries((current) => current.filter((item) => item.uuid !== entry.uuid));
        setWatchlists((current) => (current ?? []).map((item) => (
          item.uuid === entry.list_uuid
            ? { ...item, entry_count: Math.max(0, item.entry_count - 1) }
            : item
        )));
        showStatusMessage(t('lpr.watchlists.removed'), 'success');
      } else {
        showStatusMessage(t('lpr.watchlists.removeFailed'), 'error');
      }
    } catch {
      showStatusMessage(t('lpr.watchlists.removeFailed'), 'error');
    }
  };

  const sessionEntriesFor = (listUuid: string) =>
    sessionEntries.filter((entry) => entry.list_uuid === listUuid);

  return (
    <div className="space-y-6">
      <p className="text-sm text-muted-foreground">{t('lpr.watchlists.description')}</p>

      <form
        className="grid gap-4 rounded-lg border border-border bg-card p-4 text-card-foreground md:grid-cols-3"
        onSubmit={handleCreate}
        aria-label={t('lpr.watchlists.create')}
      >
        <div className="md:col-span-2">
          <label htmlFor="watchlist-name" className="block">
            <span className={LABEL_CLASS}>{t('lpr.watchlists.name')}</span>
            <input
              id="watchlist-name"
              type="text"
              className={INPUT_CLASS}
              value={name}
              onInput={(event) => setName((event.currentTarget as HTMLInputElement).value)}
              placeholder={t('lpr.watchlists.namePlaceholder')}
              autoComplete="off"
              aria-invalid={nameErrors.length > 0}
              aria-describedby={nameErrors.length ? 'watchlist-name-error' : undefined}
            />
          </label>
          {nameErrors.length > 0 && (
            <p id="watchlist-name-error" className="mt-1 text-xs text-red-600 dark:text-red-400">
              {nameErrors.map((error) => t(error.key, error.params)).join(' ')}
            </p>
          )}
        </div>

        <fieldset>
          <legend className={LABEL_CLASS}>{t('lpr.watchlists.kind')}</legend>
          <div className="flex gap-4 pt-2 text-sm">
            {(['deny', 'allow'] as const).map((value) => (
              <label key={value} htmlFor={`watchlist-kind-${value}`} className="inline-flex items-center gap-2">
                <input
                  id={`watchlist-kind-${value}`}
                  type="radio"
                  name="watchlist-kind"
                  value={value}
                  checked={kind === value}
                  onChange={() => setKind(value)}
                />
                <span>{t(value === 'allow' ? 'lpr.watchlists.kindAllow' : 'lpr.watchlists.kindDeny')}</span>
              </label>
            ))}
          </div>
          <p className="mt-1 text-xs text-muted-foreground">{t('lpr.watchlists.kindHint')}</p>
        </fieldset>

        <div className="flex items-end md:col-span-3">
          <button type="submit" className="btn-primary" disabled={creating}>
            {t('lpr.watchlists.create')}
          </button>
        </div>
      </form>

      {loadError && (
        <div role="alert" className="rounded-md border border-red-300 bg-red-50 p-3 text-sm text-red-800 dark:border-red-800 dark:bg-red-900/20 dark:text-red-300">
          <p>{t('lpr.watchlists.loadError')}</p>
          <button type="button" className="btn-secondary mt-2" onClick={() => load()}>
            {t('lpr.watchlists.retry')}
          </button>
        </div>
      )}

      {watchlists === null && !loadError && (
        <p className="text-sm text-muted-foreground">{t('lpr.watchlists.loading')}</p>
      )}

      {watchlists !== null && watchlists.length === 0 && !loadError && (
        <div className="rounded-lg border border-dashed border-border p-6 text-center">
          <p className="font-medium">{t('lpr.watchlists.emptyTitle')}</p>
          <p className="mt-1 text-sm text-muted-foreground">{t('lpr.watchlists.emptyBody')}</p>
        </div>
      )}

      {watchlists !== null && watchlists.length > 0 && (
        <ul className="space-y-4">
          {watchlists.map((list) => {
            const rowErrors = entryErrors[list.uuid] ?? [];
            const entries = sessionEntriesFor(list.uuid);
            return (
              <li key={list.uuid} className="rounded-lg border border-border bg-card p-4 text-card-foreground">
                <div className="flex flex-wrap items-start justify-between gap-3">
                  <div>
                    <div className="flex items-center gap-2">
                      <h3 className="font-semibold">{list.name}</h3>
                      <span className={kindBadgeClass(list.kind)}>
                        {t(list.kind === 'allow' ? 'lpr.watchlists.kindAllow' : 'lpr.watchlists.kindDeny')}
                      </span>
                    </div>
                    <p className="mt-1 text-sm text-muted-foreground">
                      {t('lpr.watchlists.entries', { count: list.entry_count })}
                    </p>
                  </div>
                  <button
                    type="button"
                    className="btn-danger text-xs"
                    onClick={() => setDeleteCandidate(list)}
                    aria-label={`${t('common.delete')}: ${list.name}`}
                  >
                    {t('common.delete')}
                  </button>
                </div>

                <div className="mt-4 border-t border-border pt-4">
                  <p className="mb-2 text-sm font-medium">{t('lpr.watchlists.addPlate')}</p>
                  <div className="flex flex-wrap items-end gap-2">
                    <div className="min-w-40 flex-1">
                      <label htmlFor={`watchlist-plate-${list.uuid}`} className="sr-only">{t('lpr.plate')}</label>
                      <input
                        id={`watchlist-plate-${list.uuid}`}
                        type="text"
                        className={`${INPUT_CLASS} font-mono uppercase`}
                        value={entryPlate[list.uuid] ?? ''}
                        onInput={(event) => setEntryPlate((current) => ({ ...current, [list.uuid]: (event.currentTarget as HTMLInputElement).value }))}
                        placeholder={t('lpr.plate')}
                        autoComplete="off"
                        // @ts-expect-error Preact types only `spellcheck`.
                        spellCheck={false}
                        aria-invalid={rowErrors.length > 0}
                        aria-label={t('lpr.plate')}
                      />
                    </div>
                    <div className="min-w-40 flex-1">
                      <label htmlFor={`watchlist-label-${list.uuid}`} className="sr-only">{t('lpr.watchlists.label')}</label>
                      <input
                        id={`watchlist-label-${list.uuid}`}
                        type="text"
                        className={INPUT_CLASS}
                        value={entryLabel[list.uuid] ?? ''}
                        onInput={(event) => setEntryLabel((current) => ({ ...current, [list.uuid]: (event.currentTarget as HTMLInputElement).value }))}
                        placeholder={t('lpr.watchlists.label')}
                        autoComplete="off"
                        maxLength={128}
                        aria-label={t('lpr.watchlists.label')}
                      />
                    </div>
                    <button
                      type="button"
                      className="btn-secondary"
                      disabled={addingEntry === list.uuid}
                      onClick={() => handleAddEntry(list)}
                    >
                      {t('lpr.watchlists.add')}
                    </button>
                  </div>
                  <p className="mt-1 text-xs text-muted-foreground">{t('lpr.watchlists.plateHint')}</p>
                  <FieldErrors errors={rowErrors} t={t} />

                  {entries.length > 0 && (
                    <div className="mt-3">
                      <p className="text-xs font-medium text-muted-foreground">{t('lpr.watchlists.sessionEntries')}</p>
                      <ul className="mt-1 space-y-1">
                        {entries.map((entry) => (
                          <li key={entry.uuid} className="flex items-center justify-between gap-2 rounded border border-border px-2 py-1 text-xs">
                            <span className="font-mono text-muted-foreground" title={entry.fingerprint} aria-label={t('lpr.watchlists.fingerprint')}>
                              {entry.fingerprint.slice(0, 16)}…{entry.label ? ` · ${entry.label}` : ''}
                            </span>
                            <button
                              type="button"
                              className="btn-secondary px-2 py-0.5 text-xs"
                              onClick={() => handleRemoveEntry(entry)}
                              aria-label={t('lpr.watchlists.removeEntry')}
                            >
                              {t('lpr.watchlists.removeEntry')}
                            </button>
                          </li>
                        ))}
                      </ul>
                    </div>
                  )}
                </div>
              </li>
            );
          })}
        </ul>
      )}

      <p className="text-xs text-muted-foreground">{t('lpr.watchlists.listingLimitation')}</p>

      <ConfirmDialog
        isOpen={Boolean(deleteCandidate)}
        onClose={() => setDeleteCandidate(null)}
        onConfirm={handleDelete}
        title={t('lpr.watchlists.deleteTitle')}
        message={t('lpr.watchlists.deleteMessage', { name: deleteCandidate?.name || '' })}
        confirmLabel={t('common.delete')}
        cancelLabel={t('common.cancel')}
        variant="danger"
      />
    </div>
  );
}
