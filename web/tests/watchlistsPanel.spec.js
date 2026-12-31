/**
 * WatchlistsPanel behaviour tests. Like platesView.spec.js, this bundles the
 * component with esbuild and stubs the app shell; the panel is mounted as the
 * root so its hooks keep stable slots across renders.
 */
const path = require('path');
const { buildSync } = require('esbuild');

const LIST_UUID = 'b1a7c0de-0000-4000-8000-000000000101';
const LIST_UUID_2 = 'b1a7c0de-0000-4000-8000-000000000102';
const ENTRY_UUID = 'b1a7c0de-0000-4000-8000-000000000103';

const harness = { slots: [], cursor: 0, pendingEffects: [], dirty: false };

function depsChanged(prev, next) {
  if (!prev || !next) return true;
  return prev.length !== next.length || prev.some((value, i) => !Object.is(value, next[i]));
}

const hooksShim = {
  useState: (initial) => {
    const slot = harness.cursor++;
    if (!harness.slots[slot]) {
      const cell = { value: typeof initial === 'function' ? initial() : initial };
      cell.set = (next) => {
        const resolved = typeof next === 'function' ? next(cell.value) : next;
        if (!Object.is(resolved, cell.value)) {
          cell.value = resolved;
          harness.dirty = true;
        }
      };
      harness.slots[slot] = cell;
    }
    return [harness.slots[slot].value, harness.slots[slot].set];
  },
  useRef: (initial) => {
    const slot = harness.cursor++;
    if (!harness.slots[slot]) harness.slots[slot] = { current: initial };
    return harness.slots[slot];
  },
  useMemo: (fn, deps) => {
    const slot = harness.cursor++;
    const cell = harness.slots[slot];
    if (!cell || depsChanged(cell.deps, deps)) harness.slots[slot] = { value: fn(), deps };
    return harness.slots[slot].value;
  },
  useEffect: (fn, deps) => {
    const slot = harness.cursor++;
    const cell = harness.slots[slot] || (harness.slots[slot] = { deps: undefined, cleanup: null });
    if (depsChanged(cell.deps, deps)) {
      cell.deps = deps;
      harness.pendingEffects.push(() => {
        if (cell.cleanup) cell.cleanup();
        cell.cleanup = fn() || null;
      });
    }
  },
};

function ConfirmDialog() { return null; }
const showStatusMessage = jest.fn();

function loadPanel() {
  const output = buildSync({
    absWorkingDir: path.resolve(__dirname, '..'),
    entryPoints: ['js/components/preact/lpr/WatchlistsPanel.tsx'],
    bundle: true,
    format: 'cjs',
    platform: 'node',
    jsx: 'automatic',
    jsxImportSource: 'preact',
    write: false,
    logLevel: 'silent',
    external: [
      'preact/hooks',
      '*/i18n.ts',
      '*/ModalDialog.tsx',
      '*/ToastContainer.tsx',
    ],
  }).outputFiles[0].text;
  const stubs = {
    'preact/hooks': hooksShim,
    'i18n.ts': {
      useI18n: () => ({ t: (key, params) => (params ? `${key}:${JSON.stringify(params)}` : key) }),
    },
    'ModalDialog.tsx': { ConfirmDialog },
    'ToastContainer.tsx': { showStatusMessage },
  };
  const requireWithStubs = (id) => {
    const stub = Object.keys(stubs).find((suffix) => id === suffix || id.endsWith(`/${suffix}`));
    return stub ? stubs[stub] : require(id);
  };
  const loaded = { exports: {} };
  Function('module', 'exports', 'require', output)(loaded, loaded.exports, requireWithStubs);
  return loaded.exports;
}

const { WatchlistsPanel } = loadPanel();

let tree = null;

function settle() {
  for (let pass = 0; pass < 25; pass += 1) {
    harness.dirty = false;
    harness.cursor = 0;
    tree = WatchlistsPanel();
    const effects = harness.pendingEffects.splice(0);
    effects.forEach((run) => run());
    if (!harness.dirty && harness.pendingEffects.length === 0) return tree;
  }
  throw new Error('WatchlistsPanel did not settle');
}

function unmount() {
  harness.slots.forEach((cell) => cell?.cleanup?.());
}

function mount() {
  harness.slots = [];
  harness.pendingEffects = [];
  settle();
}

const flush = async () => {
  await new Promise((resolve) => setImmediate(resolve));
  settle();
};

function children(node) {
  if (typeof node.type === 'function' && node.type !== ConfirmDialog) return [node.type(node.props)];
  return [node.props?.children];
}

function collect(predicate, node, found) {
  if (node === null || node === undefined || typeof node !== 'object') return found;
  if (Array.isArray(node)) {
    node.forEach((child) => collect(predicate, child, found));
    return found;
  }
  if (predicate(node)) found.push(node);
  children(node).forEach((child) => collect(predicate, child, found));
  return found;
}

const findAll = (predicate, root = tree) => collect(predicate, root, []);
const find = (predicate, root = tree) => findAll(predicate, root)[0];
const byId = (id) => find((n) => typeof n.type === 'string' && n.props?.id === id);
const dialog = () => find((n) => n.type === ConfirmDialog);

function text(node) {
  if (node === null || node === undefined || typeof node === 'boolean') return '';
  if (typeof node === 'string' || typeof node === 'number') return String(node);
  if (Array.isArray(node)) return node.map(text).join('');
  return children(node).map(text).join('');
}

const json = (status, body, headers = {}) => new Response(JSON.stringify(body), {
  status,
  headers: { 'Content-Type': 'application/json', ...headers },
});

const WATCHLIST = (overrides = {}) => ({
  uuid: LIST_UUID,
  name: 'Staff',
  kind: 'deny',
  created_by: 'admin',
  created_at: 1750000000000,
  entry_count: 2,
  ...overrides,
});

function input(id, value) {
  const node = byId(id);
  const handler = node.props.onInput || node.props.onChange;
  handler({ currentTarget: { value } });
  settle();
}

async function click(node) {
  await node.props.onClick();
  settle();
}

beforeEach(() => {
  global.fetch = jest.fn();
  showStatusMessage.mockClear();
});

afterEach(() => {
  unmount();
  delete global.fetch;
});

describe('WatchlistsPanel', () => {
  test('loads and renders watchlists with kind badge and entry count', async () => {
    global.fetch.mockResolvedValueOnce(json(200, {
      watchlists: [WATCHLIST(), WATCHLIST({ uuid: LIST_UUID_2, name: 'Visitors', kind: 'allow', entry_count: 0 })],
      count: 2,
    }));
    mount();
    await flush();
    expect(global.fetch).toHaveBeenCalledWith('/api/lpr/watchlists', expect.objectContaining({ method: 'GET' }));
    expect(text(tree)).toContain('Staff');
    expect(text(tree)).toContain('Visitors');
    expect(text(tree)).toContain('lpr.watchlists.kindDeny');
    expect(text(tree)).toContain('lpr.watchlists.kindAllow');
    expect(text(tree)).toContain('lpr.watchlists.entries:{"count":2}');
  });

  test('shows the empty state when no watchlists exist', async () => {
    global.fetch.mockResolvedValueOnce(json(200, { watchlists: [], count: 0 }));
    mount();
    await flush();
    expect(text(tree)).toContain('lpr.watchlists.emptyTitle');
  });

  test('shows a retryable error when the list fails to load', async () => {
    global.fetch.mockResolvedValueOnce(json(503, {}));
    mount();
    await flush();
    expect(text(tree)).toContain('lpr.watchlists.loadError');
    global.fetch.mockResolvedValueOnce(json(200, { watchlists: [WATCHLIST()], count: 1 }));
    await click(find((n) => n.type === 'button' && text(n) === 'lpr.watchlists.retry'));
    await flush();
    expect(text(tree)).toContain('Staff');
  });

  test('creates a watchlist and shows it in the list', async () => {
    global.fetch.mockResolvedValueOnce(json(200, { watchlists: [], count: 0 }));
    mount();
    await flush();

    input('watchlist-name', '  Staff  ');
    global.fetch.mockResolvedValueOnce(json(201, {
      uuid: LIST_UUID, name: 'Staff', kind: 'deny', created_at: 1750000000000, entry_count: 0,
    }));
    const form = find((n) => n.type === 'form');
    const preventDefault = jest.fn();
    await form.props.onSubmit({ preventDefault });
    settle();

    expect(preventDefault).toHaveBeenCalled();
    expect(global.fetch).toHaveBeenLastCalledWith('/api/lpr/watchlists', expect.objectContaining({
      method: 'POST',
      body: JSON.stringify({ name: 'Staff', kind: 'deny' }),
    }));
    expect(byId('watchlist-name').props.value).toBe('');
    expect(text(tree)).toContain('Staff');
  });

  test('rejects an empty watchlist name without calling the API', async () => {
    global.fetch.mockResolvedValueOnce(json(200, { watchlists: [], count: 0 }));
    mount();
    await flush();
    const form = find((n) => n.type === 'form');
    await form.props.onSubmit({ preventDefault: jest.fn() });
    settle();
    expect(global.fetch).toHaveBeenCalledTimes(1);
    expect(text(tree)).toContain('lpr.watchlists.validation.nameRequired');
  });

  test('validates the plate client-side before submitting', async () => {
    global.fetch.mockResolvedValueOnce(json(200, { watchlists: [WATCHLIST()], count: 1 }));
    mount();
    await flush();

    input(`watchlist-plate-${LIST_UUID}`, 'A');
    await click(find((n) => n.type === 'button' && text(n) === 'lpr.watchlists.add'));
    expect(global.fetch).toHaveBeenCalledTimes(1);
    expect(text(tree)).toContain('lpr.validation.plateTooShort');
  });

  test('adds an entry and lists it for the session with a remove button', async () => {
    global.fetch.mockResolvedValueOnce(json(200, { watchlists: [WATCHLIST()], count: 1 }));
    mount();
    await flush();

    input(`watchlist-plate-${LIST_UUID}`, 'ab-123');
    global.fetch.mockResolvedValueOnce(json(201, {
      uuid: ENTRY_UUID, list_uuid: LIST_UUID, fingerprint: 'ab'.repeat(32), label: null,
    }));
    await click(find((n) => n.type === 'button' && text(n) === 'lpr.watchlists.add'));
    await flush();

    expect(global.fetch).toHaveBeenLastCalledWith(
      `/api/lpr/watchlists/${LIST_UUID}/entries`,
      expect.objectContaining({ method: 'POST', body: JSON.stringify({ plate: 'ab-123' }) }),
    );
    expect(text(tree)).toContain('abababababababab');
    expect(text(tree)).toContain('lpr.watchlists.entries:{"count":3}');

    global.fetch.mockResolvedValueOnce(json(200, { deleted: true }));
    await click(find((n) => n.type === 'button' && text(n) === 'lpr.watchlists.removeEntry'));
    await flush();
    expect(global.fetch).toHaveBeenLastCalledWith(
      `/api/lpr/watchlists/${LIST_UUID}/entries/${ENTRY_UUID}`,
      expect.objectContaining({ method: 'DELETE' }),
    );
    expect(text(tree)).not.toContain('abababababababab');
    expect(text(tree)).toContain('lpr.watchlists.entries:{"count":2}');
  });

  test('surfaces a duplicate plate as a field error', async () => {
    global.fetch.mockResolvedValueOnce(json(200, { watchlists: [WATCHLIST()], count: 1 }));
    mount();
    await flush();

    input(`watchlist-plate-${LIST_UUID}`, 'AB123');
    global.fetch.mockResolvedValueOnce(json(409, { error: 'Plate already on list' }));
    await click(find((n) => n.type === 'button' && text(n) === 'lpr.watchlists.add'));
    expect(text(tree)).toContain('lpr.watchlists.duplicate');
  });

  test('deletes a watchlist after confirmation', async () => {
    global.fetch.mockResolvedValueOnce(json(200, { watchlists: [WATCHLIST()], count: 1 }));
    mount();
    await flush();

    await click(find((n) => n.type === 'button' && text(n) === 'common.delete'));
    expect(dialog().props.isOpen).toBe(true);
    global.fetch.mockResolvedValueOnce(json(200, { deleted: true }));
    await dialog().props.onConfirm();
    settle();
    expect(global.fetch).toHaveBeenLastCalledWith(
      `/api/lpr/watchlists/${LIST_UUID}`,
      expect.objectContaining({ method: 'DELETE' }),
    );
    expect(text(tree)).toContain('lpr.watchlists.emptyTitle');
  });
});
