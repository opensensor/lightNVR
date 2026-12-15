jest.mock('../js/fetch-utils.ts', () => ({ fetchJSON: jest.fn() }));
const { fetchJSON } = require('../js/fetch-utils.ts');
const { clearSettingsCache, getSettings, getGo2rtcBaseUrl, getGo2rtcWebSocketUrl, getGo2rtcPlaybackUrl, isGo2rtcAvailable } = require('../js/utils/settings-utils.ts');

beforeEach(() => {
  global.window = { location: {
    protocol: 'http:', hostname: 'camera.test', host: 'camera.test:8080',
    origin: 'http://camera.test:8080'
  } };
});

test.each(['/foo', '/nested/go2rtc', '', '/go2rtc'])('HTTP playback uses the public proxy with upstream prefix %j', async (prefix) => {
  fetchJSON.mockResolvedValue({ go2rtc_api_port: 31984, go2rtc_base_path: prefix });
  await getSettings(true);
  expect(await getGo2rtcBaseUrl()).toBe(`http://camera.test:8080/go2rtc`);
  expect(await getGo2rtcWebSocketUrl()).toBe('ws://camera.test:8080/go2rtc');
});

test('HTTPS playback uses the public HTTP and WebSocket proxy', async () => {
  window.location.protocol = 'https:';
  window.location.origin = 'https://camera.test:8080';
  fetchJSON.mockResolvedValue({ go2rtc_base_path: '/foo' });
  await getSettings(true);
  expect(await getGo2rtcBaseUrl()).toBe('https://camera.test:8080/go2rtc');
  expect(await getGo2rtcWebSocketUrl()).toBe('wss://camera.test:8080/go2rtc');
});

test('older servers retain the default prefix', async () => {
  fetchJSON.mockResolvedValue({});
  await getSettings(true);
  expect(await getGo2rtcBaseUrl()).toBe('http://camera.test:8080/go2rtc');
});

test('an older request cannot overwrite settings from a completed refresh', async () => {
  let finishOlder;
  fetchJSON.mockReturnValueOnce(new Promise(resolve => { finishOlder = resolve; }));
  const older = getSettings(true);
  const refreshed = { go2rtc_direct_playback: true };
  fetchJSON.mockResolvedValueOnce(refreshed);
  expect(await getSettings(true)).toBe(refreshed);

  finishOlder({ go2rtc_direct_playback: false });
  await older;
  expect(await getSettings()).toBe(refreshed);
});

test('an older response cannot displace a refresh that is still pending', async () => {
  clearSettingsCache();
  fetchJSON.mockClear();
  let finishOlder, finishRefresh;
  fetchJSON.mockReturnValueOnce(new Promise(resolve => { finishOlder = resolve; }));
  fetchJSON.mockReturnValueOnce(new Promise(resolve => { finishRefresh = resolve; }));

  const older = getSettings();
  const refresh = getSettings(true);
  const stale = { go2rtc_available: false };
  finishOlder(stale);
  expect(await older).toBe(stale);

  const concurrent = getSettings();
  expect(fetchJSON).toHaveBeenCalledTimes(2);
  const fresh = { go2rtc_available: true };
  finishRefresh(fresh);
  expect(await refresh).toBe(fresh);
  expect(await concurrent).toBe(fresh);
  expect(await getSettings()).toBe(fresh);
});

test('concurrent settings callers share one fetch and receive its result', async () => {
  clearSettingsCache();
  fetchJSON.mockClear();
  const settings = { go2rtc_available: true };
  fetchJSON.mockResolvedValueOnce(settings);

  const first = getSettings();
  const second = getSettings();
  expect(fetchJSON).toHaveBeenCalledTimes(1);
  expect(await first).toBe(settings);
  expect(await second).toBe(settings);
  expect(fetchJSON).toHaveBeenCalledTimes(1);
});

test('a rejected shared settings request lets a later caller retry', async () => {
  clearSettingsCache();
  fetchJSON.mockClear();
  fetchJSON.mockRejectedValueOnce(new Error('temporary request failure'));

  const first = getSettings();
  const second = getSettings();
  expect(fetchJSON).toHaveBeenCalledTimes(1);
  const fallback = expect.objectContaining({ go2rtc_api_port: 1984 });
  expect(await Promise.all([first, second])).toEqual([fallback, fallback]);

  const recovered = { go2rtc_api_port: 31984 };
  fetchJSON.mockResolvedValueOnce(recovered);
  expect(await getSettings()).toBe(recovered);
  expect(fetchJSON).toHaveBeenCalledTimes(2);
});

test('a pending settings request cannot refill a cleared cache', async () => {
  clearSettingsCache();
  fetchJSON.mockClear();
  let finishOlder;
  fetchJSON.mockReturnValueOnce(new Promise(resolve => { finishOlder = resolve; }));
  const request = getSettings();

  clearSettingsCache();
  const older = { go2rtc_available: false };
  finishOlder(older);
  expect(await request).toBe(older);

  const refreshed = { go2rtc_available: true };
  fetchJSON.mockResolvedValueOnce(refreshed);
  expect(await getSettings()).toBe(refreshed);
  expect(fetchJSON).toHaveBeenCalledTimes(2);
});

test('an older readiness check cannot overwrite a completed go2rtc refresh', async () => {
  clearSettingsCache();
  let finishOlder;
  fetchJSON.mockReturnValueOnce(new Promise(resolve => { finishOlder = resolve; }));
  const older = isGo2rtcAvailable(true);
  fetchJSON.mockResolvedValueOnce({ go2rtc_available: false });
  expect(await isGo2rtcAvailable(true)).toBe(false);

  finishOlder({ go2rtc_available: true });
  expect(await older).toBe(true);
  expect(await isGo2rtcAvailable()).toBe(false);
});

test('go2rtc readiness ignores a result superseded by a client settings refresh', async () => {
  clearSettingsCache();
  let finishOlder;
  fetchJSON.mockReturnValueOnce(new Promise(resolve => { finishOlder = resolve; }));
  const older = isGo2rtcAvailable(true);
  fetchJSON.mockResolvedValueOnce({ go2rtc_available: false });
  await getSettings(true);

  finishOlder({ go2rtc_available: true });
  expect(await older).toBe(true);
  expect(await isGo2rtcAvailable()).toBe(false);
});

test('a failed readiness refresh keeps a previously confirmed go2rtc service available', async () => {
  clearSettingsCache();
  fetchJSON.mockResolvedValueOnce({ go2rtc_available: true });
  expect(await isGo2rtcAvailable(true)).toBe(true);

  // Settings can have a more recent snapshot than the readiness cache.
  const lastSettings = { go2rtc_available: false };
  fetchJSON.mockResolvedValueOnce(lastSettings);
  await getSettings(true);

  fetchJSON.mockRejectedValueOnce(new Error('temporary request failure'));
  expect(await isGo2rtcAvailable(true)).toBe(true);

  fetchJSON.mockRejectedValueOnce(new Error('temporary request failure'));
  expect(await getSettings(true)).toBe(lastSettings);
});

test('direct playback exchanges a lease for the selected substream', async () => {
  fetchJSON.mockResolvedValueOnce({ go2rtc_direct_playback: true });
  await getSettings(true);
  fetchJSON.mockResolvedValueOnce({ lease: 'test-lease' });
  const { url, lease } = await getGo2rtcPlaybackUrl('ws', new URLSearchParams({ src: 'Front door_sub' }));
  expect(url.pathname).toBe('/go2rtc-playback/api/ws');
  expect(url.searchParams.get('src')).toBe('Front door_sub');
  expect(url.searchParams.get('lease')).toBeNull();
  expect(lease).toBe('test-lease');
  expect(fetchJSON).toHaveBeenLastCalledWith('/api/live/direct-playback/lease?src=Front+door_sub',
    expect.objectContaining({ method: 'POST', sensitive: true, cache: 'no-store' }));
});

test('WebRTC talkback continues over the dashboard route', async () => {
  fetchJSON.mockResolvedValueOnce({ go2rtc_direct_playback: true });
  await getSettings(true);
  fetchJSON.mockClear();
  const { url, lease } = await getGo2rtcPlaybackUrl('webrtc', new URLSearchParams({ src: 'front-door' }), undefined, true);
  expect(url.pathname).toBe('/go2rtc/api/webrtc');
  expect(url.searchParams.get('src')).toBe('front-door');
  expect(lease).toBeNull();
  expect(fetchJSON).not.toHaveBeenCalled();
});
