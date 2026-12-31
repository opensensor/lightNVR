/**
 * Camera CSV import wizard state and wire parsing.
 *
 * The server (src/web/api_handlers_streams_import.c) is authoritative; the
 * checks here are minimal shape validation so the UI can fail gracefully on
 * malformed responses. The wizard is a three-step flow:
 *   file   → pick a CSV (template available), optionally dry-run it
 *   review → dry-run results table; blocks applying when any row errored
 *   done   → apply results summary
 *
 * Import never deletes cameras; re-importing the same file changes nothing.
 */

export type ImportDryRunStatus = 'ok' | 'identical' | 'changed' | 'error';
export type ImportApplyStatus = 'inserted' | 'updated' | 'skipped' | 'failed';
export type ImportRowStatus = ImportDryRunStatus | ImportApplyStatus;

export interface ImportRow {
  /** 1-based data row index (header excluded). */
  row: number;
  name: string;
  status: ImportRowStatus;
  messages: string[];
}

export interface ImportDryRunSummary {
  rows: number;
  ok: number;
  identical: number;
  changed: number;
  error: number;
}

export interface ImportApplySummary {
  rows: number;
  inserted: number;
  updated: number;
  skipped: number;
  failed: number;
}

export interface ImportDryRunResult {
  dryRun: true;
  summary: ImportDryRunSummary;
  rows: ImportRow[];
}

export interface ImportApplyResult {
  dryRun: false;
  summary: ImportApplySummary;
  rows: ImportRow[];
}

export type ImportWizardStep = 'file' | 'review' | 'done';
export type ImportWizardBusy = 'none' | 'dry-run' | 'apply';

export interface ImportWizardState {
  step: ImportWizardStep;
  fileName: string | null;
  fileText: string | null;
  dryRun: ImportDryRunResult | null;
  applyResult: ImportApplyResult | null;
  busy: ImportWizardBusy;
  error: string | null;
}

export const initialImportWizardState: ImportWizardState = Object.freeze({
  step: 'file',
  fileName: null,
  fileText: null,
  dryRun: null,
  applyResult: null,
  busy: 'none',
  error: null,
});

export type ImportWizardAction =
  | { type: 'fileLoaded'; fileName: string; fileText: string }
  | { type: 'fileCleared' }
  | { type: 'dryRunStarted' }
  | { type: 'dryRunSucceeded'; result: ImportDryRunResult }
  | { type: 'dryRunFailed'; message: string }
  | { type: 'applyStarted' }
  | { type: 'applySucceeded'; result: ImportApplyResult }
  | { type: 'applyFailed'; message: string }
  | { type: 'backToFile' }
  | { type: 'reset' };

export function importWizardReducer(state: ImportWizardState, action: ImportWizardAction): ImportWizardState {
  switch (action.type) {
    case 'fileLoaded':
      // Loading a new file invalidates any previous dry-run/apply state.
      return { ...initialImportWizardState, fileName: action.fileName, fileText: action.fileText };
    case 'fileCleared':
      return { ...initialImportWizardState };
    case 'dryRunStarted':
      if (!state.fileText) return state;
      return { ...state, busy: 'dry-run', error: null };
    case 'dryRunSucceeded':
      return { ...state, step: 'review', dryRun: action.result, busy: 'none', error: null };
    case 'dryRunFailed':
      return { ...state, busy: 'none', error: action.message };
    case 'applyStarted':
      // The server forbids nothing here, but the wizard only applies a
      // successfully reviewed file with zero dry-run errors.
      if (!state.fileText || !state.dryRun || state.dryRun.summary.error > 0) return state;
      return { ...state, busy: 'apply', error: null };
    case 'applySucceeded':
      return { ...state, step: 'done', applyResult: action.result, busy: 'none', error: null };
    case 'applyFailed':
      return { ...state, busy: 'none', error: action.message };
    case 'backToFile':
      return { ...state, step: 'file', busy: 'none', error: null };
    case 'reset':
      return { ...initialImportWizardState };
    default:
      return state;
  }
}

/** True when the dry-run reported at least one row error. */
export function hasImportErrors(result: ImportDryRunResult | null): boolean {
  return !!result && result.summary.error > 0;
}

/** The apply button is enabled only for a clean, current dry run. */
export function canApplyImport(state: ImportWizardState): boolean {
  return state.step === 'review'
    && state.busy === 'none'
    && !!state.fileText
    && !!state.dryRun
    && state.dryRun.summary.error === 0;
}

/* ------------------------------------------------------------------ */
/* Wire parsing (minimal; the server is authoritative)                 */
/* ------------------------------------------------------------------ */

const DRY_RUN_STATUSES = new Set(['ok', 'identical', 'changed', 'error']);
const APPLY_STATUSES = new Set(['inserted', 'updated', 'skipped', 'failed']);

const asRecord = (value: unknown): Record<string, unknown> | null =>
  (typeof value === 'object' && value !== null && !Array.isArray(value))
    ? value as Record<string, unknown>
    : null;

const asCount = (value: unknown): number => {
  const n = typeof value === 'number' ? value : Number(value);
  return Number.isFinite(n) && n >= 0 ? Math.floor(n) : 0;
};

const asStringArray = (value: unknown): string[] => {
  if (!Array.isArray(value)) return [];
  return value.filter((entry): entry is string => typeof entry === 'string');
};

const parseRows = (value: unknown, allowed: Set<string>): ImportRow[] => {
  if (!Array.isArray(value)) throw new Error('import response: rows must be an array');
  return value.map((entry) => {
    const record = asRecord(entry);
    if (!record) throw new Error('import response: row must be an object');
    const row = Number(record.row);
    if (!Number.isFinite(row)) throw new Error('import response: row number missing');
    const name = typeof record.name === 'string' ? record.name : '';
    const status = typeof record.status === 'string' && allowed.has(record.status)
      ? record.status as ImportRowStatus
      : 'error';
    // Dry-run rows carry `messages: string[]`; apply rows carry `message: string`.
    const messages = asStringArray(record.messages);
    if (typeof record.message === 'string' && record.message.trim()) messages.push(record.message);
    return { row, name, status, messages };
  });
};

export function parseDryRunResponse(value: unknown): ImportDryRunResult {
  const root = asRecord(value);
  const summary = root && asRecord(root.summary);
  if (!root || !summary) throw new Error('import dry-run response is missing a summary');
  return {
    dryRun: true,
    summary: {
      rows: asCount(summary.rows),
      ok: asCount(summary.ok),
      identical: asCount(summary.identical),
      changed: asCount(summary.changed),
      error: asCount(summary.error),
    },
    rows: parseRows(root.rows ?? [], DRY_RUN_STATUSES),
  };
}

export function parseApplyResponse(value: unknown): ImportApplyResult {
  const root = asRecord(value);
  const summary = root && asRecord(root.summary);
  if (!root || !summary) throw new Error('import response is missing a summary');
  return {
    dryRun: false,
    summary: {
      rows: asCount(summary.rows),
      inserted: asCount(summary.inserted),
      updated: asCount(summary.updated),
      skipped: asCount(summary.skipped),
      failed: asCount(summary.failed),
    },
    rows: parseRows(root.rows ?? [], APPLY_STATUSES),
  };
}

/** Extract {"error": "..."} from a server error body, with a fallback. */
export function importErrorMessage(value: unknown, fallback: string): string {
  const record = asRecord(value);
  const message = record && typeof record.error === 'string' && record.error.trim()
    ? record.error.trim()
    : null;
  return message ?? fallback;
}


/**
 * Build the export URL. A selection narrows the export with ?names=a,b.
 * The server splits the raw value on commas after percent-decoding, so each
 * name is encoded individually and the join commas stay literal. Camera
 * names containing commas cannot be addressed through this parameter.
 */
export function exportCamerasUrl(includeCredentials: boolean, names?: readonly string[]): string {
  const selected = (names ?? []).map((name) => String(name).trim()).filter((name) => name.length > 0);
  const parts: string[] = [];
  if (selected.length > 0) parts.push(`names=${selected.map(encodeURIComponent).join(',')}`);
  if (includeCredentials) parts.push('include_credentials=1');
  return parts.length > 0 ? `/api/streams/export?${parts.join('&')}` : '/api/streams/export';
}
