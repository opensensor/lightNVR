/**
 * LightNVR Web Interface Stream Import Wizard
 * Three-step CSV camera import: template download → validate (dry run) → apply.
 * The server is authoritative; this component only renders its verdicts.
 */

import { useReducer, useRef } from 'preact/hooks';
import { useI18n } from '../../i18n.ts';
import { useEscapeKey } from '../../hooks/useEscapeKey.ts';
import {
  applyImport,
  dryRunImport,
  getImportTemplate,
} from '../../api/streams.ts';
import {
  canApplyImport,
  hasImportErrors,
  importWizardReducer,
  initialImportWizardState,
} from '../../utils/streamImport.ts';
import type { ImportRow } from '../../utils/streamImport.ts';

export interface StreamImportWizardProps {
  onClose: () => void;
  /** Called after a successful apply so the parent can refresh stream lists. */
  onApplied?: () => void;
}

const STATUS_KEYS: Record<string, string> = {
  ok: 'streams.importStatusOk',
  identical: 'streams.importStatusIdentical',
  changed: 'streams.importStatusChanged',
  error: 'streams.importStatusError',
  inserted: 'streams.importStatusInserted',
  updated: 'streams.importStatusUpdated',
  skipped: 'streams.importStatusSkipped',
  failed: 'streams.importStatusFailed',
};

const STATUS_CLASSES: Record<string, string> = {
  ok: 'text-green-600 dark:text-green-400',
  identical: 'text-muted-foreground',
  changed: 'text-amber-600 dark:text-amber-400',
  error: 'text-red-600 dark:text-red-400',
  inserted: 'text-green-600 dark:text-green-400',
  updated: 'text-blue-600 dark:text-blue-400',
  skipped: 'text-muted-foreground',
  failed: 'text-red-600 dark:text-red-400',
};

function RowTable({ rows }: { rows: ImportRow[] }) {
  const { t } = useI18n();
  if (rows.length === 0) {
    return <p className="text-sm text-muted-foreground">{t('streams.importNoRows')}</p>;
  }
  return (
    <div className="overflow-auto max-h-64 border border-border rounded">
      <table className="min-w-full divide-y divide-border text-sm">
        <thead className="bg-muted">
          <tr>
            <th className="px-3 py-2 text-start font-medium text-muted-foreground">{t('streams.importRow')}</th>
            <th className="px-3 py-2 text-start font-medium text-muted-foreground">{t('streams.importName')}</th>
            <th className="px-3 py-2 text-start font-medium text-muted-foreground">{t('streams.importStatus')}</th>
            <th className="px-3 py-2 text-start font-medium text-muted-foreground">{t('streams.importMessages')}</th>
          </tr>
        </thead>
        <tbody className="divide-y divide-border">
          {rows.map((row) => {
            const statusKey = STATUS_KEYS[row.status];
            return (
            <tr key={`${row.row}-${row.name}`}>
              <td className="px-3 py-1.5 tabular-nums">{row.row}</td>
              <td className="px-3 py-1.5 font-mono">{row.name}</td>
              <td className={`px-3 py-1.5 font-medium ${STATUS_CLASSES[row.status] ?? ''}`}>
                {statusKey ? t(statusKey) : row.status}
              </td>
              <td className="px-3 py-1.5 text-muted-foreground">{row.messages.join('; ')}</td>
            </tr>
            );
          })}
        </tbody>
      </table>
    </div>
  );
}

export function StreamImportWizard({ onClose, onApplied }: StreamImportWizardProps) {
  const { t } = useI18n();
  const [state, dispatch] = useReducer(importWizardReducer, initialImportWizardState);
  const fileInputRef = useRef<HTMLInputElement>(null);
  useEscapeKey(() => { if (state.busy === 'none') onClose(); });

  const busy = state.busy !== 'none';

  const handleFileChange = (event: Event) => {
    const input = event.target as HTMLInputElement;
    const file = input.files?.[0];
    if (!file) return;
    const reader = new FileReader();
    reader.onload = () => {
      dispatch({ type: 'fileLoaded', fileName: file.name, fileText: String(reader.result ?? '') });
    };
    reader.onerror = () => {
      dispatch({ type: 'dryRunFailed', message: t('streams.importReadFailed') });
    };
    reader.readAsText(file);
  };

  const runDryRun = async () => {
    if (!state.fileText) return;
    dispatch({ type: 'dryRunStarted' });
    try {
      const result = await dryRunImport(state.fileText);
      dispatch({ type: 'dryRunSucceeded', result });
    } catch (error) {
      dispatch({ type: 'dryRunFailed', message: error instanceof Error ? error.message : String(error) });
    }
  };

  const runApply = async () => {
    if (!state.fileText) return;
    dispatch({ type: 'applyStarted' });
    try {
      const result = await applyImport(state.fileText);
      dispatch({ type: 'applySucceeded', result });
      onApplied?.();
    } catch (error) {
      dispatch({ type: 'applyFailed', message: error instanceof Error ? error.message : String(error) });
    }
  };

  const clearFile = () => {
    if (fileInputRef.current) fileInputRef.current.value = '';
    dispatch({ type: 'fileCleared' });
  };

  return (
    <div className="app-modal-overlay fixed inset-0 bg-black bg-opacity-50 flex items-center justify-center transition-opacity duration-300" role="presentation">
      <div
        className="bg-card text-card-foreground rounded-lg shadow-xl max-w-2xl w-full max-h-[90vh] overflow-y-auto"
        role="dialog"
        aria-modal="true"
        aria-labelledby="stream-import-wizard-title"
      >
        <div className="flex justify-between items-center p-4 border-b border-border">
          <h3 id="stream-import-wizard-title" className="text-lg font-medium">{t('streams.importWizardTitle')}</h3>
          {!busy && (
            <button type="button" className="text-2xl cursor-pointer border-none bg-transparent" aria-label={t('common.close')} onClick={onClose}>×</button>
          )}
        </div>

        <div className="p-4 space-y-4">
          {state.step === 'file' && (
            <>
              <p className="text-sm text-muted-foreground">{t('streams.importStep1Description')}</p>
              <a
                className="btn-secondary inline-flex items-center"
                href={getImportTemplate()}
                download="lightnvr-cameras-template.csv"
              >
                {t('streams.importDownloadTemplate')}
              </a>
              <div>
                <label htmlFor="stream-import-file" className="block text-sm font-medium mb-1">{t('streams.importChooseFile')}</label>
                <input
                  id="stream-import-file"
                  ref={fileInputRef}
                  type="file"
                  accept=".csv,text/csv"
                  className="block text-sm text-foreground file:me-3 file:px-3 file:py-1.5 file:rounded file:border file:border-input file:bg-background file:text-foreground"
                  onChange={handleFileChange}
                  disabled={busy}
                />
                {state.fileName && (
                  <p className="mt-2 text-sm text-muted-foreground">
                    {t('streams.importFileSelected', { fileName: state.fileName })}
                    <button type="button" className="ms-2 underline" onClick={clearFile} disabled={busy}>{t('common.clear')}</button>
                  </p>
                )}
              </div>
              {state.error && (
                <div role="alert" className="rounded-md border border-destructive p-3 text-sm text-destructive">
                  {t('streams.importDryRunFailed', { message: state.error })}
                </div>
              )}
              <div className="flex justify-end">
                <button
                  type="button"
                  className="btn-primary"
                  disabled={!state.fileText || busy}
                  onClick={runDryRun}
                >
                  {state.busy === 'dry-run' ? t('streams.importValidating') : t('streams.importValidate')}
                </button>
              </div>
            </>
          )}

          {state.step === 'review' && state.dryRun && (
            <>
              <p className="text-sm text-muted-foreground">{t('streams.importStep2Description')}</p>
              <p className="text-sm font-medium">
                {t('streams.importDryRunSummary', {
                  rows: state.dryRun.summary.rows,
                  ok: state.dryRun.summary.ok,
                  identical: state.dryRun.summary.identical,
                  changed: state.dryRun.summary.changed,
                  error: state.dryRun.summary.error,
                })}
              </p>
              {hasImportErrors(state.dryRun) ? (
                <div role="alert" className="rounded-md border border-destructive p-3 text-sm text-destructive">
                  {t('streams.importErrorsFound')}
                </div>
              ) : (
                <p className="text-sm text-muted-foreground">{t('streams.importNeverDeletes')}</p>
              )}
              <RowTable rows={state.dryRun.rows} />
              {state.error && (
                <div role="alert" className="rounded-md border border-destructive p-3 text-sm text-destructive">
                  {t('streams.importApplyFailed', { message: state.error })}
                </div>
              )}
              <div className="flex justify-between">
                <button type="button" className="btn-secondary" onClick={() => dispatch({ type: 'backToFile' })} disabled={busy}>
                  {t('streams.importBack')}
                </button>
                <button
                  type="button"
                  className="btn-primary"
                  disabled={!canApplyImport(state)}
                  onClick={runApply}
                >
                  {state.busy === 'apply' ? t('streams.importApplying') : t('streams.importApply')}
                </button>
              </div>
            </>
          )}

          {state.step === 'done' && state.applyResult && (
            <>
              <div className="rounded-md border border-border p-3">
                <h4 className="font-medium mb-2">{t('streams.importDoneTitle')}</h4>
                <p className="text-sm">
                  {t('streams.importApplySummary', {
                    inserted: state.applyResult.summary.inserted,
                    updated: state.applyResult.summary.updated,
                    skipped: state.applyResult.summary.skipped,
                    failed: state.applyResult.summary.failed,
                  })}
                </p>
              </div>
              <RowTable rows={state.applyResult.rows} />
              <p className="text-sm text-muted-foreground">{t('streams.importNeverDeletes')}</p>
              <div className="flex justify-end">
                <button type="button" className="btn-primary" onClick={onClose}>{t('common.close')}</button>
              </div>
            </>
          )}
        </div>
      </div>
    </div>
  );
}
