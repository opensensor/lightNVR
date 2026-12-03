import { execFileSync } from 'node:child_process';
import path from 'node:path';
import { chromium } from 'playwright';
import type { Browser, BrowserContext, Page } from 'playwright';
import {
  bindExplorerLifecycle, createExplorerSession, explorerUrls,
  prepareExplorerDocument, readOnlySwaggerOptions,
} from '../js/api/explorerSession.ts';
import type { SessionInfo } from '../js/types/core.ts';
import { clearAuthState, validateSession } from '../js/utils/auth-utils.ts';

const admin: SessionInfo = { valid: true, status: 'valid', id: 1, username: 'admin-fixture', role: 'admin', authenticated: true };
const viewer: SessionInfo = { valid: true, status: 'valid', id: 2, username: 'viewer-fixture', role: 'viewer', authenticated: true };
const minimal = (title = 'Fixture reference') => ({
  openapi: '3.1.1', info: { title, version: '1' }, servers: [{ url: '../' }],
  paths: { '/api/streams': { get: { operationId: 'listStreams', responses: { 200: { description: 'OK' } } } } },
  'x-lightnvr-coverage': { partial: true, canonical_revision: 'fixture-revision', covered_operations: ['listStreams'] },
});
const response = (value: unknown, status = 200) => new Response(JSON.stringify(value), { status });
function deferred<T>() {
  let resolve!: (value: T) => void;
  const promise = new Promise<T>(done => { resolve = done; });
  return { promise, resolve };
}
function harness(overrides: Partial<Parameters<typeof createExplorerSession>[0]> = {}) {
  const clear = jest.fn(); const status = jest.fn(); const render = jest.fn();
  const fetcher = jest.fn<ReturnType<typeof fetch>, Parameters<typeof fetch>>().mockResolvedValue(response(minimal()));
  const verify = jest.fn<Promise<SessionInfo>, [{ signal: AbortSignal; verifyUrl: string }]>().mockResolvedValue(admin);
  const session = createExplorerSession({ pageUrl: 'https://fixture.invalid/prefix/api-docs.html?url=https://evil.invalid',
    clear, status, render, fetch: fetcher, verify, ...overrides });
  return { session, clear, status, render, fetcher, verify };
}

afterEach(() => { jest.restoreAllMocks(); });

test('page-relative discovery and verification preserve direct and proxy roots without query configuration', () => {
  expect(explorerUrls('https://fixture.invalid/api-docs.html').spec).toBe('https://fixture.invalid/api/openapi.json');
  expect(explorerUrls('https://fixture.invalid/nvr/api-docs.html?url=https://evil.invalid')).toMatchObject({
    spec: 'https://fixture.invalid/nvr/api/openapi.json', verify: 'https://fixture.invalid/nvr/api/auth/verify',
  });
  expect(() => explorerUrls('file:///api-docs.html')).toThrow();
  const prepared = prepareExplorerDocument(minimal(), 'https://fixture.invalid/nvr/api/openapi.json');
  expect(prepared.servers).toEqual([{ url: 'https://fixture.invalid/nvr/' }]);
});

test('only local references and the same deployment server reach Swagger', () => {
  for (const unsafe of [
    { ...minimal(), components: { schemas: { Secret: { $ref: 'https://evil.invalid/schema' } } } },
    { ...minimal(), components: { schemas: { Secret: { $ref: '/other/spec' } } } },
    { ...minimal(), servers: [{ url: 'https://evil.invalid/' }] },
    { ...minimal(), servers: [{ url: '/' }] },
    { paths: {} },
  ]) expect(() => prepareExplorerDocument(unsafe, 'https://fixture.invalid/nvr/api/openapi.json')).toThrow();
});

test('docs-specific session verification explicitly bypasses the HTTP cache', async () => {
  const previous = Object.getOwnPropertyDescriptor(globalThis, 'window');
  Object.defineProperty(globalThis, 'window', { configurable: true, value: {} });
  const fetcher = jest.spyOn(globalThis, 'fetch').mockResolvedValue(response({ authenticated: true, id: 1, username: 'fixture', role: 'admin' }));
  try {
    expect((await validateSession({ verifyUrl: 'https://fixture.invalid/prefix/api/auth/verify' })).valid).toBe(true);
    expect(fetcher).toHaveBeenCalledWith('https://fixture.invalid/prefix/api/auth/verify', expect.objectContaining({ cache: 'no-store', credentials: 'same-origin' }));
  } finally {
    if (previous) Object.defineProperty(globalThis, 'window', previous); else Reflect.deleteProperty(globalThis, 'window');
  }
});

test('Swagger options remove authorization components and disable all vendor network paths', () => {
  const options = readOnlySwaggerOptions(prepareExplorerDocument(minimal(), 'https://fixture.invalid/api/openapi.json'), {} as HTMLElement);
  expect(options).toMatchObject({ supportedSubmitMethods: [], persistAuthorization: false,
    queryConfigEnabled: false, validatorUrl: null, configUrl: null, url: '', urls: [], tryItOutEnabled: false });
  expect(() => options.requestInterceptor()).toThrow('requests are disabled');
  for (const component of Object.values(options.plugins[0]!().components)) expect(component()).toBeNull();
});

test('clears before verification, fetches without caching, then renders only after a second identity check', async () => {
  const flush = () => new Promise<void>(resolve => setImmediate(resolve));
  let resolveVerify1: (value: SessionInfo) => void = () => undefined;
  let resolveVerify2: (value: SessionInfo) => void = () => undefined;
  let resolveFetch: (value: Response) => void = () => undefined;

  const verify = jest.fn<Promise<SessionInfo>, [{ signal: AbortSignal; verifyUrl: string }]>()
    .mockImplementationOnce(() => new Promise<SessionInfo>(resolve => { resolveVerify1 = resolve; }))
    .mockImplementationOnce(() => new Promise<SessionInfo>(resolve => { resolveVerify2 = resolve; }));
  const fetcher = jest.fn<ReturnType<typeof fetch>, Parameters<typeof fetch>>()
    .mockImplementationOnce(() => new Promise<Response>(resolve => { resolveFetch = resolve; }));

  const h = harness({ verify, fetch: fetcher });
  const reloading = h.session.reload();

  expect(h.clear).toHaveBeenCalledTimes(1);
  await flush();
  expect(verify).toHaveBeenCalledTimes(1);
  expect(fetcher).not.toHaveBeenCalled();
  expect(h.render).not.toHaveBeenCalled();

  resolveVerify1(admin);
  await flush();
  expect(fetcher).toHaveBeenCalledWith('https://fixture.invalid/prefix/api/openapi.json', expect.objectContaining({
    credentials: 'same-origin', cache: 'no-store', redirect: 'error', method: 'GET',
  }));
  expect(h.render).not.toHaveBeenCalled();

  resolveFetch(response(minimal()));
  await flush();
  expect(verify).toHaveBeenCalledTimes(2);
  expect(h.render).not.toHaveBeenCalled();

  resolveVerify2(admin);
  await reloading;

  expect(verify.mock.calls[0]?.[0]?.verifyUrl).toBe('https://fixture.invalid/prefix/api/auth/verify');
  expect(h.status.mock.calls.map(([state]) => state)).toEqual(['loading', 'partial']);
  expect(h.render).toHaveBeenCalledTimes(1);
  h.session.dispose();
});

test.each([401, 403, 500])('discovery HTTP %i never renders the previous or error document', async status => {
  const h = harness({
    fetch: jest.fn<ReturnType<typeof fetch>, Parameters<typeof fetch>>()
      .mockResolvedValueOnce(response(minimal()))
      .mockResolvedValueOnce(response({ error: 'private server detail' }, status)),
  });
  await h.session.reload();
  expect(h.render).toHaveBeenCalledTimes(1);

  await h.session.reload();
  expect(h.render).toHaveBeenCalledTimes(1);
  expect(h.clear).toHaveBeenCalledTimes(2);
  expect(h.status).toHaveBeenLastCalledWith(status === 500 ? 'unavailable' : 'denied');
  h.session.dispose();
});

test('malformed, unavailable-session, password-change and empty results have explicit safe states', async () => {
  for (const [session, spec, state] of [
    [{ valid: false, status: 'unavailable' }, minimal(), 'unavailable'],
    [{ ...admin, must_change_password: true }, minimal(), 'denied'],
    [admin, { private: 'malformed' }, 'unavailable'],
    [admin, { ...minimal(), paths: {} }, 'empty'],
  ] as const) {
    const h = harness({ verify: async () => session, fetch: jest.fn<ReturnType<typeof fetch>, Parameters<typeof fetch>>().mockResolvedValue(response(spec)) });
    await h.session.reload(); expect(h.status).toHaveBeenLastCalledWith(state);
    expect(h.render).not.toHaveBeenCalled(); h.session.dispose();
  }
});

test('an admin response completing after logout cannot restore cleared DOM even if fetch ignores abort', async () => {
  const pending = deferred<Response>(); const arrived = deferred<void>();
  let signal: AbortSignal | null | undefined;
  const h = harness({ fetch: jest.fn<ReturnType<typeof fetch>, Parameters<typeof fetch>>().mockImplementation((_url, options) => {
    signal = options?.signal; arrived.resolve(); return pending.promise;
  }) });
  const reload = h.session.reload(); await arrived.promise;
  h.session.clear('denied'); expect(signal?.aborted).toBe(true);
  pending.resolve(response(minimal('Old admin reference'))); await reload;
  expect(h.render).not.toHaveBeenCalled(); expect(h.status).toHaveBeenLastCalledWith('denied');
  h.session.dispose();
});

test('account change during body loading revalidates and renders only the newer identity document', async () => {
  const oldBody = deferred<unknown>(); const reading = deferred<void>();
  const oldResponse = response({});
  jest.spyOn(oldResponse, 'json').mockImplementation(() => { reading.resolve(); return oldBody.promise; });
  const fetcher = jest.fn<ReturnType<typeof fetch>, Parameters<typeof fetch>>().mockResolvedValueOnce(oldResponse).mockResolvedValue(response(minimal('Viewer reference')));
  const h = harness({ fetch: fetcher });
  const first = h.session.reload(); await reading.promise;
  h.verify.mockResolvedValue(viewer);
  const second = h.session.reload(); await second;
  oldBody.resolve(minimal('Old admin reference')); await first;
  expect(h.render).toHaveBeenCalledTimes(1);
  expect(h.render.mock.calls[0]?.[0].info.title).toBe('Viewer reference');
  h.session.dispose();
});

test('identity switching without a browser event is detected by the post-fetch verification', async () => {
  const h = harness();
  h.verify.mockResolvedValueOnce(admin).mockResolvedValue(viewer);
  h.fetcher.mockResolvedValueOnce(response(minimal('Old admin reference'))).mockResolvedValue(response(minimal('Viewer reference')));
  await h.session.reload();
  expect(h.render).toHaveBeenCalledTimes(1);
  expect(h.render.mock.calls[0]?.[0].info.title).toBe('Viewer reference');
  h.session.dispose();
});

test('deadline clears the view even when a loader ignores abort', async () => {
  jest.useFakeTimers();
  const pending = deferred<void>();
  const h = harness({ prepare: () => pending.promise, timeout: 100 });
  try {
    const reload = h.session.reload();
    await jest.advanceTimersByTimeAsync(100);
    expect(h.status).toHaveBeenLastCalledWith('unavailable');
    expect(h.render).not.toHaveBeenCalled();
    pending.resolve(); await reload;
    expect(h.verify).not.toHaveBeenCalled();
  } finally { h.session.dispose(); jest.useRealTimers(); }
});

test('auth clear publishes only a nonpersistent notification and closes its temporary channel', () => {
  const previous = Object.fromEntries(['window', 'document', 'localStorage', 'BroadcastChannel'].map(key => [key, Object.getOwnPropertyDescriptor(globalThis, key)]));
  const postMessage = jest.fn(); const close = jest.fn(); const setItem = jest.fn();
  class Channel { postMessage = postMessage; close = close; }
  Object.defineProperties(globalThis, {
    window: { configurable: true, value: new EventTarget() },
    document: { configurable: true, value: { cookie: '' } },
    localStorage: { configurable: true, value: { removeItem: jest.fn(), setItem } },
    BroadcastChannel: { configurable: true, value: Channel },
  });
  try {
    clearAuthState(); expect(postMessage).toHaveBeenCalledWith('cleared');
    expect(close).toHaveBeenCalledTimes(1);
    expect(setItem).not.toHaveBeenCalled();
  } finally {
    for (const [key, descriptor] of Object.entries(previous)) {
      if (descriptor) Object.defineProperty(globalThis, key, descriptor); else Reflect.deleteProperty(globalThis, key);
    }
  }
});

test('lifecycle and broadcast listeners clear immediately, periodically revalidate, and dispose completely', async () => {
  jest.useFakeTimers();
  const original = globalThis.BroadcastChannel;
  const channels: Array<EventTarget & { close: jest.Mock }> = [];
  class Channel extends EventTarget { close = jest.fn(); constructor() { super(); channels.push(this); } }
  Object.defineProperty(globalThis, 'BroadcastChannel', { configurable: true, value: Channel });
  const win = Object.assign(new EventTarget(), { setInterval, clearInterval }) as unknown as Window;
  const doc = Object.assign(new EventTarget(), { visibilityState: 'visible' }) as unknown as Document;
  const session = { reload: jest.fn(async () => {}), clear: jest.fn(), dispose: jest.fn() };
  try {
    const dispose = bindExplorerLifecycle(session, win, doc);
    win.dispatchEvent(new Event('pagehide')); expect(session.clear).toHaveBeenCalled();
    win.dispatchEvent(new Event('pageshow')); expect(session.reload).toHaveBeenCalledTimes(1);
    channels[0]?.dispatchEvent(new MessageEvent('message', { data: 'cleared' }));
    expect(session.clear).toHaveBeenLastCalledWith('denied');
    await jest.advanceTimersByTimeAsync(30000); expect(session.reload).toHaveBeenCalledTimes(2);
    dispose(); expect(channels[0]?.close).toHaveBeenCalledTimes(1);
    const count = session.reload.mock.calls.length;
    const clears = session.clear.mock.calls.length;
    channels[0]?.dispatchEvent(new MessageEvent('message', { data: 'cleared' }));
    expect(session.clear).toHaveBeenCalledTimes(clears);
    win.dispatchEvent(new Event('focus')); win.dispatchEvent(new Event('pageshow'));
    await jest.advanceTimersByTimeAsync(30000);
    expect(session.reload).toHaveBeenCalledTimes(count); expect(session.dispose).toHaveBeenCalledTimes(1);
  } finally { Object.defineProperty(globalThis, 'BroadcastChannel', { configurable: true, value: original }); jest.useRealTimers(); }
});

describe('standalone Swagger browser', () => {
  let browser: Browser; let context: BrowserContext; let page: Page;
  let requested: Array<{ method: string; url: string }>;
  beforeAll(async () => {
    const root = path.resolve(__dirname, '../..');
    execFileSync(process.execPath, [path.join(root, 'scripts/extract_version.js')], { cwd: root, stdio: 'ignore' });
    execFileSync('npm', ['--prefix', 'web', 'run', 'build'], { cwd: root, stdio: 'ignore', timeout: 120000 });
    browser = await chromium.launch({ headless: true });
  }, 150000);
  afterAll(async () => browser?.close());
  afterEach(async () => context?.close());

  async function open(prefix: string, spec: unknown = minimal()) {
    context = await browser.newContext(); page = await context.newPage(); page.setDefaultTimeout(5000);
    requested = [];
    await context.route('**/*', async route => {
      const req = route.request();
      const url = new URL(req.url()); requested.push({ method: req.method(), url: url.href });
      if (url.origin !== 'http://fixture.invalid') { await route.abort(); return; }
      const pathname = url.pathname.slice(prefix.length);
      if (pathname === '/api/auth/verify') { await route.fulfill({ json: { authenticated: true, id: 1, username: 'fixture', role: 'admin' } }); return; }
      if (pathname === '/api/openapi.json') { await route.fulfill({ json: spec, headers: { 'Cache-Control': 'private, no-store' } }); return; }
      const distDir = path.resolve(__dirname, '../dist');
      const file = path.resolve(distDir, `.${pathname}`);
      if (!file.startsWith(`${distDir}${path.sep}`)) { await route.abort(); return; }
      try { await route.fulfill({ path: file }); }
      catch { await route.fulfill({ status: 404, body: '' }); }
    });
    await page.goto(`http://fixture.invalid${prefix}/api-docs.html?url=https://evil.invalid/spec&configUrl=https://evil.invalid/config`);
  }

  test.each(['', '/proxy/nvr'])('standalone renderer uses %s prefix and has no authorize, submit, config or validation requests', async prefix => {
    const spec = { ...minimal(), components: { securitySchemes: { bearerAuth: { type: 'http', scheme: 'bearer' } } }, security: [{ bearerAuth: [] }] };
    await open(prefix, spec);
    await page.locator('.swagger-ui .opblock').waitFor();
    await page.locator('.opblock-summary').click();
    expect(await page.getByRole('button', { name: /authorize|try it out|execute/i }).count()).toBe(0);
    expect(await page.locator('input[type=password]').count()).toBe(0);
    expect(await page.locator('#docs-status').innerText()).toContain('selected APIs');
    const allowedApiRequests = new Set([
      `GET http://fixture.invalid${prefix}/api/auth/verify`,
      `GET http://fixture.invalid${prefix}/api/openapi.json`,
    ]);
    const seenApiRequests = new Set<string>();
    const disallowedPath = /\/api\/streams(?:\/|$)|\/(?:validator|config)(?:\/|$)/i;
    for (const req of requested) {
      expect(req.url.startsWith(`http://fixture.invalid${prefix}/`)).toBe(true);
      expect(req.method).toBe('GET');
      const url = new URL(req.url);
      expect(disallowedPath.test(url.pathname)).toBe(false);
      expect(/validator|evil\.invalid/.test(url.hostname)).toBe(false);
      const key = `${req.method} ${req.url}`;
      if (url.pathname.startsWith(`${prefix}/api/`)) {
        if (!allowedApiRequests.has(key)) throw new Error(`Unexpected API request: ${key}`);
        seenApiRequests.add(key);
      }
    }
    expect(seenApiRequests).toEqual(allowedApiRequests);
    expect(await page.evaluate(() => localStorage.getItem('authorized'))).toBeNull();
  });

  test('a late catalog response cannot replace a newer language selection', async () => {
    await open('');
    await page.locator('.swagger-ui .opblock').waitFor();
    await page.waitForFunction(() => document.title.includes(' — LightNVR'));

    let releaseOld!: () => void;
    let oldRequested!: () => void;
    const held = new Promise<void>(resolve => { releaseOld = resolve; });
    const requestedOld = new Promise<void>(resolve => { oldRequested = resolve; });
    let englishRequests = 0;
    await context.route('**/locales/en.json', async route => {
      if (++englishRequests === 1) { oldRequested(); await held; }
      await route.fulfill({ json: { 'apiDocs.title': 'Older English title', 'apiDocs.partial': 'Older English status' } });
    });
    await context.route('**/locales/ar.json', async route => {
      await route.fulfill({ json: { 'apiDocs.title': 'Newest Arabic title', 'apiDocs.partial': 'Newest Arabic status' } });
    });

    await page.evaluate(() => {
      localStorage.setItem('lightnvr-locale-preference', 'en');
      window.dispatchEvent(new StorageEvent('storage', { key: 'lightnvr-locale-preference' }));
    });
    await requestedOld;
    await page.evaluate(() => {
      const probe = window as Window & { __arabicLoadGeneration?: number; __staleCatalogFinished?: boolean };
      probe.__arabicLoadGeneration = 0;
      probe.__staleCatalogFinished = false;
      window.addEventListener('lightnvr:api-docs-language-load-complete', event => {
        const { generation, applied } = (event as CustomEvent<{ generation: number; applied: boolean }>).detail;
        if (applied && document.documentElement.lang === 'ar') probe.__arabicLoadGeneration = generation;
        if (!applied && generation === (probe.__arabicLoadGeneration ?? 0) - 1) probe.__staleCatalogFinished = true;
      });
    });
    await page.evaluate(() => {
      localStorage.setItem('lightnvr-locale-preference', 'ar');
      window.dispatchEvent(new StorageEvent('storage', { key: 'lightnvr-locale-preference' }));
    });
    await page.waitForFunction(() => document.documentElement.lang === 'ar'
      && document.title.includes('Newest Arabic title')
      && Number((window as Window & { __arabicLoadGeneration?: number }).__arabicLoadGeneration) > 0);
    const oldResponse = page.waitForResponse(response => response.url().endsWith('/locales/en.json'));
    releaseOld();
    await oldResponse;
    await page.waitForFunction(() => (window as Window & { __staleCatalogFinished?: boolean }).__staleCatalogFinished === true);
    expect(await page.evaluate(() => ({
      lang: document.documentElement.lang,
      dir: document.documentElement.dir,
      title: document.title,
      status: document.getElementById('docs-status')?.textContent,
    }))).toMatchObject({ lang: 'ar', dir: 'rtl', title: 'Newest Arabic title — LightNVR', status: 'Newest Arabic status' });
  });

  test('logout broadcast clears rendered operations and lifecycle re-entry obtains a fresh document', async () => {
    const spec = minimal();
    await open('', spec); await page.locator('.swagger-ui .opblock').waitFor();
    await page.evaluate(() => window.dispatchEvent(new Event('lightnvr:auth-cleared')));
    expect(await page.locator('#api-reference').textContent()).toBe('');
    const requestsBeforeReentry = requested.filter(req => new URL(req.url).pathname === '/api/openapi.json').length;
    spec.info.title = 'Re-entry fresh title';
    await page.evaluate(() => window.dispatchEvent(new Event('pageshow')));
    await page.waitForFunction(() => document.querySelector('.swagger-ui .info .title')?.textContent?.includes('Re-entry fresh title'));
    expect(requested.filter(req => new URL(req.url).pathname === '/api/openapi.json').length).toBeGreaterThan(requestsBeforeReentry);
    expect(await page.locator('.swagger-ui .info .title').innerText()).toContain('Re-entry fresh title');
    const other = await context.newPage();
    await other.goto('http://fixture.invalid/empty.html');
    await other.evaluate(() => { const channel = new BroadcastChannel('lightnvr-auth'); channel.postMessage('cleared'); channel.close(); });
    await page.waitForFunction(() => document.getElementById('api-reference')?.childElementCount === 0);
    expect(await page.locator('#docs-status').innerText()).toContain('Sign in');
  });

  test('remote schema references fail closed before the vendor resolves or requests them', async () => {
    await open('', { ...minimal(), components: { schemas: { Remote: { $ref: 'https://evil.invalid/private-schema' } } } });
    await page.getByRole('alert').waitFor();
    expect(await page.locator('#api-reference').textContent()).toBe('');
    expect(requested.some(req => req.url.startsWith('https://evil.invalid'))).toBe(false);
  });

  test('asynchronously rendered external links are disabled, including later href changes', async () => {
    const spec = { ...minimal(), info: { title: 'Fixture reference', version: '1', description: '[outside guide](https://evil.invalid/guide)' } };
    await open('', spec);
    const link = page.locator('#api-reference a').filter({ hasText: 'outside guide' });
    await link.waitFor();
    await page.waitForFunction(() => {
      const anchor = [...document.querySelectorAll<HTMLAnchorElement>('#api-reference a')]
        .find(item => item.textContent?.includes('outside guide'));
      return anchor?.getAttribute('href') === '#' && anchor.getAttribute('aria-disabled') === 'true';
    });
    expect(await link.getAttribute('target')).toBeNull();
    const urlBeforeClick = page.url();
    await page.evaluate(() => {
      const probe = window as Window & { __xssProbe?: number; __unsafeClickPrevented?: boolean };
      probe.__xssProbe = 0;
      const anchor = [...document.querySelectorAll<HTMLAnchorElement>('#api-reference a')]
        .find(item => item.textContent?.includes('outside guide'));
      if (!anchor) throw new Error('outside guide link not found');
      document.getElementById('api-reference')?.addEventListener('click', event => {
        probe.__unsafeClickPrevented = event.defaultPrevented;
      }, { once: true });
      anchor.setAttribute('href', 'javascript:window.__xssProbe=1');
      anchor.click();
    });
    await page.evaluate(() => new Promise<void>(resolve => setTimeout(resolve, 0)));
    expect(page.url()).toBe(urlBeforeClick);
    expect(await page.evaluate(() => (window as Window & { __unsafeClickPrevented?: boolean }).__unsafeClickPrevented)).toBe(true);
    expect(await page.evaluate(() => (window as Window & { __xssProbe?: number }).__xssProbe)).toBe(0);
    await page.waitForFunction(() => {
      const anchor = [...document.querySelectorAll<HTMLAnchorElement>('#api-reference a')]
        .find(item => item.textContent?.includes('outside guide'));
      return anchor?.getAttribute('href') === '#';
    });
    await link.evaluate(anchor => (anchor as HTMLAnchorElement).click());
    expect(page.url()).toBe(urlBeforeClick);
    expect(requested.some(req => req.url.startsWith('https://evil.invalid'))).toBe(false);
  });
});
