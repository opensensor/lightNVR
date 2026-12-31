import {
  canApplyImport,
  exportCamerasUrl,
  hasImportErrors,
  importWizardReducer,
  initialImportWizardState,
  parseApplyResponse,
  parseDryRunResponse,
  importErrorMessage,
} from '../js/utils/streamImport.ts';

const dryRunPayload = {
  dry_run: true,
  summary: { rows: 3, ok: 1, identical: 1, changed: 0, error: 1 },
  rows: [
    { row: 1, name: 'cam-a', status: 'ok', messages: [] },
    { row: 2, name: 'cam-b', status: 'identical', messages: [] },
    { row: 3, name: 'cam-c', status: 'error', messages: ['url is required', 'name is duplicated'] },
  ],
};

const applyPayload = {
  dry_run: false,
  summary: { rows: 2, inserted: 1, updated: 1, skipped: 0, failed: 0 },
  rows: [
    { row: 1, name: 'cam-a', status: 'inserted', message: '' },
    { row: 2, name: 'cam-b', status: 'updated', message: 'url changed' },
  ],
};

describe('parseDryRunResponse', () => {
  test('parses a well-formed payload and normalizes rows', () => {
    const result = parseDryRunResponse(dryRunPayload);
    expect(result.dryRun).toBe(true);
    expect(result.summary).toEqual({ rows: 3, ok: 1, identical: 1, changed: 0, error: 1 });
    expect(result.rows).toHaveLength(3);
    expect(result.rows[2]).toEqual({ row: 3, name: 'cam-c', status: 'error', messages: ['url is required', 'name is duplicated'] });
  });

  test('rejects payloads without a summary', () => {
    expect(() => parseDryRunResponse({ rows: [] })).toThrow(/summary/);
    expect(() => parseDryRunResponse(null)).toThrow(/summary/);
    expect(() => parseDryRunResponse('nope')).toThrow(/summary/);
  });

  test('rejects non-array rows and tolerates unknown statuses as error', () => {
    expect(() => parseDryRunResponse({ summary: {}, rows: 'nope' })).toThrow(/rows/);
    const parsed = parseDryRunResponse({
      summary: {},
      rows: [{ row: 1, name: 'x', status: 'weird', messages: 'not-an-array' }],
    });
    expect(parsed.rows[0]?.status).toBe('error');
    expect(parsed.rows[0]?.messages).toEqual([]);
  });
});

describe('parseApplyResponse', () => {
  test('parses apply results and folds message into messages array', () => {
    const result = parseApplyResponse(applyPayload);
    expect(result.summary).toEqual({ rows: 2, inserted: 1, updated: 1, skipped: 0, failed: 0 });
    expect(result.rows[0]).toEqual({ row: 1, name: 'cam-a', status: 'inserted', messages: [] });
    expect(result.rows[1]).toEqual({ row: 2, name: 'cam-b', status: 'updated', messages: ['url changed'] });
  });
});

describe('import wizard reducer', () => {
  const fileState = importWizardReducer(initialImportWizardState, {
    type: 'fileLoaded',
    fileName: 'cameras.csv',
    fileText: 'name,url\ncam-a,rtsp://x\n',
  });

  test('fileLoaded resets prior results and stores the file', () => {
    expect(fileState.step).toBe('file');
    expect(fileState.fileText).toContain('cam-a');
    expect(fileState.dryRun).toBeNull();
  });

  test('dry run success moves to review step', () => {
    const dry = importWizardReducer(
      { ...fileState, busy: 'dry-run' },
      { type: 'dryRunSucceeded', result: parseDryRunResponse({ ...dryRunPayload, summary: { rows: 1, ok: 1, identical: 0, changed: 0, error: 0 }, rows: [] }) },
    );
    expect(dry.step).toBe('review');
    expect(dry.busy).toBe('none');
    expect(canApplyImport(dry)).toBe(true);
  });

  test('cannot apply when dry run reports errors', () => {
    const reviewed = importWizardReducer(
      { ...fileState, busy: 'dry-run' },
      { type: 'dryRunSucceeded', result: parseDryRunResponse(dryRunPayload) },
    );
    expect(reviewed.step).toBe('review');
    expect(hasImportErrors(reviewed.dryRun)).toBe(true);
    expect(canApplyImport(reviewed)).toBe(false);
    const attempted = importWizardReducer(reviewed, { type: 'applyStarted' });
    expect(attempted.busy).toBe('none');
  });

  test('dry-run failure keeps the file and surfaces the message', () => {
    const failed = importWizardReducer({ ...fileState, busy: 'dry-run' }, { type: 'dryRunFailed', message: 'bad csv' });
    expect(failed.step).toBe('file');
    expect(failed.error).toBe('bad csv');
    expect(failed.busy).toBe('none');
    expect(failed.fileText).not.toBeNull();
  });

  test('apply success moves to done and records results', () => {
    const reviewed = importWizardReducer(
      { ...fileState, busy: 'dry-run' },
      { type: 'dryRunSucceeded', result: parseDryRunResponse({ ...dryRunPayload, summary: { rows: 1, ok: 1, identical: 0, changed: 0, error: 0 }, rows: [] }) },
    );
    const applying = importWizardReducer(reviewed, { type: 'applyStarted' });
    expect(applying.busy).toBe('apply');
    const done = importWizardReducer(
      applying,
      { type: 'applySucceeded', result: parseApplyResponse(applyPayload) },
    );
    expect(done.step).toBe('done');
    expect(done.applyResult?.summary.inserted).toBe(1);
  });

  test('reset returns to the initial state', () => {
    const fileLoaded = importWizardReducer(initialImportWizardState, {
      type: 'fileLoaded', fileName: 'a.csv', fileText: 'x',
    });
    expect(importWizardReducer(fileLoaded, { type: 'reset' })).toEqual(initialImportWizardState);
  });
});

describe('exportCamerasUrl', () => {
  test('no selection exports everything', () => {
    expect(exportCamerasUrl(false)).toBe('/api/streams/export');
  });
  test('credentials flag and names are encoded', () => {
    expect(exportCamerasUrl(true, ['front door', 'cam,2'])).toBe(
      '/api/streams/export?names=front%20door,cam%2C2&include_credentials=1',
    );
  });
  test('blank names are dropped', () => {
    expect(exportCamerasUrl(false, ['', '  ', 'cam-a'])).toBe('/api/streams/export?names=cam-a');
  });
});

describe('importErrorMessage', () => {
  test('prefers the server error field', () => {
    expect(importErrorMessage({ error: 'bad header' }, 'fallback')).toBe('bad header');
  });
  test('falls back when the body is not an error object', () => {
    expect(importErrorMessage({}, 'fallback')).toBe('fallback');
    expect(importErrorMessage(null, 'fallback')).toBe('fallback');
  });
});
