const path = require('node:path');
const { build } = require('esbuild');
const { chromium } = require('../../../node_modules/playwright');

async function withMseCell(setup, verify) {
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
          if (window.fakePlayback) return { url: new URL('ws://fixture.test/stream') };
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
    if (setup) await page.evaluate(setup);
    await page.addScriptTag({ content: result.outputFiles[0].text });
    expect(errors).toEqual([]);
    await verify(page);
    expect(errors).toEqual([]);
  } finally {
    await browser.close();
  }
}

test('server privacy changes cancel pending MSE startup and allow a fresh attempt', async () => {
  await withMseCell(null, async page => {
    await page.waitForFunction(() => window.attempts?.length === 1);
    await page.evaluate(() => window.mount(true));
    await page.waitForFunction(() => window.attempts[0].aborted);
    expect(await page.evaluate(() => window.attempts.length)).toBe(1);
    await page.evaluate(() => window.mount(false));
    await page.waitForFunction(() => window.attempts.length === 2);
    expect(await page.evaluate(() => window.attempts[1].aborted)).toBe(false);
  });
});

test('a synchronous MediaSource failure closes the socket without an orphan rejection', async () => {
  await withMseCell(() => {
    window.fakePlayback = true;
    window.WebSocket = class {
      close() { window.socketClosed = true; }
    };
    window.MediaSource = class {
      constructor() { throw new Error('fixture startup failure'); }
    };
  }, async page => {
    await page.waitForFunction(() => window.socketClosed);
    await page.waitForFunction(() => document.body.textContent.includes('fixture startup failure'));
  });
});

test('MSE trims before flushing pending data and resumes even if the cutoff was rounded', async () => {
  await withMseCell(() => {
    window.fakePlayback = true;
    window.operations = [];
    window.WebSocket = class extends EventTarget {
      constructor() { super(); window.socket = this; }
      close() {}
    };
    window.MediaSource = class extends EventTarget {
      addSourceBuffer() {
        window.buffer = Object.assign(new EventTarget(), {
          updating: true,
          buffered: { length: 1, start: () => 0, end: () => 12 },
          remove(from, to) { this.updating = true; window.operations.push(['remove', from, to]); },
          appendBuffer(bytes) { this.updating = true; window.operations.push(['append', ...bytes]); },
        });
        return window.buffer;
      }
    };
    URL.createObjectURL = () => 'blob:http://fixture.test/media';
    HTMLMediaElement.prototype.play = async () => {};
    Object.defineProperty(HTMLMediaElement.prototype, 'src', { set() {}, get() { return ''; } });
  }, async page => {
    await page.waitForFunction(() => window.socket);
    const operations = await page.evaluate(() => {
      const message = data => window.socket.dispatchEvent(new MessageEvent('message', { data }));
      message(JSON.stringify({ type: 'mse', value: 'video/mp4' }));
      message(Uint8Array.of(1).buffer);
      const finish = () => {
        window.buffer.updating = false;
        window.buffer.dispatchEvent(new Event('updateend'));
      };
      finish();
      message(Uint8Array.of(2).buffer);
      finish();
      return window.operations;
    });
    expect(operations).toEqual([['remove', 0, 7], ['append', 1, 2]]);
  });
});
