// Exercise the real cell's startup effect and shared gate without a camera or
// browser. The hook fixture batches state changes before flushing effects.
import path from 'node:path';
import { buildSync } from 'esbuild';
import * as gateModule from '../js/utils/stream-connection-gate.ts';

const output = buildSync({
  absWorkingDir: path.resolve(__dirname, '..'),
  entryPoints: ['js/components/preact/WebRTCVideoCell.tsx'],
  bundle: true, format: 'cjs', platform: 'node', external: ['*'],
  jsx: 'automatic', jsxImportSource: 'preact', write: false,
}).outputFiles[0].text;

let gate, connectionMs, cells, peers, requests;
let originalRTCPeerConnectionDescriptor, originalRTCSessionDescriptionDescriptor;
const noop = () => {};
const t = key => key;
const sameDependencies = (previous, next) => previous && next &&
  previous.length === next.length && previous.every((value, index) => Object.is(value, next[index]));

class Peer {
  constructor() {
    this.iceConnectionState = 'new';
    this.iceGatheringState = 'complete';
    this.signalingState = 'stable';
    this.setRemoteDescription = jest.fn(async () => {});
    peers.push(this);
  }
  addTransceiver() { return {}; }
  async createOffer() { return { type: 'offer', sdp: 'offer' }; }
  async setLocalDescription(offer) { this.localDescription = offer; }
  async getStats() { return new Map(); }
  close() { this.signalingState = 'closed'; this.iceConnectionState = 'closed'; }
}

function mount(name) {
  const state = [], refs = [], callbacks = [], effects = [];
  let stateIndex, refIndex, callbackIndex, effectIndex, pendingEffects;
  let renderQueued = false, mounted = true;
  const onTransportFailure = jest.fn();
  const scheduleRender = () => {
    if (!mounted || renderQueued) return;
    renderQueued = true;
    void Promise.resolve().then(() => {
      renderQueued = false;
      if (mounted) render();
    });
  };
  const hooks = {
    useState(initial) {
      const cell = state[stateIndex++] ??= (() => {
        const created = { value: typeof initial === 'function' ? initial() : initial };
        created.set = next => {
          const previous = created.value;
          const resolved = typeof next === 'function' ? next(previous) : next;
          if (Object.is(previous, resolved)) return;
          created.value = resolved;
          scheduleRender();
        };
        return created;
      })();
      return [cell.value, cell.set];
    },
    useRef: current => refs[refIndex++] ??= { current },
    useCallback(fn, deps) {
      const index = callbackIndex++;
      if (!sameDependencies(callbacks[index]?.deps, deps)) callbacks[index] = { fn, deps };
      return callbacks[index].fn;
    },
    useEffect(fn, deps) {
      const index = effectIndex++;
      if (!sameDependencies(effects[index]?.deps, deps)) {
        pendingEffects.push(() => {
          effects[index]?.cleanup?.();
          effects[index] = { deps, cleanup: fn() };
        });
      }
    },
  };
  const stubs = {
    'preact/hooks': hooks,
    'webrtc-adapter': {},
    'i18n.ts': { useI18n: () => ({ t }) },
    'query-client.ts': { useQueryClient: () => ({}) },
    'settings-utils.ts': {
      getGo2rtcPlaybackUrl: async (endpoint, query) =>
        ({ url: new URL(`/go2rtc/api/${endpoint}?${query}`, 'http://fixture.invalid'), lease: null }),
      getWebRTCTimeouts: async () => ({ connectionMs, iceRecoveryMs: 5000 }),
    },
    'stream-connection-gate.ts': { ...gateModule, streamConnectionGate: gate },
    'useVideoZoom.ts': { useVideoZoom: () => ({}) },
    'MobileTileGestures.tsx': { useMobileTileGestures: () => ({}) },
    'useAutoRetry.ts': { useAutoRetry: noop },
    'useLastFrame.ts': { useLastFrame: () => ({ image: null, capture: () => false }) },
    'player-telemetry.ts': { createPlayerTelemetry: () => ({ destroy: noop }) },
  };
  const loaded = { exports: {} };
  const componentDir = path.resolve(__dirname, '../js/components/preact');
  Function('module', 'exports', 'require', output)(loaded, loaded.exports, id => {
    if (id === 'preact/jsx-runtime') return require(id);
    const stub = stubs[id] || stubs[path.basename(id)];
    if (stub) return stub;
    if (id.endsWith('.tsx')) return {};
    return require(path.resolve(componentDir, id));
  });
  const video = { srcObject: null, addEventListener: noop, removeEventListener: noop };
  const attachVideo = node => {
    if (!node || typeof node !== 'object') return;
    if (Array.isArray(node)) return node.forEach(attachVideo);
    if (node.type === 'video') node.ref.current = video;
    attachVideo(node.props?.children);
  };
  const render = () => {
    stateIndex = refIndex = callbackIndex = effectIndex = 0;
    pendingEffects = [];
    attachVideo(loaded.exports.WebRTCVideoCell({
      stream: { name, status: 'Running', codec: 'hevc' }, streamId: name, audioDisabled: true,
      onTransportFailure,
    }));
    pendingEffects.forEach(run => run());
  };
  render();
  const unmount = () => {
    mounted = false;
    effects.splice(0).forEach(effect => effect.cleanup?.());
  };
  const cell = { state, onTransportFailure, unmount };
  cells.push(cell);
  return cell;
}

function deferred(signal) {
  let resolve, reject;
  const promise = new Promise((yes, no) => { resolve = yes; reject = no; });
  const abort = () => reject(new DOMException('Aborted', 'AbortError'));
  if (signal.aborted) abort();
  else signal.addEventListener('abort', abort, { once: true });
  return { promise, resolve, reject };
}

function respond(request, { status = 200, body = 'answer' } = {}) {
  request.resolve({ ok: status === 200, status, text: async () => body });
}

beforeEach(() => {
  jest.useFakeTimers();
  gate = new gateModule.StreamConnectionGate(6, 10000);
  connectionMs = 30000;
  cells = []; peers = []; requests = [];
  jest.spyOn(globalThis, 'fetch').mockImplementation(async (url, { signal }) => {
    if (url === '/api/ice-servers') return { ok: true, json: async () => ({ ice_servers: [] }) };
    const request = { ...deferred(signal), url, signal };
    requests.push(request);
    return request.promise;
  });
  originalRTCPeerConnectionDescriptor = Object.getOwnPropertyDescriptor(globalThis, 'RTCPeerConnection');
  originalRTCSessionDescriptionDescriptor = Object.getOwnPropertyDescriptor(globalThis, 'RTCSessionDescription');
  Object.defineProperty(globalThis, 'RTCPeerConnection', { configurable: true, writable: true, value: Peer });
  Object.defineProperty(globalThis, 'RTCSessionDescription', {
    configurable: true,
    writable: true,
    value: class { constructor(value) { Object.assign(this, value); } },
  });
  for (const method of ['log', 'warn', 'error', 'debug']) jest.spyOn(console, method).mockImplementation(noop);
});

afterEach(async () => {
  try {
    cells.forEach(cell => cell.unmount());
    await jest.advanceTimersByTimeAsync(0);
    expect(gate.getStats()).toEqual({ active: 0, queued: 0 });
  } finally {
    jest.clearAllTimers();
    jest.useRealTimers();
    jest.restoreAllMocks();
    if (originalRTCPeerConnectionDescriptor) {
      Object.defineProperty(globalThis, 'RTCPeerConnection', originalRTCPeerConnectionDescriptor);
    } else {
      delete globalThis.RTCPeerConnection;
    }
    if (originalRTCSessionDescriptionDescriptor) {
      Object.defineProperty(globalThis, 'RTCSessionDescription', originalRTCSessionDescriptionDescriptor);
    } else {
      delete globalThis.RTCSessionDescription;
    }
  }
});

test('four cameras can finish signaling after ten seconds within the configured deadline', async () => {
  ['2k-a', '2k-b', '4k-a', '4k-b'].forEach(mount);
  await jest.advanceTimersByTimeAsync(0);
  expect(requests).toHaveLength(4);
  respond(requests[0]); respond(requests[1]);
  await jest.advanceTimersByTimeAsync(12000);
  expect(requests.slice(2).every(request => !request.signal.aborted)).toBe(true);
  respond(requests[2]); respond(requests[3]);
  await jest.advanceTimersByTimeAsync(0);
  peers.forEach(peer => expect(peer.setRemoteDescription).toHaveBeenCalledTimes(1));
});

test('a queued camera gets its connection budget when its offer starts', async () => {
  gate = new gateModule.StreamConnectionGate(1, 60000);
  mount('first'); const queued = mount('queued');
  await jest.advanceTimersByTimeAsync(20000);
  respond(requests[0]);
  await jest.advanceTimersByTimeAsync(0);
  expect(requests).toHaveLength(2);
  await jest.advanceTimersByTimeAsync(15000);
  expect(queued.state.some(cell => cell.value === 'live.connectionTimeoutCheckNetwork')).toBe(false);
  expect(requests[1].signal.aborted).toBe(false);
  respond(requests[1]);
  await jest.advanceTimersByTimeAsync(0);
  expect(peers[1].setRemoteDescription).toHaveBeenCalledTimes(1);
});

test('the gate retains cancellation and its slot until the SDP body is read', async () => {
  mount('slow-body');
  await jest.advanceTimersByTimeAsync(0);
  const body = deferred(requests[0].signal);
  requests[0].resolve({ ok: true, status: 200, text: () => body.promise });
  await jest.advanceTimersByTimeAsync(0);
  expect(gate.getStats().active).toBe(1);
  cells[0].unmount();
  await jest.advanceTimersByTimeAsync(0);
  expect(requests[0].signal.aborted).toBe(true);
  expect(peers[0].setRemoteDescription).not.toHaveBeenCalled();
});

test('a terminal signaling failure closes the peer immediately', async () => {
  mount('failure');
  await jest.advanceTimersByTimeAsync(0);
  respond(requests[0], { status: 500, body: 'streams: codecs not matched' });
  await jest.advanceTimersByTimeAsync(0);
  expect(peers[0].signalingState).toBe('closed');
});

test('the configured connection deadline aborts requests and closes the peer', async () => {
  connectionMs = 45000;
  mount('stuck');
  await jest.advanceTimersByTimeAsync(44000);
  expect(requests[0].signal.aborted).toBe(false);
  await jest.advanceTimersByTimeAsync(1000);
  expect(requests[0].signal.aborted).toBe(true);
  expect(peers[0].signalingState).toBe('closed');
  expect(peers[0].setRemoteDescription).not.toHaveBeenCalled();
});

test('a stalled SDP body is aborted at the configured deadline', async () => {
  mount('stuck-body');
  await jest.advanceTimersByTimeAsync(0);
  const body = deferred(requests[0].signal);
  requests[0].resolve({ ok: true, status: 200, text: () => body.promise });
  await jest.advanceTimersByTimeAsync(30000);
  expect(requests[0].signal.aborted).toBe(true);
  expect(peers[0].signalingState).toBe('closed');
  expect(peers[0].setRemoteDescription).not.toHaveBeenCalled();
});

test('unmounting a queued tile prevents its offer from being sent', async () => {
  gate = new gateModule.StreamConnectionGate(1, 10000);
  mount('first'); const queued = mount('queued');
  await jest.advanceTimersByTimeAsync(0);
  expect(gate.getStats()).toEqual({ active: 1, queued: 1 });
  queued.unmount();
  respond(requests[0]);
  await jest.advanceTimersByTimeAsync(0);
  expect(requests).toHaveLength(1);
  expect(peers[1].signalingState).toBe('closed');
});

test('a transient signaling failure schedules a retry offer while still mounted', async () => {
  mount('retry');
  await jest.advanceTimersByTimeAsync(0);
  respond(requests[0], { status: 500, body: 'stream not ready' });
  await jest.advanceTimersByTimeAsync(1499);
  expect(requests).toHaveLength(1);
  expect(gate.getStats()).toEqual({ active: 0, queued: 0 });
  await jest.advanceTimersByTimeAsync(1);
  expect(requests).toHaveLength(2);
  expect(requests[1].url).toBe(requests[0].url);
  respond(requests[1]);
  await jest.advanceTimersByTimeAsync(0);
  expect(peers[0].setRemoteDescription).toHaveBeenCalledTimes(1);
});

test('unmounting during retry backoff prevents any further offer', async () => {
  const cell = mount('retry');
  await jest.advanceTimersByTimeAsync(0);
  respond(requests[0], { status: 500, body: 'stream not ready' });
  await jest.advanceTimersByTimeAsync(0);
  cell.unmount();
  await jest.advanceTimersByTimeAsync(2000);
  expect(requests).toHaveLength(1);
  expect(peers[0].signalingState).toBe('closed');
});

test('the startup deadline leaves an established peer connected', async () => {
  const cell = mount('connected');
  await jest.advanceTimersByTimeAsync(0);
  respond(requests[0]);
  await jest.advanceTimersByTimeAsync(0);
  peers[0].iceConnectionState = 'connected';
  peers[0].oniceconnectionstatechange();
  await jest.advanceTimersByTimeAsync(31000);
  expect(peers[0].signalingState).toBe('stable');
  expect(cell.state.some(state => state.value === 'live.connectionTimeoutCheckNetwork')).toBe(false);
});

test('a successful SDP exchange still times out when ICE never connects', async () => {
  const cell = mount('ice-timeout');
  await jest.advanceTimersByTimeAsync(0);
  respond(requests[0]);
  await jest.advanceTimersByTimeAsync(0);
  expect(peers[0].setRemoteDescription).toHaveBeenCalledTimes(1);
  await jest.advanceTimersByTimeAsync(30000);
  expect(peers[0].signalingState).toBe('closed');
  expect(cell.onTransportFailure).toHaveBeenCalledWith('live.connectionTimeoutCheckNetwork');
});

test('an ICE disconnect past the grace period retries WebRTC before reporting a transport failure', async () => {
  const cell = mount('recovering');
  await jest.advanceTimersByTimeAsync(0);
  respond(requests[0]);
  await jest.advanceTimersByTimeAsync(0);
  peers[0].iceConnectionState = 'connected';
  peers[0].oniceconnectionstatechange();
  peers[0].iceConnectionState = 'disconnected';
  peers[0].oniceconnectionstatechange();
  await jest.advanceTimersByTimeAsync(5000);
  await jest.advanceTimersByTimeAsync(0);
  expect(peers[0].signalingState).toBe('closed');
  expect(peers).toHaveLength(2);
  expect(requests.map(request => request.url)).toEqual([requests[0].url, requests[0].url]);
  expect(cell.onTransportFailure).not.toHaveBeenCalled();
});
