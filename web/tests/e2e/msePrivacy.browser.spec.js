const path = require('node:path');
const { build } = require('esbuild');
const { chromium } = require('../../../node_modules/playwright');

test('server privacy changes cancel pending MSE startup and allow a fresh attempt', async () => {
  const result = await build({
    stdin: { resolveDir: path.resolve(__dirname, '../..'), contents: `
      import { h, render } from 'preact';
      import { QueryClient, QueryClientProvider } from './js/query-client.ts';
      import { MSEVideoCell } from './js/components/preact/MSEVideoCell.tsx';
      const client = new QueryClient();
      window.attempts = [];
      window.mount = privacy_mode => render(h(QueryClientProvider, { client }, h(MSEVideoCell, {
        stream: { name: 'camera', status: 'Running', privacy_mode },
        streamId: 'camera', showControls: false, showLabels: false
      })), document.getElementById('root'));
      window.mount(false);
    ` },
    bundle: true, write: false, jsx: 'automatic', jsxImportSource: 'preact',
    alias: { react: 'preact/compat', 'react-dom': 'preact/compat' },
    plugins: [{ name: 'pending-playback', setup(builder) {
      builder.onResolve({ filter: /settings-utils\.ts$/ }, args => {
        if (args.importer.endsWith('MSEVideoCell.tsx')) return { path: args.path, namespace: 'fixture' };
      });
      builder.onLoad({ filter: /.*/, namespace: 'fixture' }, () => ({ contents: `
        export function getGo2rtcPlaybackUrl(endpoint, query, signal) {
          window.attempts.push(signal);
          return new Promise((resolve, reject) => {
            signal.addEventListener('abort', () => reject(signal.reason), { once: true });
          });
        }
      ` }));
    } }],
  });
  const browser = await chromium.launch();
  try {
    const page = await browser.newPage();
    page.setDefaultTimeout(5000);
    const errors = [];
    page.on('pageerror', error => errors.push(error.message));
    await page.route('http://fixture.test/**', route => route.fulfill({ contentType: 'text/html', body: '<div id="root"></div>' }));
    await page.goto('http://fixture.test/');
    await page.addScriptTag({ content: result.outputFiles[0].text });
    expect(errors).toEqual([]);
    await page.waitForFunction(() => window.attempts?.length === 1);
    await page.evaluate(() => window.mount(true));
    await page.waitForFunction(() => window.attempts[0].aborted);
    expect(await page.evaluate(() => window.attempts.length)).toBe(1);
    await page.evaluate(() => window.mount(false));
    await page.waitForFunction(() => window.attempts.length === 2);
    expect(await page.evaluate(() => window.attempts[1].aborted)).toBe(false);
    expect(errors).toEqual([]);
  } finally {
    await browser.close();
  }
});
