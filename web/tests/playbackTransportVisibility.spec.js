import path from 'node:path';
import { buildSync } from 'esbuild';
import * as transportModule from '../js/utils/playback-transport.ts';

const output = buildSync({
  absWorkingDir: path.resolve(__dirname, '..'),
  entryPoints: ['js/components/preact/PlaybackTransportCell.tsx'],
  bundle: true, format: 'cjs', platform: 'node', external: ['*'],
  jsx: 'automatic', jsxImportSource: 'preact', write: false,
}).outputFiles[0].text;

function mountTransportCell() {
  const slots = [];
  const listeners = new Map();
  let cursor = 0;
  const document = {
    visibilityState: 'visible',
    addEventListener: (name, callback) => listeners.set(name, callback),
    removeEventListener: (name) => listeners.delete(name),
  };
  const previousDocument = globalThis.document;
  globalThis.document = document;

  const hooks = {
    useState(initial) {
      const index = cursor++;
      if (!slots[index]) slots[index] = { value: initial };
      return [slots[index].value, next => {
        slots[index].value = typeof next === 'function' ? next(slots[index].value) : next;
      }];
    },
    useRef(initial) {
      const index = cursor++;
      if (!slots[index]) slots[index] = { current: initial };
      return slots[index];
    },
    useMemo: calculate => calculate(),
    useCallback: callback => callback,
    useEffect(callback, deps) {
      const index = cursor++;
      const old = slots[index];
      if (old && deps?.every((value, i) => Object.is(value, old.deps?.[i]))) return;
      old?.cleanup?.();
      slots[index] = { deps, cleanup: callback() };
    },
  };
  const loaded = { exports: {} };
  const cell = name => ({ [name]: () => null });
  const stubs = {
    'preact/hooks': hooks,
    'HLSVideoCell.tsx': cell('HLSVideoCell'),
    'MSEVideoCell.tsx': cell('MSEVideoCell'),
    'WebRTCVideoCell.tsx': cell('WebRTCVideoCell'),
    'i18n.ts': { useI18n: () => ({ t: key => key }) },
    'playback-transport.ts': transportModule,
  };
  Function('module', 'exports', 'require', output)(loaded, loaded.exports, id => {
    if (id === 'preact/jsx-runtime') return require(id);
    const stub = stubs[id] || stubs[path.basename(id)];
    if (stub) return stub;
    throw new Error(`Unexpected import: ${id}`);
  });
  const props = {
    stream: { name: 'FrontDoor', status: 'Running', playback_transport: 'auto' },
    offerings: { webrtc: true, mse: true, hls: true },
  };
  const render = () => {
    cursor = 0;
    return loaded.exports.PlaybackTransportCell(props).props.children[0];
  };
  return { document, listeners, render, cleanup: () => { globalThis.document = previousDocument; } };
}

test('a hidden-tab failure retries WebRTC on visibility return instead of falling to MSE', () => {
  const mounted = mountTransportCell();
  try {
    const initial = mounted.render();
    expect(initial.type.name).toBe('WebRTCVideoCell');
    mounted.document.visibilityState = 'hidden';
    initial.props.onTransportFailure('WebRTC ICE connection lost');
    const hidden = mounted.render();
    expect(hidden.type.name).toBe('WebRTCVideoCell');
    mounted.document.visibilityState = 'visible';
    mounted.listeners.get('visibilitychange')();
    const resumed = mounted.render();
    expect(resumed.type.name).toBe('WebRTCVideoCell');
    expect(resumed.key).not.toBe(initial.key);
  } finally {
    mounted.cleanup();
  }
});

test('a visible WebRTC failure still falls back to MSE', () => {
  const mounted = mountTransportCell();
  try {
    const initial = mounted.render();
    initial.props.onTransportFailure('WebRTC ICE connection lost');
    expect(mounted.render().type.name).toBe('MSEVideoCell');
  } finally {
    mounted.cleanup();
  }
});
