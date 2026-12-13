/**
 * LightNVR Settings Utilities
 * Provides cached access to server settings for frontend components
 */

import { fetchJSON } from '../fetch-utils.ts';
import { nowMilliseconds } from './date-utils.ts';
import type { ClientConfig } from '../types/core.ts';

// Cache for settings
let settingsCache: ClientConfig | null = null;
let settingsCacheTime = 0;
const CACHE_TTL = 60000; // 1 minute cache TTL

// In-flight promise deduplication: prevents N concurrent callers from each
// firing a separate /api/client-config request before the first response returns.
let settingsInflight: Promise<ClientConfig> | null = null;

/**
 * Test helper: reset module-level settings state.
 * This is intentionally exported so concurrency tests can start from a known
 * empty cache/in-flight baseline.
 */
export function __resetSettingsStateForTests(): void {
  settingsCache = null;
  settingsCacheTime = 0;
  settingsInflight = null;
}

/**
 * Test helper: inspect whether cache/in-flight state is currently populated.
 */
export function __getSettingsStateForTests(): {
  hasCache: boolean;
  cacheTime: number;
  hasInflight: boolean;
} {
  return {
    hasCache: settingsCache !== null,
    cacheTime: settingsCacheTime,
    hasInflight: settingsInflight !== null
  };
}

async function fetchClientSettings(forceRefresh: boolean): Promise<ClientConfig> {
  const now = nowMilliseconds();

  // Return cached settings if still valid
  if (!forceRefresh && settingsCache && (now - settingsCacheTime) < CACHE_TTL) {
    return settingsCache;
  }

  // If a fetch is already in-flight, return the same promise so all concurrent
  // callers share one request instead of firing N parallel requests.
  if (!forceRefresh && settingsInflight) {
    return settingsInflight;
  }

  const requestPromise = fetchJSON<ClientConfig>('/api/client-config', {
    timeout: 10000,
    retries: 1,
    retryDelay: 500
  }).then(settings => {
    if (settingsInflight === requestPromise) {
      settingsCache = settings;
      settingsCacheTime = nowMilliseconds();
    }
    return settings;
  }).finally(() => {
    if (settingsInflight === requestPromise) settingsInflight = null;
  });

  settingsInflight = requestPromise;
  return requestPromise;
}

/** Fetch client settings, falling back to the last known settings or defaults. */
export async function getSettings(forceRefresh = false): Promise<ClientConfig> {
  try {
    return await fetchClientSettings(forceRefresh);
  } catch (error) {
    console.error('Failed to fetch settings:', error);
    if (settingsCache) {
      console.warn('Using stale cached settings');
      return settingsCache;
    }
    return getDefaultSettings();
  }
}

/**
 * Get the go2rtc API port from settings
 * @returns {Promise<number>} - go2rtc API port
 */
export async function getGo2rtcApiPort(): Promise<number> {
  const settings = await getSettings();
  return settings.go2rtc_api_port || 1984; // Default to 1984 if not set
}

/**
 * HTTP media signaling uses LightNVR's fixed public proxy prefix. The server
 * translates this to any overridden upstream go2rtc api.base_path.
 */
export async function getGo2rtcBaseUrl(): Promise<string> {
  return `${window.location.origin}/go2rtc`;
}

/** Get the same-origin WebSocket base URL for MSE streaming. */
export async function getGo2rtcWebSocketUrl(): Promise<string> {
  const protocol = window.location.protocol === 'https:' ? 'wss:' : 'ws:';
  return `${protocol}//${window.location.host}/go2rtc`;
}

/**
 * A playback URL plus its direct-playback lease. The lease travels separately
 * so callers that can set HTTP headers send it as `Authorization: Bearer`;
 * clients that cannot (WebSocket) append it to the query instead.
 * `lease` is null when the dashboard proxy route is used.
 */
export interface Go2rtcPlaybackUrl {
  url: URL;
  lease: string | null;
}

/** Build a playback URL for the viewer's authorized camera and transport. */
export async function getGo2rtcPlaybackUrl(
  path: string,
  query: URLSearchParams,
  signal?: AbortSignal,
  needsTalkback = false
): Promise<Go2rtcPlaybackUrl> {
  const settings = await getSettings();
  const direct = !!settings.go2rtc_direct_playback && !needsTalkback;
  const url = new URL(`${direct ? '/go2rtc-playback' : '/go2rtc'}/api/${path}`, window.location.origin);
  url.search = query.toString();
  if (!direct) return { url, lease: null };
  const source = new URLSearchParams({ src: query.get('src') ?? '' });
  const { lease } = await fetchJSON<{ lease: string }>(`/api/live/direct-playback/lease?${source}`, {
    method: 'POST',
    cache: 'no-store',
    sensitive: true,
    retries: 0,
    signal,
  });
  if (!lease) throw new Error('Playback lease missing');
  return { url, lease };
}

// Default browser-side WebRTC live-view timeouts (milliseconds). These mirror
// the server defaults in include/core/config.h and are used when /api/client-config
// does not supply values (older server, fetch failure).
const DEFAULT_WEBRTC_CONNECTION_TIMEOUT_MS = 30000;
const DEFAULT_WEBRTC_ICE_RECOVERY_TIMEOUT_MS = 5000;

/**
 * Get the WebRTC live-view timeouts (in milliseconds) from server settings.
 * Lets Docker/stock-image users tune connection timeouts via lightnvr.ini,
 * env vars, or the settings API without rebuilding the web bundle.
 * @returns {Promise<{connectionMs: number, iceRecoveryMs: number}>}
 */
export async function getWebRTCTimeouts(): Promise<{ connectionMs: number; iceRecoveryMs: number }> {
  try {
    const settings = await getSettings();
    const connectionMs = Number(settings.webrtc_connection_timeout_ms);
    const iceRecoveryMs = Number(settings.webrtc_ice_recovery_timeout_ms);
    return {
      connectionMs: Number.isFinite(connectionMs) && connectionMs >= 1000
        ? connectionMs : DEFAULT_WEBRTC_CONNECTION_TIMEOUT_MS,
      iceRecoveryMs: Number.isFinite(iceRecoveryMs) && iceRecoveryMs >= 0
        ? iceRecoveryMs : DEFAULT_WEBRTC_ICE_RECOVERY_TIMEOUT_MS
    };
  } catch (err) {
    return {
      connectionMs: DEFAULT_WEBRTC_CONNECTION_TIMEOUT_MS,
      iceRecoveryMs: DEFAULT_WEBRTC_ICE_RECOVERY_TIMEOUT_MS
    };
  }
}

/**
 * Get default settings (used as fallback)
 * @returns {Object} - Default settings object
 */
function getDefaultSettings(): ClientConfig {
  return {
    go2rtc_enabled: true,
    go2rtc_api_port: 1984,
    go2rtc_base_path: '/go2rtc',
    audio_disabled: false,
    auto_disabled: false,
    webrtc_disabled: false,
    hls_disabled: false,
    mse_disabled: false,
    web_port: 8080,
    web_bind_ip: "0.0.0.0",
    web_auth_enabled: true, // Default to auth enabled for safety
    demo_mode: false,
    webrtc_connection_timeout_ms: DEFAULT_WEBRTC_CONNECTION_TIMEOUT_MS,
    webrtc_ice_recovery_timeout_ms: DEFAULT_WEBRTC_ICE_RECOVERY_TIMEOUT_MS
  };
}

// Cache for go2rtc availability check
let go2rtcAvailableCache: boolean | null = null;
let go2rtcAvailableCacheTime = 0;
// 5-minute TTL: go2rtc doesn't go up/down during normal viewing sessions.
// A short TTL caused false-negative health checks when go2rtc was busy serving
// many streams — the check timed out, flipped the cache to false, and caused
// a stampede of re-registration requests from HLS.js error-recovery loops.
const GO2RTC_CACHE_TTL = 300000;

// In-flight promise deduplication for go2rtc availability checks
let go2rtcAvailableInflight: Promise<boolean> | null = null;

/**
 * Check if go2rtc is available and responding
 * Uses LightNVR's authenticated, non-sensitive readiness value. This avoids
 * exposing go2rtc's stream inventory and does not make every viewer probe the
 * media process directly.
 * @param {boolean} forceRefresh - Force refresh the cache
 * @returns {Promise<boolean>} - true if go2rtc is available
 */
export async function isGo2rtcAvailable(forceRefresh: boolean = false): Promise<boolean> {
  const now = nowMilliseconds();

  // Return cached result if still valid
  if (!forceRefresh && go2rtcAvailableCache !== null && (now - go2rtcAvailableCacheTime) < GO2RTC_CACHE_TTL) {
    return go2rtcAvailableCache;
  }

  // Share a single in-flight request among all concurrent callers
  if (!forceRefresh && go2rtcAvailableInflight) {
    return go2rtcAvailableInflight;
  }

  // A failed refresh can only extend the cached result if the settings
  // snapshot it started with is still current. A successful check must use
  // the snapshot that won the settings refresh.
  let sourceSettings = settingsCache;
  const requestPromise = fetchClientSettings(forceRefresh)
    .then(settings => {
      sourceSettings = settings;
      const available = settings.go2rtc_available === true;
      if (!available) {
        console.warn('go2rtc is not currently ready');
      }
      return available;
    })
    .catch(error => {
      // If we previously confirmed go2rtc was up, treat a timeout/network error
      // as a transient false positive rather than declaring the service down.
      // go2rtc under load (e.g. 60+ simultaneous HLS streams) may be slow to
      // respond to health checks even though it is serving streams correctly.
      if (go2rtcAvailableCache === true) {
        console.warn(`go2rtc health check failed (${(error as Error).message}) but was previously available — assuming still up`);
        return true;
      }
      console.warn('go2rtc is not available:', (error as Error).message);
      return false;
    })
    .then(available => {
      if (go2rtcAvailableInflight === requestPromise && settingsCache === sourceSettings) {
        go2rtcAvailableCache = available;
        go2rtcAvailableCacheTime = nowMilliseconds();
      }
      return available;
    })
    .finally(() => {
      if (go2rtcAvailableInflight === requestPromise) {
        go2rtcAvailableInflight = null;
      }
    });

  go2rtcAvailableInflight = requestPromise;
  return requestPromise;
}

/**
 * Check if go2rtc is enabled in settings
 * This checks the configuration setting (not runtime availability)
 * @returns {Promise<boolean>} - true if go2rtc is enabled in settings
 */
export async function isGo2rtcEnabled(): Promise<boolean> {
  const settings = await getSettings();
  // Default to true for backward compatibility
  return settings.go2rtc_enabled !== undefined ? settings.go2rtc_enabled : true;
}

/**
 * Check if force native HLS is enabled in settings
 * When enabled, the web interface uses lightNVR's native FFmpeg-based HLS
 * instead of go2rtc's HLS, even when go2rtc is running.
 * @returns {Promise<boolean>} - true if force native HLS is enabled
 */
export async function isForceNativeHls(): Promise<boolean> {
  const settings = await getSettings();
  return settings.go2rtc_force_native_hls === true;
}

/**
 * Clear the settings cache
 */
export function clearSettingsCache(): void {
  settingsCache = null;
  settingsCacheTime = 0;
  settingsInflight = null;
  go2rtcAvailableCache = null;
  go2rtcAvailableCacheTime = 0;
  go2rtcAvailableInflight = null;
}
