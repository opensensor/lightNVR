import { refreshStream } from '../../api/mediaLifecycle.ts';
/**
 * HLSVideoCell Component
 * A self-contained component for displaying an HLS video stream
 */

import { useState, useEffect, useLayoutEffect, useRef } from 'preact/hooks';
import { DetectionOverlay, drawDetectionsOnCanvas } from './DetectionOverlay.tsx';
import { SnapshotButton } from './SnapshotManager.tsx';
import { ManualRecordingButton } from './ManualRecordingButton.tsx';
import { LoadingIndicator } from './LoadingIndicator.tsx';
import { showStatusMessage } from './ToastContainer.tsx';
import { PTZControls } from './PTZControls.tsx';
import { DayNightControl } from './DayNightControl.tsx';
import { ConfirmDialog } from './UI.tsx';
import { getGo2rtcPlaybackUrl, isGo2rtcAvailable, isGo2rtcEnabled, isForceNativeHls } from '../../utils/settings-utils.ts';
import { formatFilenameTimestamp } from '../../utils/date-utils.ts';
import { forceNavigation } from '../../utils/navigation-utils.ts';
import { formatUtils } from './recordings/formatUtils.ts';
import { useI18n } from '../../i18n.ts';
import { useQueryClient } from '../../query-client.ts';
import { createPlayerTelemetry } from '../../utils/player-telemetry.ts';
import { useAutoRetry } from './useAutoRetry.ts';
import { useVideoZoom } from './useVideoZoom.ts';
import { streamConnectionGate, priorityForStreamStatus, isGateTimeout, isGateAbort } from '../../utils/stream-connection-gate.ts';
import { LiveTileStatus } from './LiveTileStatus.tsx';
import { PictureInPictureButton } from './PictureInPictureButton.tsx';
import { getNativeFullscreenElement } from './fullscreenApi.ts';
import {
  shouldToggleFullscreenFromTap,
  shouldToggleFullscreenFromDoubleClick,
} from './useAlwaysFullscreenOnTap.ts';
import { MobileTileContextMenu, useMobileTileGestures } from './MobileTileGestures.tsx';
import { TileAudioButton } from './TileAudioButton.tsx';
import { FisheyeEptzCanvas } from './FisheyeEptzCanvas.tsx';
import { isEptzEnabled } from '../../utils/eptz-config.ts';
import { useLastFrame } from './live/useLastFrame.ts';
import { lastFrameOverlayBackground } from './live/lastFrame.ts';
import { LastFrameBackdrop, LastFrameCaption } from './live/LastFrameFallback.tsx';
import type { DetectionOverlayHandle } from './DetectionOverlay.tsx';
import type {
  HlsMode,
  LiveTransportCellProps,
  VendorFullscreenDocument,
} from '../../types/live-transport.ts';
import Hls from 'hls.js';
import type { LoaderContext } from 'hls.js';
import { clickOnActivationKey } from '../../utils/a11y.ts';

/**
 * HLSVideoCell component
 * @param {Object} props - Component props
 * @param {Object} props.stream - Stream object
 * @param {Function} props.onToggleFullscreen - Fullscreen toggle handler
 * @param {string} props.streamId - Stream ID for stable reference
 * @returns {JSX.Element} HLSVideoCell component
 */
export function HLSVideoCell({
  stream,
  streamId,
  useSubStream = false,
  onToggleFullscreen,
  showLabels = true,
  showControls = true,
  globalShowDetections = true,
  alwaysFullscreenOnTap = false,
  showLastImage = true,
  onRequestReorder,
  mobileGesturesDisabled = false,
  audioDisabled = false,
  onTransportFailure
}: LiveTransportCellProps) {
  const { t } = useI18n();
  const queryClient = useQueryClient();

  // Component state
  const [isLoading, setIsLoading] = useState(true);
  const [error, setError] = useState<string | null>(null);
  const [isPlaying, setIsPlaying] = useState(false);
  const [audioEnabled, setAudioEnabled] = useState(false);
  const [retryCount, setRetryCount] = useState(0);
  const [showRefreshConfirm, setShowRefreshConfirm] = useState(false);

  // Privacy mode state
  // showPrivacyConfirm: whether the "pause for privacy" confirmation overlay is visible
  // privacyActive: mirrors stream.privacy_mode (initialised from server, updated on toggle)
  // isTogglingEnabled: true while API call in flight
  const [showPrivacyConfirm, setShowPrivacyConfirm] = useState(false);
  const [privacyActive, setPrivacyActive] = useState(!!stream.privacy_mode);
  const [isTogglingEnabled, setIsTogglingEnabled] = useState(false);
  const canControlPrivacy = stream.can_control_privacy !== false;
  const privacyResumeButtonRef = useRef<HTMLButtonElement | null>(null);
  const hadPrivacyFocusRef = useRef(false);
  const previousFocusedElementRef = useRef<HTMLElement | null>(null);
  const tileContainerRef = useRef<HTMLDivElement | null>(null);

  useEffect(() => {
    if (privacyActive) {
      const focused = document.activeElement;
      const container = tileContainerRef.current;
      const focusedInTile = focused instanceof Node && !!container?.contains(focused);
      if (!focusedInTile && focused !== document.body) {
        hadPrivacyFocusRef.current = false;
        previousFocusedElementRef.current = null;
        return;
      }

      if (!hadPrivacyFocusRef.current) {
        previousFocusedElementRef.current = focused instanceof HTMLElement && focused !== document.body
          ? focused : null;
      }
      privacyResumeButtonRef.current?.focus();
      hadPrivacyFocusRef.current = true;
      return;
    }

    if (!hadPrivacyFocusRef.current) return;
    if (document.activeElement !== privacyResumeButtonRef.current &&
        document.activeElement !== document.body) {
      hadPrivacyFocusRef.current = false;
      previousFocusedElementRef.current = null;
      return;
    }

    hadPrivacyFocusRef.current = false;
    const previous = previousFocusedElementRef.current;
    if (previous && previous.isConnected) {
      previous.focus();
    } else {
      tileContainerRef.current?.focus();
    }
    previousFocusedElementRef.current = null;
  }, [privacyActive]);

  useEffect(() => {
    setPrivacyActive(!!stream.privacy_mode);
  }, [streamId, stream.name, stream.privacy_mode]);

  // HLS source state: 'go2rtc' (go2rtc's dynamic HLS), 'native' (lightNVR FFmpeg-based HLS), or 'failed'
  // Default to native lightNVR HLS (reliable, always running when streaming enabled)
  // go2rtc mode is used only when the backend reports go2rtc is available for this stream
  const [hlsMode, setHlsMode] = useState<HlsMode>(() => {
    return stream && stream.go2rtc_hls_available ? 'go2rtc' : 'native';
  });

  // Reset transport mode when stream identity changes.
  // This avoids carrying over fallback mode between different streams while
  // preserving runtime fallback decisions within the same stream instance.
  useEffect(() => {
    setHlsMode(stream && stream.go2rtc_hls_available ? 'go2rtc' : 'native');
  }, [streamId, stream?.name, stream?.go2rtc_hls_available]);

  // PTZ controls state
  const [showPTZControls, setShowPTZControls] = useState(false);

  // Detection overlay visibility state (per-camera toggle, constrained by global toggle)
  const [localShowDetections, setLocalShowDetections] = useState(true);
  const showDetections = globalShowDetections && localShowDetections;

  // Digital zoom: scroll to zoom, drag to pan, pinch on touch (#465).
  const eptzEnabled = isEptzEnabled(stream.eptz_config);
  const zoom = useVideoZoom({ enabled: !eptzEnabled });

  // Refs
  const videoRef = useRef<HTMLVideoElement | null>(null);
  const cellRef = useRef<HTMLDivElement | null>(null);
  const hlsPlayerRef = useRef<Hls | null>(null);
  const detectionOverlayRef = useRef<DetectionOverlayHandle | null>(null);
  const fatalErrorCountRef = useRef(0);  // Track consecutive fatal error recovery attempts
  const recoveringRef = useRef(false);   // True when we're in the middle of error recovery (prevents counter reset)
  const hlsUrlRef = useRef<string | null>(null);        // Master manifest URL — stored for session-expiry recovery
  const prevStatusRef = useRef(stream.status); // Track previous stream status for transition detection
  const cellAbortRef = useRef<AbortController | null>(null);     // Cancels a queued/in-flight gated preflight on unmount
  const audioEnabledRef = useRef(false);
  const audioPlayRequestTokenRef = useRef(0); // Guards against stale play() rejection mutating newer audio/player state
  const manualPlayRequestTokenRef = useRef(0); // Guards the play overlay across retries and stream changes
  // Last known image behind the error overlay (#974). Declared before the
  // effects below so its unmount cleanup runs first.
  const lastFrame = useLastFrame({ streamName: stream.name, videoRef, hasError: !!error, enabled: showLastImage });
  const handleMobileAudioToggle = () => {
    if (audioDisabled) return;
    const nextEnabled = !audioEnabledRef.current;
    audioEnabledRef.current = nextEnabled;
    const requestToken = ++audioPlayRequestTokenRef.current;
    setAudioEnabled(nextEnabled);
    const videoEl = videoRef.current;
    if (videoEl) {
      videoEl.muted = !nextEnabled;
      if (nextEnabled) {
        videoEl.play().catch(() => {
          // Only rollback if this rejection still matches the latest request
          // and the same video element is still active.
          if (
            requestToken !== audioPlayRequestTokenRef.current ||
            videoRef.current !== videoEl ||
            !audioEnabledRef.current
          ) {
            return;
          }
          videoEl.muted = true;
          audioEnabledRef.current = false;
          setAudioEnabled(false);
        });
      }
    }
    if (nextEnabled) {
      window.dispatchEvent(new CustomEvent('lightnvr:tile-audio-enabled', {
        detail: { streamName: stream.name },
      }));
    }
  };
  const mobileGestures = useMobileTileGestures({
    streamName: stream.name,
    cellRef,
    videoRef,
    audioEnabled,
    onToggleAudio: audioDisabled ? undefined : handleMobileAudioToggle,
    onRequestReorder,
    disabled: zoom.isZoomed || mobileGesturesDisabled,
  });

  useEffect(() => {
    if (!audioDisabled) return;
    audioPlayRequestTokenRef.current++;
    audioEnabledRef.current = false;
    setAudioEnabled(false);
    if (videoRef.current) videoRef.current.muted = true;
  }, [audioDisabled]);

  /**
   * Refresh the stream's go2rtc registration
   * This is useful when HLS connections fail due to stale go2rtc state
   * @returns {Promise<boolean>} true if refresh was successful
   */
  const refreshStreamRegistration = async () => {
    if (!stream?.name) {
      console.warn('Cannot refresh stream: no stream name');
      return false;
    }

    try {
      console.log(`Refreshing go2rtc registration for stream ${stream.name}`);
      await refreshStream(stream.name);
      return true;
    } catch (err) {
      console.error(`Error refreshing stream ${stream.name}:`, err);
      return false;
    }
  };

  // Initialize HLS player when component mounts or retry is triggered
  useEffect(() => {
    if (privacyActive) {
      console.log(`[HLS ${stream?.name ?? 'unknown'}] Skipping init - privacy mode active`);
      setIsPlaying(false);
      setIsLoading(false);
      setError(null);
      return;
    }

    if (!stream || !stream.name) {
      console.warn(`[HLS] Skipping init - no stream data`);
      return;
    }

    console.log(`[HLS ${stream.name}] useEffect triggered, videoRef:`, !!videoRef.current, 'retryCount:', retryCount);

    // Effective stream name for go2rtc source — use sub-stream in grid view
    const effectiveName = useSubStream ? `${stream.name}_sub` : stream.name;

    // Track if component is still mounted - using ref for stable access in callbacks
    let isMounted = true;
    let initTimeout: number | null = null;

    // Store event listener references for cleanup (native HLS case)
    let nativeLoadedHandler: (() => void) | null = null;
    let nativePlayingHandler: (() => void) | null = null;
    let nativeErrorHandler: (() => void) | null = null;
    let playbackProgressCleanup: (() => void) | null = null;

    // Async initialization function - MUST be defined before doInit to avoid TDZ errors
    const initHls = async () => {
      let hlsStreamUrl: string;
      let usingGo2rtc = false;
      // Recovery callbacks also run for the force-native branch below.
      let go2rtcEnabled = false;
      // Direct-playback lease for the current go2rtc session. Tracked outside
      // the manifest URL so HTTP requests authenticate with a header instead
      // of leaking the lease into URLs (browser history, proxy logs). The
      // hls.js loader and the manifest preflight read this at request time,
      // so a lease refreshed during recovery is picked up automatically.
      let playbackLease: string | null = null;

      const go2rtcManifestUrl = async () => {
        const query = new URLSearchParams({ src: effectiveName, mp4: 'flac' });
        if (audioDisabled) query.set('video', '');
        const playback = await getGo2rtcPlaybackUrl('stream.m3u8', query, cellAbortRef.current?.signal);
        playbackLease = playback.lease;
        return playback.url.toString();
      };

      // Check if force native HLS is enabled in settings.
      // When enabled, always use lightNVR's native FFmpeg-based HLS regardless of go2rtc state.
      const forceNative = await isForceNativeHls();
      if (!isMounted) return;

      if (forceNative) {
        hlsStreamUrl = `/hls/${encodeURIComponent(stream.name)}/index.m3u8`;
        setHlsMode('native');
        console.log(`[HLS ${stream.name}] Force native HLS enabled, using: ${hlsStreamUrl}`);
      } else {
      // Check if go2rtc is enabled in runtime settings.
      // When enabled, we NEVER fall back to ffmpeg HLS - it's go2rtc or nothing.
      go2rtcEnabled = await isGo2rtcEnabled();
      if (!isMounted) return;

      // If go2rtc is enabled in settings, always use go2rtc mode regardless of initial hlsMode.
      // This handles the case where stream.go2rtc_hls_available was false (e.g. when toggling
      // from MSE to HLS) but go2rtc is actually running and available.
      let effectiveMode = hlsMode;
      if (go2rtcEnabled && effectiveMode === 'native') {
        effectiveMode = 'go2rtc';
        setHlsMode('go2rtc');
      }

      // Determine which HLS source to use based on effective mode
      if (effectiveMode === 'go2rtc') {
        // Check if go2rtc is actually available before trying to use it
        const go2rtcReady = await isGo2rtcAvailable();
        if (!isMounted) return;

        if (go2rtcReady) {
          hlsStreamUrl = await go2rtcManifestUrl();
          usingGo2rtc = true;

          if (!isMounted) return;
        } else if (go2rtcEnabled) {
          // go2rtc is enabled but not responding - do NOT fall back to ffmpeg HLS
          console.error(`[HLS ${stream.name}] go2rtc is enabled but not responding - no fallback to ffmpeg HLS`);
          setError(t('live.go2rtcNotRespondingRetry'));
          setIsLoading(false);
          return;
        } else {
          // go2rtc is not enabled - use native lightNVR HLS
          console.warn(`[HLS ${stream.name}] go2rtc is not available, using native lightNVR HLS`);
          hlsStreamUrl = `/hls/${encodeURIComponent(stream.name)}/index.m3u8`;
          setHlsMode('native');
          console.log(`[HLS ${stream.name}] Using native lightNVR HLS: ${hlsStreamUrl}`);
        }
      } else if (effectiveMode === 'native') {
        // Use lightNVR's FFmpeg-based HLS endpoint directly
        hlsStreamUrl = `/hls/${encodeURIComponent(stream.name)}/index.m3u8`;
        console.log(`[HLS ${stream.name}] Using native lightNVR HLS: ${hlsStreamUrl}`);
      } else {
        // Mode is 'failed' - don't attempt anything
        console.error(`[HLS ${stream.name}] All HLS modes have failed`);
        setError(t('live.hlsStreamingUnavailableBoth'));
        setIsLoading(false);
        return;
      }
      } // end of !forceNative else block

      // Store master manifest URL so network-error recovery can reload from it
      // (go2rtc sessions expire after 5 s of inactivity; reloading the master
      // manifest creates a fresh session instead of retrying the stale one).
      hlsUrlRef.current = hlsStreamUrl;
      let corsPreflightSucceeded = false;

      // Preflight the manifest through the shared connection gate before
      // spinning up a player. go2rtc holds this request open while it dials
      // the camera's RTSP source, so an offline camera fails fast here
      // (bounded by the gate timeout) instead of pinning one of the
      // browser's per-host connections under hls.js retry loops. For native
      // HLS this also bounds concurrent FFmpeg session spin-ups (replaces
      // the old 300ms per-cell stagger). Transient failures fall through to
      // hls.js, whose own retry policy handles them.
      try {
        const preflight = await streamConnectionGate.run(
          async (signal) => {
            const headers: Record<string, string> = playbackLease
              ? { Authorization: `Bearer ${playbackLease}` }
              : {};
            const response = await fetch(hlsStreamUrl, { signal, headers });
            // fetch resolves at headers; keep the gate slot and timeout until
            // the manifest or error response body has finished arriving.
            const bodyText = await response.text();
            return { ok: response.ok, status: response.status, bodyText };
          },
          {
            priority: priorityForStreamStatus(stream.status),
            signal: cellAbortRef.current ? cellAbortRef.current.signal : undefined
          }
        );
        // A successful cross-origin fetch proves the endpoint permits anonymous CORS.
        corsPreflightSucceeded = true;
        if (!preflight.ok) {
          const isSourceUnreachable = /dial tcp|no route to host|connection refused|connect:/i.test(preflight.bodyText);
          if (isSourceUnreachable) {
            console.error(`[HLS ${stream.name}] Manifest preflight: source unreachable (${preflight.status}): ${preflight.bodyText}`);
            if (isMounted) {
              setError(t('live.cannotConnectToSource'));
              setIsLoading(false);
            }
            return;
          }
          // Non-OK but not clearly offline (e.g. session race) — let hls.js retry
          console.warn(`[HLS ${stream.name}] Manifest preflight returned ${preflight.status}, continuing to player`);
        }
      } catch (err) {
        if (isGateAbort(err)) return; // unmounted / superseded
        if (isGateTimeout(err)) {
          console.warn(`[HLS ${stream.name}] Manifest preflight timed out — treating source as unreachable`);
          if (isMounted) {
            setError(t('live.cannotConnectToSource'));
            setIsLoading(false);
          }
          return;
        }
        // Network-level failure — let hls.js surface it through its own path
        console.warn(`[HLS ${stream.name}] Manifest preflight failed (${(err as Error).message}), continuing to player`);
      }
      if (!isMounted) return;

      // Check if HLS.js is supported
      if (Hls.isSupported()) {
        console.log(`Using HLS.js for stream ${stream.name} (mode: ${usingGo2rtc ? 'go2rtc' : 'native'})`);

        // Shared low-memory budget: keep only a small forward buffer and zero back-buffer.
        // backBufferLength: 0 removes played media from the buffer as playback advances,
        // which helps reduce memory pressure across many concurrent streams.
        const sharedMemoryConfig = {
          maxBufferLength: 4,        // seconds of forward buffer (default: 30)
          maxMaxBufferLength: 8,     // hard ceiling (default: 600)
          backBufferLength: 0,       // discard played frames immediately (default: Infinity)
          enableWorker: true,
          lowLatencyMode: false,
          startLevel: 0,
          debug: false,
        };

        // go2rtc mode: low-latency live source, keep latency tight
        // Native mode: FFmpeg file-based segments, slightly more tolerant retry settings.
        const directRequest = (source: string) => {
          const url = new URL(source, window.location.href);
          if (url.origin !== window.location.origin || !url.pathname.startsWith('/go2rtc-playback/api/')) {
            return null;
          }
          // The fork includes the session lease in child playlist and segment
          // URLs for clients such as native HLS. Send it in the header instead.
          const lease = url.searchParams.get('lease') ?? playbackLease;
          if (!lease) return null;
          url.searchParams.delete('lease');
          return { url, authorization: `Bearer ${lease}` };
        };
        const hlsConfig = usingGo2rtc ? {
          ...sharedMemoryConfig,
          fetchSetup: (context: LoaderContext, initParams: RequestInit) => {
            const request = directRequest(context.url);
            if (!request) return new Request(context.url, initParams);
            const headers = new Headers(initParams.headers);
            headers.set('Authorization', request.authorization);
            return new Request(request.url, { ...initParams, headers });
          },
          xhrSetup: (xhr: XMLHttpRequest, url: string) => {
            const request = directRequest(url);
            if (!request) return;
            xhr.open('GET', request.url, true);
            xhr.setRequestHeader('Authorization', request.authorization);
          },
          liveSyncDurationCount: 2,
          liveMaxLatencyDurationCount: 6,
          liveDurationInfinity: true,
        } : {
          ...sharedMemoryConfig,
          liveSyncDurationCount: 3,
          liveMaxLatencyDurationCount: 10,
          liveDurationInfinity: true,
          fragLoadingTimeOut: 20000,
          manifestLoadingTimeOut: 15000,
          manifestLoadingMaxRetry: 10,
          manifestLoadingRetryDelay: 1000,
          fragLoadingMaxRetry: 10,
          fragLoadingRetryDelay: 500,
        };

        const hls = new Hls(hlsConfig);

        // Store hls instance IMMEDIATELY after creation for cleanup
        hlsPlayerRef.current = hls;

        hls.loadSource(hlsStreamUrl);
        hls.attachMedia(videoRef.current!);

        const playbackVideo = videoRef.current!;
        let lastPlaybackTime = playbackVideo.currentTime;
        let playbackStopSequence = 0;
        const handlePlaybackProgress = () => {
          if (!isMounted) return;
          const currentTime = playbackVideo.currentTime;
          if (recoveringRef.current && currentTime > lastPlaybackTime && !playbackVideo.paused && !playbackVideo.ended) {
            console.log(`[HLS ${stream.name}] Recovery successful - playback progressed`);
            recoveringRef.current = false;
            fatalErrorCountRef.current = 0;
          }
          lastPlaybackTime = currentTime;
        };
        const handlePlaying = () => {
          if (isMounted) setIsPlaying(true);
        };
        const handlePlaybackStopped = () => {
          playbackStopSequence++;
          if (isMounted) setIsPlaying(false);
        };
        playbackVideo.addEventListener('timeupdate', handlePlaybackProgress);
        playbackVideo.addEventListener('playing', handlePlaying);
        playbackVideo.addEventListener('pause', handlePlaybackStopped);
        playbackVideo.addEventListener('ended', handlePlaybackStopped);
        playbackProgressCleanup = () => {
          playbackVideo.removeEventListener('timeupdate', handlePlaybackProgress);
          playbackVideo.removeEventListener('playing', handlePlaying);
          playbackVideo.removeEventListener('pause', handlePlaybackStopped);
          playbackVideo.removeEventListener('ended', handlePlaybackStopped);
        };

        hls.on(Hls.Events.MANIFEST_PARSED, function() {
          if (!isMounted) return;
          if (!recoveringRef.current) {
            fatalErrorCountRef.current = 0;
          }
          setIsLoading(false);
          if (videoRef.current) {
            const stopSequenceAtPlay = playbackStopSequence;
            videoRef.current.play()
              .then(() => {
                if (!isMounted || playbackStopSequence !== stopSequenceAtPlay) return;
                setIsPlaying(true);
              })
              .catch(error => {
                if (!isMounted) return;
                setIsPlaying(false);
                console.warn('Auto-play prevented:', error);
              });
          }
        });

        // FRAG_BUFFERED only confirms append-to-buffer; recovery reset now happens on playback progress.

        hls.on(Hls.Events.ERROR, function(event, data) {
          if (!isMounted) return;

          // Non-fatal errors: HLS.js handles these automatically, don't intervene
          if (!data.fatal) {
            return;
          }

          // Fatal errors require intervention
          console.error(`[HLS ${stream.name}] Fatal error: ${data.type}, details: ${data.details}`);

          const MAX_RECOVERY = usingGo2rtc ? 3 : 8;
          fatalErrorCountRef.current++;
          const attemptNum = fatalErrorCountRef.current;

          if (attemptNum > MAX_RECOVERY) {
            // Exhausted recovery attempts - give up
            console.error(`[HLS ${stream.name}] Exhausted ${MAX_RECOVERY} recovery attempts`);
            recoveringRef.current = false;
            lastFrame.capture(); // before destroy() detaches the video (#974)
            if (hlsPlayerRef.current) {
              hlsPlayerRef.current.destroy();
              hlsPlayerRef.current = null;
            }
            if (isMounted) {
              if (usingGo2rtc && !go2rtcEnabled) {
                // go2rtc was auto-detected but not force-enabled, fall back to native
                console.warn(`[HLS ${stream.name}] Falling back to native HLS`);
                fatalErrorCountRef.current = 0;
                setHlsMode('native');
              } else {
                setError(usingGo2rtc
                  ? t('live.go2rtcHlsFailedRetry')
                  : (data.details || t('live.hlsStreamUnavailable')));
                setIsLoading(false);
                setIsPlaying(false);
              }
            }
            return;
          }

          // Attempt recovery based on error type
          recoveringRef.current = true;
          const delay = usingGo2rtc ? 1000 : 2000;

          if (data.type === Hls.ErrorTypes.NETWORK_ERROR) {
            console.warn(`[HLS ${stream.name}] Network error recovery attempt ${attemptNum}/${MAX_RECOVERY}`);
            setTimeout(async () => {
              if (isMounted && hlsPlayerRef.current) {
                const isManifestLoadFailure =
                  data.details === Hls.ErrorDetails.MANIFEST_LOAD_ERROR ||
                  data.details === Hls.ErrorDetails.MANIFEST_LOAD_TIMEOUT;

                if ((usingGo2rtc || isManifestLoadFailure) && hlsUrlRef.current) {
                  // go2rtc sessions expire after 5 s of inactivity. Simply
                  // calling startLoad() retries the same (now-expired) session
                  // ID and keeps 404-ing. Re-fetching the master manifest via
                  // loadSource() creates a brand-new go2rtc session.
                  // For native HLS, manifest load failures/timeouts can also
                  // require reloading the source URL before startLoad().
                  console.log(`[HLS ${stream.name}] Reloading master manifest for network recovery`);
                  const player = hlsPlayerRef.current;
                  try {
                    const manifest = usingGo2rtc ? await go2rtcManifestUrl() : hlsUrlRef.current;
                    if (!isMounted || hlsPlayerRef.current !== player) return;
                    hlsUrlRef.current = manifest;
                    player.loadSource(manifest);
                    player.startLoad();
                  } catch {
                    if (!isMounted || hlsPlayerRef.current !== player) return;
                    recoveringRef.current = false;
                    setError(t('live.go2rtcHlsFailedRetry'));
                    setIsLoading(false);
                    setIsPlaying(false);
                  }
                } else {
                  hlsPlayerRef.current.startLoad();
                }
              }
            }, delay);
          } else if (data.type === Hls.ErrorTypes.MEDIA_ERROR) {
            console.warn(`[HLS ${stream.name}] Media error recovery attempt ${attemptNum}/${MAX_RECOVERY}`);
            setTimeout(() => {
              if (isMounted && hlsPlayerRef.current) {
                lastFrame.capture(); // capture before recoverMediaError() detaches/reattaches media
                hlsPlayerRef.current.recoverMediaError();
              }
            }, delay);
          } else {
            // Unrecoverable error type - destroy immediately
            console.error(`[HLS ${stream.name}] Unrecoverable error type`);
            recoveringRef.current = false;
            lastFrame.capture(); // before destroy() detaches the video (#974)
            if (hlsPlayerRef.current) {
              hlsPlayerRef.current.destroy();
              hlsPlayerRef.current = null;
            }
            if (isMounted) {
              if (usingGo2rtc && !go2rtcEnabled) {
                fatalErrorCountRef.current = 0;
                setHlsMode('native');
              } else {
                setError(data.details || t('live.hlsPlaybackError'));
                setIsLoading(false);
                setIsPlaying(false);
              }
            }
          }
        });

      }
      // Check if HLS is supported natively (Safari)
      else if (videoRef.current!.canPlayType('application/vnd.apple.mpegurl')) {
        console.log(`Using native HLS support for stream ${stream.name}`);
        // Native HLS support (Safari)
        // Request CORS media only after the endpoint has passed the fetch preflight.
        // Otherwise keep playback available even if snapshots cannot be exported.
        videoRef.current!.crossOrigin = corsPreflightSucceeded ? 'anonymous' : null;
        // Native HLS cannot send headers, so a direct-playback lease rides in the query.
        if (playbackLease) {
          const url = new URL(hlsStreamUrl);
          url.searchParams.set('lease', playbackLease);
          hlsStreamUrl = url.toString();
        }
        videoRef.current!.src = hlsStreamUrl;

        // Store handlers for cleanup
        nativeLoadedHandler = function() {
          if (!isMounted) return;
          setIsLoading(false);
        };

        nativePlayingHandler = function() {
          if (!isMounted) return;
          setIsLoading(false);
          setIsPlaying(true);
        };

        nativeErrorHandler = function() {
          if (!isMounted) return;
          if (usingGo2rtc) {
            if (go2rtcEnabled) {
              console.error(`[HLS ${stream.name}] go2rtc HLS failed (native player) - no fallback (go2rtc enabled)`);
              setError(t('live.go2rtcHlsFailedRetry'));
              setIsLoading(false);
              setIsPlaying(false);
            } else {
              console.warn(`[HLS ${stream.name}] go2rtc HLS failed (native player), falling back to native lightNVR HLS`);
              setHlsMode('native');
            }
          } else {
            setError(t('live.hlsStreamFailedToLoad'));
            setIsLoading(false);
            setIsPlaying(false);
          }
        };

        videoRef.current!.addEventListener('loadedmetadata', nativeLoadedHandler);
        videoRef.current!.addEventListener('playing', nativePlayingHandler);
        videoRef.current!.addEventListener('error', nativeErrorHandler);
      } else {
        // Fallback for truly unsupported browsers
        console.error(`HLS not supported for stream ${stream.name} - neither HLS.js nor native support available`);
        if (isMounted) {
          setError(t('live.hlsNotSupportedModernBrowser'));
          setIsLoading(false);
        }
      }
    };

    // Function to actually initialize HLS once video element is ready
    // Defined after initHls to avoid Temporal Dead Zone (TDZ) errors
    const doInit = async () => {
      if (!isMounted) return;

      // Wait for video element to be available (DOM might not be ready yet)
      if (!videoRef.current) {
        console.log(`[HLS ${stream.name}] Video element not ready, waiting...`);
        initTimeout = setTimeout(doInit, 50);
        return;
      }

      console.log(`[HLS ${stream.name}] Initializing HLS player...`);
      setIsLoading(true);
      setError(null);
      setIsPlaying(false);

      try {
        await initHls();
      } catch (err) {
        if (!isMounted) return;
        console.error(`[HLS ${stream.name}] Failed to initialize player:`, err);
        setError(err instanceof Error ? err.message : 'Failed to initialize video stream');
        setIsLoading(false);
        setIsPlaying(false);
      }
    };

    // Connection concurrency is bounded by the shared stream connection gate
    // (the manifest preflight is gated), so no per-cell stagger is needed.
    cellAbortRef.current = new AbortController();
    doInit();

    // Cleanup function
    const videoEl = videoRef.current;

    return () => {
      console.log(`[HLS ${stream.name}] Cleaning up HLS player`);
      audioPlayRequestTokenRef.current++;
      manualPlayRequestTokenRef.current++;
      isMounted = false;
      playbackProgressCleanup?.();

      // Cancel any queued/in-flight gated preflight
      if (cellAbortRef.current) {
        cellAbortRef.current.abort();
        cellAbortRef.current = null;
      }

      // Clear any pending init timeout
      if (initTimeout) {
        clearTimeout(initTimeout);
        initTimeout = null;
      }

      // Destroy HLS.js instance
      recoveringRef.current = false;
      fatalErrorCountRef.current = 0;
      if (hlsPlayerRef.current) {
        hlsPlayerRef.current.destroy();
        hlsPlayerRef.current = null;
      }

      // Remove native HLS event listeners (Safari)
      if (videoEl) {
        if (nativeLoadedHandler) {
          videoEl.removeEventListener('loadedmetadata', nativeLoadedHandler);
          nativeLoadedHandler = null;
        }
        if (nativePlayingHandler) {
          videoEl.removeEventListener('playing', nativePlayingHandler);
          nativePlayingHandler = null;
        }
        if (nativeErrorHandler) {
          videoEl.removeEventListener('error', nativeErrorHandler);
          nativeErrorHandler = null;
        }

        // Reset video element
        videoEl.pause();
        videoEl.removeAttribute('src');
        videoEl.load();
      }
    };
    // Note: depend on stream?.name (not the stream object) so the periodic
    // /api/streams status refetch doesn't tear down healthy players when it
    // produces new object identities every poll cycle.
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [stream?.name, retryCount, hlsMode, useSubStream, audioDisabled, privacyActive, t]);

  // Auto-retry when stream status transitions back to 'Running' while the
  // error overlay is visible (e.g. camera came back online after an outage).
  useEffect(() => {
    const prev = prevStatusRef.current;
    prevStatusRef.current = stream.status;
    if (!privacyActive && error && stream.status === 'Running' && prev !== 'Running') {
      console.log(`[HLS ${stream.name}] Status changed to Running — auto-retrying after error`);
      fatalErrorCountRef.current = 0;
      recoveringRef.current = false;
      setError(null);
      setIsLoading(true);
      setIsPlaying(false);
      setRetryCount(c => c + 1);
    }
  }, [stream.status, error, privacyActive]);

  // Retry only this browser player. Shared-source refresh is reserved for the
  // explicitly labelled force-refresh control (#457).
  const handleRetry = () => {
    console.log(`Retry requested for stream ${stream?.name}`);

    // Clean up existing player
    if (hlsPlayerRef.current) {
      hlsPlayerRef.current.destroy();
      hlsPlayerRef.current = null;
    }

    if (videoRef.current) {
      videoRef.current.pause();
      videoRef.current.removeAttribute('src');
      videoRef.current.load();
    }

    // Reset state
    fatalErrorCountRef.current = 0;  // Reset fatal error counter on manual retry
    recoveringRef.current = false;
    setError(null);
    setIsLoading(true);
    setIsPlaying(false);

    // Increment retry count to trigger useEffect re-run
    setRetryCount(prev => prev + 1);
  };

  const handleForceRefresh = async () => {
    const generationAtStart = privacyRequestGenerationRef.current;
    const streamNameAtStart = stream.name;
    const streamIdAtStart = streamId;

    await refreshStreamRegistration();

    if (
      privacyRequestGenerationRef.current !== generationAtStart ||
      streamIdentityRef.current !== streamNameAtStart ||
      stream.name !== streamNameAtStart ||
      streamId !== streamIdAtStart
    ) {
      return;
    }

    await new Promise(resolve => setTimeout(resolve, 500));

    if (
      privacyRequestGenerationRef.current !== generationAtStart ||
      streamIdentityRef.current !== streamNameAtStart ||
      stream.name !== streamNameAtStart ||
      streamId !== streamIdAtStart
    ) {
      return;
    }

    handleRetry();
  };

  // Auto-retry while the error overlay is visible — see WebRTCVideoCell for rationale.
  const autoRetryCountdown = useAutoRetry(privacyActive ? null : error, handleRetry);

  const privacyRequestGenerationRef = useRef(0);
  const streamIdentityRef = useRef(stream.name);

  useLayoutEffect(() => {
    streamIdentityRef.current = stream.name;
    privacyRequestGenerationRef.current += 1;
    setIsTogglingEnabled(false);
    setShowPrivacyConfirm(false);
    setShowRefreshConfirm(false);
    return () => { privacyRequestGenerationRef.current += 1; };
  }, [stream.name, streamId]);

  useEffect(() => {
    if (error && onTransportFailure) onTransportFailure(error);
  }, [error, onTransportFailure]);

  /**
   * Pause stream for privacy — sets privacy_mode=true without touching the enabled flag.
   * The stream stays in the Live View grid under a privacy overlay.
   */
  const handlePauseForPrivacy = async () => {
    const requestStreamIdentity = stream.name;
    const requestGeneration = ++privacyRequestGenerationRef.current;
    setIsTogglingEnabled(true);
    try {
      const res = await fetch(`/api/streams/${encodeURIComponent(requestStreamIdentity)}`, {
        method: 'PUT',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ set_privacy_mode: true }),
      });
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      if (
        privacyRequestGenerationRef.current !== requestGeneration ||
        streamIdentityRef.current !== requestStreamIdentity
      ) {
        return;
      }
      setPrivacyActive(true);
      setShowPrivacyConfirm(false);
      queryClient.invalidateQueries({ queryKey: ['streams'] });
    } catch (err) {
      if (
        privacyRequestGenerationRef.current !== requestGeneration ||
        streamIdentityRef.current !== requestStreamIdentity
      ) {
        return;
      }
      showStatusMessage(`${t('live.pauseForPrivacy')}: ${(err as Error).message}`, 'error', 5000);
      setShowPrivacyConfirm(false);
    } finally {
      if (
        privacyRequestGenerationRef.current === requestGeneration &&
        streamIdentityRef.current === requestStreamIdentity
      ) {
        setIsTogglingEnabled(false);
      }
    }
  };

  /**
   * Resume stream from privacy mode — sets privacy_mode=false and re-starts the stream.
   */
  const handleResumeFromPrivacy = async () => {
    const requestStreamIdentity = stream.name;
    const requestGeneration = ++privacyRequestGenerationRef.current;
    setIsTogglingEnabled(true);
    try {
      const res = await fetch(`/api/streams/${encodeURIComponent(requestStreamIdentity)}`, {
        method: 'PUT',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ set_privacy_mode: false }),
      });
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      if (
        privacyRequestGenerationRef.current !== requestGeneration ||
        streamIdentityRef.current !== requestStreamIdentity
      ) {
        return;
      }
      setPrivacyActive(false);
      queryClient.invalidateQueries({ queryKey: ['streams'] });
    } catch (err) {
      if (
        privacyRequestGenerationRef.current !== requestGeneration ||
        streamIdentityRef.current !== requestStreamIdentity
      ) {
        return;
      }
      showStatusMessage(`${t('live.resumeStream')}: ${(err as Error).message}`, 'error', 5000);
    } finally {
      if (
        privacyRequestGenerationRef.current === requestGeneration &&
        streamIdentityRef.current === requestStreamIdentity
      ) {
        setIsTogglingEnabled(false);
      }
    }
  };

  // Player telemetry (TTFF, rebuffer tracking)
  useEffect(() => {
    const video = videoRef.current;
    if (!video || !stream?.name) return;

    const telemetry = createPlayerTelemetry(stream.name, 'hls');

    const onPlaying = () => telemetry.recordFirstFrame();
    const onWaiting = () => telemetry.recordRebufferStart();
    const onCanPlay = () => telemetry.recordRebufferEnd();

    video.addEventListener('playing', onPlaying);
    video.addEventListener('waiting', onWaiting);
    video.addEventListener('canplay', onCanPlay);

    return () => {
      video.removeEventListener('playing', onPlaying);
      video.removeEventListener('waiting', onWaiting);
      video.removeEventListener('canplay', onCanPlay);
      telemetry.destroy();
    };
  }, [stream?.name]);

  return (
    <div /* eslint-disable-line jsx-a11y/click-events-have-key-events, jsx-a11y/no-static-element-interactions -- pointer shortcut; the tile toolbar has a keyboard-reachable fullscreen button */
      className="video-cell"
      tabIndex={-1}
      data-stream-name={stream.name}
      data-stream-id={streamId}
      data-sub-stream={useSubStream ? 'true' : 'false'}
      data-zoom-scale={zoom.isZoomed ? zoom.scale.toFixed(2) : undefined}
      data-mobile-chrome={mobileGestures.chromeVisible ? 'visible' : 'hidden'}
      onPointerDown={mobileGestures.onPointerDown}
      onPointerMove={mobileGestures.onPointerMove}
      onPointerUp={mobileGestures.onPointerUp}
      onPointerCancel={mobileGestures.onPointerCancel}
      onContextMenu={mobileGestures.onContextMenu}
      onClick={(event) => {
        if (privacyActive) return;
        if (mobileGestures.onClick(event)) return;
        if (shouldToggleFullscreenFromTap(event, alwaysFullscreenOnTap, zoom.isZoomed,
          cellRef.current, getNativeFullscreenElement())) {
          onToggleFullscreen(stream.name, event, cellRef.current);
        }
      }}
      onDblClick={(event) => {
        if (privacyActive) return;
        if (shouldToggleFullscreenFromDoubleClick(
          event,
          alwaysFullscreenOnTap,
          zoom.isZoomed
        )) {
          onToggleFullscreen(stream.name, event, cellRef.current);
        }
      }}
      ref={(el) => {
        // The cell is already `position: relative; overflow: hidden`, so it
        // doubles as the zoom viewport; only the <video> is transformed, and
        // the overlays beside it stay put.
        cellRef.current = el;
        zoom.containerRef.current = el;
        tileContainerRef.current = el;
      }}
      style={{
        position: 'relative',
        pointerEvents: 'auto',
        zIndex: 1,
        cursor: zoom.isZoomed ? 'move' : undefined,
        touchAction: zoom.touchAction
      }}
    >
      <div inert={privacyActive} aria-hidden={privacyActive}
        style={{ position: 'relative', width: '100%', height: '100%' }}>
      {/* Video element */}
      <video /* eslint-disable-line jsx-a11y/media-has-caption -- camera footage has no caption source */
        id={`video-${streamId.replace(/\s+/g, '-')}`}
        className="video-element"
        ref={videoRef}
        autoPlay
        muted={audioDisabled || !audioEnabled}
        playsInline
        style={{
          width: '100%',
          height: '100%',
          // object-fit is set by live.css from the page's data-display-mode (#619).
          transform: zoom.transform,
          transformOrigin: 'center center'
        }}
      />

      {zoom.canvasRef && <canvas className="fullscreen-zoom" ref={zoom.canvasRef} aria-hidden="true" />}

      <FisheyeEptzCanvas
        videoRef={videoRef}
        eptzConfig={stream.eptz_config}
        streamName={stream.name}
      />

      <LiveTileStatus
        stream={stream}
        isPlaying={isPlaying}
        isLoading={isLoading}
        error={error}
        showLabels={showLabels}
      />

      <MobileTileContextMenu gestures={mobileGestures} audioEnabled={audioEnabled} audioAvailable={!audioDisabled} />

      {/* Detection overlay component.
          Hidden while zoomed — the canvas is sized to the cell, not to the
          transformed video, so its boxes would no longer line up. */}
      {stream.detection_based_recording && stream.detection_model && showDetections && !zoom.isZoomed && !eptzEnabled && (
        <DetectionOverlay
          ref={detectionOverlayRef}
          streamName={stream.name}
          videoRef={videoRef}
          enabled={isPlaying}
          detectionModel={stream.detection_model}
        />
      )}

      {/* Digital zoom level + reset (#465). */}
      {zoom.isZoomed && (
        <button
          type="button"
          onClick={(e) => { e.stopPropagation(); zoom.reset(); }}
          title={t('live.resetZoom')}
          aria-label={t('live.resetZoom')}
          style={{
            position: 'absolute',
            top: '10px',
            insetInlineEnd: '10px',
            padding: '4px 8px',
            backgroundColor: 'rgba(0, 0, 0, 0.6)',
            color: 'white',
            border: 'none',
            borderRadius: '4px',
            fontSize: '12px',
            lineHeight: 1.2,
            cursor: 'pointer',
            zIndex: 4
          }}
        >
          {zoom.scale.toFixed(1)}× ✕
        </button>
      )}

      {/* Stream name overlay */}
      {showLabels && (
        <div
          className="stream-name-overlay"
          style={{
            position: 'absolute',
            top: '10px',
            insetInlineStart: '10px',
            padding: '5px 10px',
            backgroundColor: 'rgba(0, 0, 0, 0.5)',
            color: 'white',
            borderRadius: '4px',
            fontSize: '14px',
            zIndex: 15,
            display: 'flex',
            alignItems: 'center',
            gap: '6px'
          }}
        >
          <span
            style={{
              width: '8px',
              height: '8px',
              borderRadius: '50%',
              flexShrink: 0,
              backgroundColor:
                stream.status === 'Running'      ? 'rgba(34, 197, 94, 0.9)'  :
                stream.status === 'Starting'     ? 'rgba(234, 179, 8, 0.9)'  :
                stream.status === 'Reconnecting' ? 'rgba(234, 179, 8, 0.9)'  :
                stream.status === 'Error'        ? 'rgba(239, 68, 68, 0.9)'  :
                stream.status === 'Stopping'     ? 'rgba(234, 179, 8, 0.9)'  :
                'rgba(148, 163, 184, 0.9)'
            }}
            title={`${t('streams.streamStatus')}: ${
              stream.status === 'Running'      ? t('streams.running')      :
              stream.status === 'Starting'     ? t('streams.starting')     :
              stream.status === 'Reconnecting' ? t('streams.reconnecting') :
              stream.status === 'Error'        ? t('streams.error')        :
              stream.status === 'Stopping'     ? t('streams.stopping')     :
              stream.status === 'Stopped'      ? t('streams.stopped')      :
              (stream.status || t('common.unknown'))
            }`}
          />
          {stream.name}
          <span style={{
            fontSize: '10px',
            padding: '1px 4px',
            borderRadius: '3px',
            backgroundColor: hlsMode === 'go2rtc' ? 'rgba(0, 150, 255, 0.7)' : 'rgba(100, 100, 100, 0.7)',
            color: 'white'
          }}>
            {hlsMode === 'go2rtc' ? 'go2rtc' : 'HLS'}
          </span>
        </div>
      )}

      {/* Stream controls */}
      {showControls && (
      <div
        className="stream-controls"
        style={{
          position: 'absolute',
          bottom: '10px',
          insetInlineEnd: '10px',
          display: 'flex',
          gap: '10px',
          zIndex: 30,
          backgroundColor: 'rgba(0, 0, 0, 0.5)',
          padding: '5px',
          borderRadius: '4px'
        }}
      >
        <ManualRecordingButton streamName={stream.name} />
        <SnapshotButton
          streamId={streamId}
          streamName={stream.name}
          onSnapshot={() => {
              if (!videoRef.current) return;

              const videoElement = videoRef.current;

              // Ensure valid video dimensions for native resolution capture
              if (!videoElement.videoWidth || !videoElement.videoHeight) {
                showStatusMessage(t('live.cannotTakeSnapshotVideoNotLoaded'), 'error');
                return;
              }

              // Create canvas at native video resolution
              const canvas = document.createElement('canvas');
              canvas.width = videoElement.videoWidth;
              canvas.height = videoElement.videoHeight;
              const ctx = canvas.getContext('2d')!;

              try {
                // Draw video frame at native resolution
                ctx.drawImage(videoElement, 0, 0, canvas.width, canvas.height);

                // Draw detections at native resolution if available (fixes boundary shift)
                if (detectionOverlayRef.current && typeof detectionOverlayRef.current.getDetections === 'function') {
                  const detections = detectionOverlayRef.current.getDetections();
                  if (detections && detections.length > 0) {
                    drawDetectionsOnCanvas(ctx, canvas.width, canvas.height, detections);
                  }
                }

                // Auto-download for rapid-fire capability (also works in fullscreen)
                const timestamp = formatFilenameTimestamp();
                const fileName = `snapshot-${stream.name.replace(/\s+/g, '-')}-${timestamp}.jpg`;

                canvas.toBlob((blob) => {
                  if (!blob) {
                    showStatusMessage(t('timeline.failedToCreateSnapshot'), 'error');
                    return;
                  }

                  const blobUrl = URL.createObjectURL(blob);
                  const link = document.createElement('a');
                  link.href = blobUrl;
                  link.download = fileName;
                  document.body.appendChild(link);
                  link.click();

                  setTimeout(() => {
                    if (document.body.contains(link)) {
                      document.body.removeChild(link);
                    }
                    URL.revokeObjectURL(blobUrl);
                  }, 1000);

                  showStatusMessage(t('live.snapshotSaved', { fileName }), 'success', 2000);
                }, 'image/jpeg', 0.95);
              } catch (_error) {
                showStatusMessage(t('timeline.failedToCreateSnapshot'), 'error');
              }
          }}
        />
        {/* Pause for privacy button */}
        {canControlPrivacy && <button
          type="button"
          title={t('live.pauseForPrivacy')}
          aria-label={t('live.pauseForPrivacy')}
          onClick={() => setShowPrivacyConfirm(true)}
          style={{
            backgroundColor: 'transparent',
            border: 'none',
            padding: '5px',
            borderRadius: '4px',
            color: 'white',
            cursor: 'pointer',
            transition: 'background-color 0.2s ease',
            display: 'flex',
            alignItems: 'center',
            justifyContent: 'center'
          }}
          onMouseOver={(e) => e.currentTarget.style.backgroundColor = 'rgba(255, 255, 255, 0.2)'}
          onFocus={(e) => e.currentTarget.style.backgroundColor = 'rgba(255, 255, 255, 0.2)'}
          onMouseOut={(e) => e.currentTarget.style.backgroundColor = 'transparent'}
          onBlur={(e) => e.currentTarget.style.backgroundColor = 'transparent'}
        >
          <svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="white" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
            <path d="M18.36 6.64A9 9 0 1 1 5.64 17.36"/>
            <line x1="12" y1="2" x2="12" y2="12"/>
          </svg>
        </button>}
        {/* Detection overlay toggle button */}
        {stream.detection_based_recording && stream.detection_model && isPlaying && (
          <button
            className={`detection-toggle-btn ${showDetections ? 'active' : ''}`}
            title={showDetections ? t('live.hideDetections') : t('live.showDetections')}
            onClick={() => setLocalShowDetections(!localShowDetections)}
            style={{
              backgroundColor: 'transparent',
              border: 'none',
              padding: '5px',
              borderRadius: '4px',
              color: 'white',
              cursor: 'pointer',
              transition: 'background-color 0.2s ease'
            }}
            onMouseOver={(e) => e.currentTarget.style.backgroundColor = 'rgba(255, 255, 255, 0.2)'}
            onFocus={(e) => e.currentTarget.style.backgroundColor = 'rgba(255, 255, 255, 0.2)'}
            onMouseOut={(e) => e.currentTarget.style.backgroundColor = 'transparent'}
            onBlur={(e) => e.currentTarget.style.backgroundColor = 'transparent'}
          >
            {showDetections ? (
              <svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="white" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
                <path d="M1 12s4-8 11-8 11 8 11 8-4 8-11 8-11-8-11-8z"/>
                <circle cx="12" cy="12" r="3"/>
              </svg>
            ) : (
              <svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="white" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
                <path d="M17.94 17.94A10.07 10.07 0 0 1 12 20c-7 0-11-8-11-8a18.45 18.45 0 0 1 5.06-5.94M9.9 4.24A9.12 9.12 0 0 1 12 4c7 0 11 8 11 8a18.5 18.5 0 0 1-2.16 3.19m-6.72-1.07a3 3 0 1 1-4.24-4.24"/>
                <line x1="1" y1="1" x2="23" y2="23"/>
              </svg>
            )}
          </button>
        )}
        {/* PTZ control toggle button */}
        {stream.ptz_enabled && isPlaying && (
          <button
            className={`ptz-toggle-btn ${showPTZControls ? 'active' : ''}`}
            title={showPTZControls ? t('live.hidePtzControls') : t('live.showPtzControls')}
            onClick={() => setShowPTZControls(!showPTZControls)}
            style={{
              backgroundColor: showPTZControls ? 'rgba(59, 130, 246, 0.8)' : 'transparent',
              border: 'none',
              padding: '5px',
              borderRadius: '4px',
              color: 'white',
              cursor: 'pointer',
              transition: 'background-color 0.2s ease'
            }}
            onMouseOver={(e) => !showPTZControls && (e.currentTarget.style.backgroundColor = 'rgba(255, 255, 255, 0.2)')}
            onFocus={(e) => !showPTZControls && (e.currentTarget.style.backgroundColor = 'rgba(255, 255, 255, 0.2)')}
            onMouseOut={(e) => !showPTZControls && (e.currentTarget.style.backgroundColor = 'transparent')}
            onBlur={(e) => !showPTZControls && (e.currentTarget.style.backgroundColor = 'transparent')}
          >
            {/* PTZ/Joystick icon */}
            <svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="white" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
              <circle cx="12" cy="12" r="3"/>
              <path d="M12 2v4M12 18v4M2 12h4M18 12h4"/>
              <path d="M4.93 4.93l2.83 2.83M16.24 16.24l2.83 2.83M4.93 19.07l2.83-2.83M16.24 7.76l2.83-2.83"/>
            </svg>
          </button>
        )}
        {/* Day/Night mode control (ONVIF cameras only; renders nothing otherwise) */}
        <DayNightControl stream={stream} />
        {/* Force refresh stream button */}
        {isPlaying && (
          <button
            className="force-refresh-btn"
            title={t('live.forceRefreshStream')}
            onClick={() => stream?.record ? setShowRefreshConfirm(true) : handleForceRefresh()}
            style={{
              backgroundColor: 'transparent',
              border: 'none',
              padding: '5px',
              borderRadius: '4px',
              color: 'white',
              cursor: 'pointer',
              transition: 'background-color 0.2s ease'
            }}
            onMouseOver={(e) => e.currentTarget.style.backgroundColor = 'rgba(255, 255, 255, 0.2)'}
            onFocus={(e) => e.currentTarget.style.backgroundColor = 'rgba(255, 255, 255, 0.2)'}
            onMouseOut={(e) => e.currentTarget.style.backgroundColor = 'transparent'}
            onBlur={(e) => e.currentTarget.style.backgroundColor = 'transparent'}
          >
            {/* Refresh/reload icon */}
            <svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="white" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
              <polyline points="23 4 23 10 17 10"></polyline>
              <polyline points="1 20 1 14 7 14"></polyline>
              <path d="M3.51 9a9 9 0 0 1 14.85-3.36L23 10M1 14l4.64 4.36A9 9 0 0 0 20.49 15"></path>
            </svg>
          </button>
        )}
        <button
          type="button"
          className="timeline-btn"
          title={t('live.viewInTimeline')}
          aria-label={t('live.viewInTimeline')}
          onClick={(event) => {
            const fromFullscreen = !!(document.fullscreenElement || (document as VendorFullscreenDocument).webkitFullscreenElement);
            forceNavigation(formatUtils.getTimelineUrl(stream.name, new Date().toISOString(), fromFullscreen), event);
          }}
          style={{
            backgroundColor: 'transparent',
            border: 'none',
            padding: '5px',
            borderRadius: '4px',
            color: 'white',
            cursor: 'pointer',
            transition: 'background-color 0.2s ease'
          }}
          onMouseOver={(event) => (event.currentTarget.style.backgroundColor = 'rgba(255, 255, 255, 0.2)')}
          onFocus={(event) => (event.currentTarget.style.backgroundColor = 'rgba(255, 255, 255, 0.2)')}
          onMouseOut={(event) => (event.currentTarget.style.backgroundColor = 'transparent')}
          onBlur={(event) => (event.currentTarget.style.backgroundColor = 'transparent')}
        >
          <svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 640 640" fill="white" stroke="white" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
            <path d="M320 128C426 128 512 214 512 320C512 426 426 512 320 512C254.8 512 197.1 479.5 162.4 429.7C152.3 415.2 132.3 411.7 117.8 421.8C103.3 431.9 99.8 451.9 109.9 466.4C156.1 532.6 233 576 320 576C461.4 576 576 461.4 576 320C576 178.6 461.4 64 320 64C234.3 64 158.5 106.1 112 170.7L112 144C112 126.3 97.7 112 80 112C62.3 112 48 126.3 48 144L48 256C48 273.7 62.3 288 80 288L104.6 288C105.1 288 105.6 288 106.1 288L192.1 288C209.8 288 224.1 273.7 224.1 256C224.1 238.3 209.8 224 192.1 224L153.8 224C186.9 166.6 249 128 320 128zM344 216C344 202.7 333.3 192 320 192C306.7 192 296 202.7 296 216L296 320C296 326.4 298.5 332.5 303 337L375 409C384.4 418.4 399.6 418.4 408.9 409C418.2 399.6 418.3 384.4 408.9 375.1L343.9 310.1L343.9 216z"/>
          </svg>
        </button>
        <PictureInPictureButton videoRef={videoRef} disabled={!isPlaying} />
        {!audioDisabled && (
          <TileAudioButton
            enabled={audioEnabled}
            onToggle={handleMobileAudioToggle}
            disabled={!isPlaying}
          />
        )}
        <button
          className="fullscreen-btn"
          title={t('live.toggleFullscreen')}
          aria-label={t('live.toggleFullscreen')}
          data-id={streamId}
          data-name={stream.name}
          onClick={(e) => onToggleFullscreen(stream.name, e, cellRef.current)}
          style={{
            backgroundColor: 'transparent',
            border: 'none',
            padding: '5px',
            borderRadius: '4px',
            color: 'white',
            cursor: 'pointer'
          }}
          onMouseOver={(e) => e.currentTarget.style.backgroundColor = 'rgba(255, 255, 255, 0.2)'}
          onFocus={(e) => e.currentTarget.style.backgroundColor = 'rgba(255, 255, 255, 0.2)'}
          onMouseOut={(e) => e.currentTarget.style.backgroundColor = 'transparent'}
          onBlur={(e) => e.currentTarget.style.backgroundColor = 'transparent'}
        >
          <svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="white" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M8 3H5a2 2 0 0 0-2 2v3m18 0V5a2 2 0 0 0-2-2h-3m0 18h3a2 2 0 0 0 2-2v-3M3 16v3a2 2 0 0 0 2 2h3"></path></svg>
        </button>
      </div>
      )}

      {/* PTZ Controls overlay */}
      <PTZControls
        stream={stream}
        isVisible={showPTZControls}
        onClose={() => setShowPTZControls(false)}
      />

      {/* Loading indicator */}
      {isLoading && (
        <div
          data-testid="stream-starting-placeholder"
          style={{ position: 'absolute', top: 0, left: 0, right: 0, bottom: 0, zIndex: 5, pointerEvents: 'none' }}
        >
          <LoadingIndicator message={t('live.streamStarting')} />
        </div>
      )}

      {/* Error indicator */}
      {error && (
        <div
          className="error-indicator"
          style={{
            position: 'absolute',
            top: 0,
            left: 0,
            right: 0,
            bottom: 0,
            width: '100%',
            height: '100%',
            display: 'flex',
            flexDirection: 'column',
            justifyContent: 'center',
            alignItems: 'center',
            backgroundColor: lastFrameOverlayBackground(lastFrame.image, 'rgba(0, 0, 0, 0.7)'),
            color: 'white',
            zIndex: 5,
            textAlign: 'center',
            transform: 'none'
          }}
        >
          <LastFrameBackdrop image={lastFrame.image} />
          <div
            className="error-content"
            style={{
              display: 'flex',
              flexDirection: 'column',
              justifyContent: 'center',
              alignItems: 'center',
              width: '80%',
              maxWidth: '300px',
              padding: '20px',
              borderRadius: '8px',
              backgroundColor: 'rgba(0, 0, 0, 0.5)'
            }}
          >
            <div
              className="error-icon"
              style={{
                fontSize: '28px',
                marginBottom: '15px',
                fontWeight: 'bold',
                width: '40px',
                height: '40px',
                lineHeight: '40px',
                borderRadius: '50%',
                backgroundColor: 'rgba(220, 38, 38, 0.8)',
                textAlign: 'center'
              }}
            >
              !
            </div>
            <p style={{
              marginBottom: '20px',
              textAlign: 'center',
              width: '100%',
              fontSize: '14px',
              lineHeight: '1.4'
            }}>
              {error}
            </p>
            <button
              className="retry-button"
              onClick={handleRetry}
              style={{
                padding: '8px 20px',
                backgroundColor: '#2563eb',
                color: 'white',
                borderRadius: '4px',
                border: 'none',
                cursor: 'pointer',
                fontWeight: 'bold',
                fontSize: '14px',
                boxShadow: '0 2px 4px rgba(0, 0, 0, 0.2)',
                transition: 'background-color 0.2s ease'
              }}
              onMouseOver={(e) => e.currentTarget.style.backgroundColor = '#1d4ed8'}
              onFocus={(e) => e.currentTarget.style.backgroundColor = '#1d4ed8'}
              onMouseOut={(e) => e.currentTarget.style.backgroundColor = '#2563eb'}
              onBlur={(e) => e.currentTarget.style.backgroundColor = '#2563eb'}
            >
              {autoRetryCountdown !== null && autoRetryCountdown > 0
                ? t('live.autoRetryingIn', { seconds: autoRetryCountdown })
                : t('common.retry')}
            </button>
            <LastFrameCaption image={lastFrame.image} />
          </div>
        </div>
      )}

      {/* Play button overlay (for browsers that block autoplay) */}
      {!isPlaying && !isLoading && !error && !privacyActive && (
        <div role="button" tabIndex={0} onKeyDown={clickOnActivationKey} aria-label={t('recordings.play')}
          className="play-overlay"
          style={{
            position: 'absolute',
            top: 0,
            left: 0,
            width: '100%',
            height: '100%',
            display: 'flex',
            justifyContent: 'center',
            alignItems: 'center',
            backgroundColor: 'rgba(0, 0, 0, 0.5)',
            zIndex: 25,
            cursor: 'pointer'
          }}
          onClick={() => {
            const videoEl = videoRef.current;
            if (!videoEl) {
              return;
            }

            const requestToken = ++manualPlayRequestTokenRef.current;

            videoEl.play()
              .then(() => {
                if (videoRef.current !== videoEl || manualPlayRequestTokenRef.current !== requestToken) {
                  return;
                }
                setIsPlaying(true);
              })
              .catch(error => {
                console.error('Play failed:', error);
              });
          }}
        >
          <div className="play-button">
            <svg xmlns="http://www.w3.org/2000/svg" width="64" height="64" viewBox="0 0 24 24" fill="white" stroke="white" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">
              <polygon points="5 3 19 12 5 21 5 3"></polygon>
            </svg>
          </div>
        </div>
      )}
      <ConfirmDialog
        isOpen={showRefreshConfirm}
        onClose={() => setShowRefreshConfirm(false)}
        onConfirm={handleForceRefresh}
        title={t('live.forceRefreshStream')}
        message={t('live.forceRefreshWarning')}
        confirmLabel={t('common.refresh')}
      />

      <ConfirmDialog
        isOpen={canControlPrivacy && showPrivacyConfirm}
        onClose={() => setShowPrivacyConfirm(false)}
        onConfirm={handlePauseForPrivacy}
        title={t('live.pauseForPrivacy')}
        message={t('live.pauseForPrivacyConfirm')}
        confirmLabel={t('live.pauseForPrivacy')}
      />
      </div>

      {/* Privacy mode overlay — shown when the stream is paused for privacy */}
      {privacyActive && (
        <div style={{
          position: 'absolute', top: 0, left: 0, right: 0, bottom: 0,
          backgroundColor: 'rgba(0,0,0,0.85)', zIndex: 40,
          display: 'flex', flexDirection: 'column',
          alignItems: 'center', justifyContent: 'center', gap: '12px'
        }}>
          {/* Eye-with-slash privacy icon */}
          <svg xmlns="http://www.w3.org/2000/svg" width="40" height="40" viewBox="0 0 24 24" fill="none" stroke="rgba(255,255,255,0.5)" strokeWidth="1.5" strokeLinecap="round" strokeLinejoin="round">
            <path d="M17.94 17.94A10.07 10.07 0 0 1 12 20c-7 0-11-8-11-8a18.45 18.45 0 0 1 5.06-5.94"/>
            <path d="M9.9 4.24A9.12 9.12 0 0 1 12 4c7 0 11 8 11 8a18.5 18.5 0 0 1-2.16 3.19"/>
            <line x1="1" y1="1" x2="23" y2="23"/>
          </svg>
          <p style={{ color: 'rgba(255,255,255,0.7)', fontSize: '14px' }}>{t('live.streamPausedForPrivacy')}</p>
          {canControlPrivacy && <button
            type="button"
            ref={privacyResumeButtonRef}
            aria-label={t('live.resumeStream')}
            onClick={handleResumeFromPrivacy}
            disabled={isTogglingEnabled}
            style={{
              padding: '6px 16px', backgroundColor: '#16a34a', color: 'white',
              border: 'none', borderRadius: '4px', cursor: 'pointer', fontWeight: 'bold', fontSize: '13px'
            }}
          >
            {t('live.resumeStream')}
          </button>}
        </div>
      )}

      {/* HLS mode indicator */}
      {showLabels && isPlaying && (
        <div
          className="mode-indicator"
          style={{
            position: 'absolute',
            top: '8px',
            insetInlineEnd: '8px',
            backgroundColor: 'rgba(16, 185, 129, 0.8)',
            color: 'white',
            padding: '4px 8px',
            borderRadius: '4px',
            fontSize: '12px',
            fontWeight: 'bold',
            zIndex: 10,
            pointerEvents: 'none'
          }}
          title={t('live.mseLowLatencyStreaming')}
        >
          HLS
        </div>
      )}      
    </div>
  );
}
