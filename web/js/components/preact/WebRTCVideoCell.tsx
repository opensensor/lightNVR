import { refreshStream, getIceServers } from '../../api/mediaLifecycle.ts';
/**
 * WebRTCVideoCell Component
 * A self-contained component for displaying a WebRTC video stream
 * with optional two-way audio (backchannel) support
 */

import { useState, useEffect, useRef, useCallback } from 'preact/hooks';
import { DetectionOverlay, drawDetectionsOnCanvas } from './DetectionOverlay.tsx';
import { SnapshotButton } from './SnapshotManager.tsx';
import { ManualRecordingButton } from './ManualRecordingButton.tsx';
import { LoadingIndicator } from './LoadingIndicator.tsx';
import { showStatusMessage } from './ToastContainer.tsx';
import { PTZControls } from './PTZControls.tsx';
import { DayNightControl } from './DayNightControl.tsx';
import { ConfirmDialog } from './UI.tsx';
import { getGo2rtcBaseUrl, getWebRTCTimeouts } from '../../utils/settings-utils.ts';
import { formatFilenameTimestamp } from '../../utils/date-utils.ts';
import { forceNavigation } from '../../utils/navigation-utils.ts';
import { formatUtils } from './recordings/formatUtils.ts';
import { useI18n } from '../../i18n.ts';
import { useQueryClient } from '../../query-client.ts';
import { createPlayerTelemetry } from '../../utils/player-telemetry.ts';
import { useAutoRetry } from './useAutoRetry.ts';
import { useVideoZoom } from './useVideoZoom.ts';
import { streamConnectionGate, priorityForStreamStatus, isGateTimeout, isGateAbort } from '../../utils/stream-connection-gate.ts';
import {
  DEFAULT_ICE_GATHERING_TIMEOUT_MS,
  ICE_GATHER_OUTCOME,
  waitForIceGathering,
} from '../../utils/webrtc-ice-gathering.ts';
import { getWebRTCAudioDirection, shouldFallbackFullscreenToSubStream } from './liveStreamPolicy.ts';
import { LiveTileStatus } from './LiveTileStatus.tsx';
import { PictureInPictureButton } from './PictureInPictureButton.tsx';
import { getNativeFullscreenElement } from './fullscreenApi.ts';
import {
  shouldToggleFullscreenFromTap,
  shouldToggleFullscreenFromDoubleClick,
} from './useAlwaysFullscreenOnTap.ts';
import { MobileTileContextMenu, useMobileTileGestures } from './MobileTileGestures.tsx';
import { FisheyeEptzCanvas } from './FisheyeEptzCanvas.tsx';
import { isEptzEnabled } from '../../utils/eptz-config.ts';
import { useLastFrame } from './live/useLastFrame.ts';
import { lastFrameOverlayBackground } from './live/lastFrame.ts';
import { LastFrameBackdrop, LastFrameCaption } from './live/LastFrameFallback.tsx';
import type { DetectionOverlayHandle } from './DetectionOverlay.tsx';
import type {
  LiveTransportCellProps,
  VendorFullscreenDocument,
  WebRTCStatsEntry,
} from '../../types/live-transport.ts';
import { classifyLiveVideoError, hasDecodedVideo, h264ReceiverCodecs, shouldRetryWithH264 } from '../../utils/live-video-errors.ts';
import { createPushToTalk } from '../../utils/push-to-talk.ts';
import { createPushToTalkKeyboard } from '../../utils/push-to-talk-keyboard.ts';
import 'webrtc-adapter';

declare global {
  interface Window {
    /** Safari's prefixed AudioContext. */
    webkitAudioContext?: typeof AudioContext;
  }
}

// Retry configuration for sending WebRTC offers to go2rtc.
// Adjust these values to tune reliability vs. latency.
// Configuration for detecting lack of incoming video data.
// MAX_VIDEO_DATA_CHECKS × VIDEO_DATA_CHECK_INTERVAL_MS defines the total
// time we will wait for video frames before surfacing an error.
const MAX_VIDEO_DATA_CHECKS = 12; // 12 checks × 5,000 ms = 60s total
const VIDEO_DATA_CHECK_INTERVAL_MS = 5000; // fail a fullscreen main-stream upgrade fast
const MIN_NO_DATA_CHECKS_BEFORE_RETRY = 2;
const MAX_NO_DATA_RECONNECT_ATTEMPTS = 3;
const MAX_ICE_RECONNECT_ATTEMPTS = 3;
const MAX_OFFER_RETRIES = 4;
const BASE_RETRY_DELAY_MS = 1500; // base delay for exponential backoff: 1.5s, 3s, 6s, 12s, 24s, ...

// Connection quality classification thresholds
// Packet loss values are percentages (0-100), RTT and jitter are in seconds.
const CONNECTION_QUALITY_THRESHOLDS = {
  good: {
    maxLossPercent: 2,
    maxRttSeconds: 0.1,
    maxJitterSeconds: 0.03
  },
  fair: {
    maxLossPercent: 5,
    maxRttSeconds: 0.3,
    maxJitterSeconds: 0.1
  },
  poor: {
    maxLossPercent: 15,
    maxRttSeconds: 1
  }
};

/**
 * WebRTCVideoCell component
 * @param {Object} props - Component props
 * @param {Object} props.stream - Stream object
 * @param {boolean} props.useSubStream - Render the camera's sub-stream instead of the main stream
 * @param {boolean} props.fullscreenUpgraded - This cell would normally use the sub-stream but has
 *   been upgraded to the main stream because it is fullscreen. Enables the bandwidth fallback (#468).
 * @param {Function} props.onToggleFullscreen - Fullscreen toggle handler
 * @param {string} props.streamId - Stream ID for stable reference
 * @returns {JSX.Element} WebRTCVideoCell component
 */
export function WebRTCVideoCell({
  stream,
  streamId,
  useSubStream = false,
  fullscreenUpgraded = false,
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
  const [isLoading, setIsLoading] = useState(() => {
    // Derive initial loading state from the incoming stream, so that we
    // avoid flashing a loading indicator for streams that are already
    // playing/connected or known to be in an error state.
    if (!stream) {
      return true;
    }

    const status = stream.status || stream.state;
    if (status === 'error' || status === 'failed') {
      return false;
    }
    if (status === 'playing' || status === 'connected' || status === 'ready') {
      return false;
    }

    return true;
  });
  const [error, setError] = useState<string | null>(null);
  const [isPlaying, setIsPlaying] = useState(false);
  const [connectionQuality, setConnectionQuality] = useState('unknown'); // 'unknown', 'good', 'fair', 'poor', 'bad'
  const [retryCount, setRetryCount] = useState(0); // Used to trigger WebRTC re-initialization
  const [showRefreshConfirm, setShowRefreshConfirm] = useState(false);
  // Sub-stream fallback (#468). Entering fullscreen flips the `useSubStream`
  // prop to false so the cell upgrades to the full-resolution main stream. On a
  // LAN that is exactly what you want, but over a remote/proxied link the main
  // stream's bitrate can exceed the available bandwidth: ICE connects, packets
  // are lost wholesale, and no frames ever decode. Reconnecting to the *same*
  // main stream can never fix that, so when the no-data watchdog trips while we
  // are only on the main stream because of fullscreen, drop back to the
  // sub-stream instead of burning reconnect attempts on a link that cannot
  // carry it.
  const [subStreamFallback, setSubStreamFallback] = useState(false);
  const effectiveUseSubStream = useSubStream || subStreamFallback;
  const [forceH264, setForceH264] = useState(false);
  useEffect(() => setForceH264(false), [stream?.name, effectiveUseSubStream]);

  // Backchannel (two-way audio) state
  const [isTalking, setIsTalking] = useState(false);
  const [microphoneError, setMicrophoneError] = useState<string | null>(null);
  const [audioLevel, setAudioLevel] = useState(0);
  const [talkMode, setTalkMode] = useState('ptt'); // 'ptt' (push-to-talk) or 'toggle'

  // Audio playback state (for hearing audio from camera)
  const [audioEnabled, setAudioEnabled] = useState(false);
  // Muted tiles don't request audio: on an AAC camera that request starts an
  // FFmpeg transcoder per tile (#437, #767). Set on first unmute, which reconnects.
  const [listeningRequested, setListeningRequested] = useState(false);
  useEffect(() => setListeningRequested(false), [stream?.name]);
  const webrtcAudioDirection = getWebRTCAudioDirection({
    audioDisabled,
    backchannelEnabled: !!stream?.backchannel_enabled,
    listeningRequested,
  });

  // PTZ controls state
  const [showPTZControls, setShowPTZControls] = useState(false);

  // Privacy mode state
  const [showPrivacyConfirm, setShowPrivacyConfirm] = useState(false);
  const [privacyActive, setPrivacyActive] = useState(!!stream.privacy_mode);
  useEffect(() => {
    setPrivacyActive(!!stream.privacy_mode);
  }, [stream.name, stream.privacy_mode]);
  const [isTogglingEnabled, setIsTogglingEnabled] = useState(false);
  const canControlPrivacy = stream.can_control_privacy !== false;

  // Detection overlay visibility state (per-camera toggle, constrained by global toggle)
  const [localShowDetections, setLocalShowDetections] = useState(true);
  const showDetections = globalShowDetections && localShowDetections;

  const eptzEnabled = isEptzEnabled(stream.eptz_config);
  // The fisheye renderer owns gestures when active; CSS digital zoom remains
  // available for every conventional camera.
  const zoom = useVideoZoom({ enabled: !eptzEnabled });

  // Refs
  const videoRef = useRef<HTMLVideoElement | null>(null);
  const cellRef = useRef<HTMLDivElement | null>(null);
  const peerConnectionRef = useRef<RTCPeerConnection | null>(null);
  const remoteStreamRef = useRef<MediaStream | null>(null);
  const detectionOverlayRef = useRef<DetectionOverlayHandle | null>(null);
  const abortControllerRef = useRef<AbortController | null>(null);
  const connectionMonitorRef = useRef<number | null>(null);
  const reconnectAttemptsRef = useRef(0);
  const connectionRefreshRequestedRef = useRef(false);  // Track if we've already requested a refresh for this connection attempt
  const noDataReconnectAttemptsRef = useRef(0); // Separate counter for ICE-connected-but-no-data retries
  const talkSessionRef = useRef<ReturnType<typeof createPushToTalk> | null>(null);
  const audioSenderRef = useRef<RTCRtpSender | null>(null);
  const audioEnabledRef = useRef(false);
  const audioContextRef = useRef<AudioContext | null>(null);
  const analyserRef = useRef<AnalyserNode | null>(null);
  const audioLevelIntervalRef = useRef<number | null>(null);
  const disconnectRecoveryTimeoutRef = useRef<number | null>(null);
  // Track previous stream status so we can detect transitions to 'Running'
  const prevStatusRef = useRef(stream.status);
  // Last known image behind the error overlay (#974). Declared before the
  // effects below so its unmount cleanup runs first.
  const lastFrame = useLastFrame({ streamName: stream.name, videoRef, hasError: !!error, enabled: showLastImage });

  const applyAudioPlaybackState = useCallback((enabled: boolean) => {
    const videoElement = videoRef.current;
    if (!videoElement) return;

    const effectiveEnabled = enabled && !audioDisabled;
    videoElement.muted = !effectiveEnabled;
    videoElement.volume = effectiveEnabled ? 1 : 0;

    if (videoElement.srcObject) {
      (videoElement.srcObject as MediaStream).getAudioTracks().forEach((track) => {
        track.enabled = !audioDisabled;
      });
    }
  }, [audioDisabled]);

  // Effect to directly set the muted property on the video element.
  // This is necessary because React/Preact doesn't always update the muted attribute correctly.
  useEffect(() => {
    const effectiveEnabled = audioEnabled && !audioDisabled;
    audioEnabledRef.current = effectiveEnabled;
    if (audioDisabled && audioEnabled) setAudioEnabled(false);
    applyAudioPlaybackState(effectiveEnabled);

    if (videoRef.current) {
      console.log(`Set video muted=${!effectiveEnabled} for stream ${stream?.name || 'unknown'}`);

      // Debug: Log audio track info
      if (videoRef.current.srcObject) {
        const audioTracks = (videoRef.current.srcObject as MediaStream).getAudioTracks();
        console.log(`Audio tracks for ${stream?.name}: ${audioTracks.length}`, audioTracks.map(t => ({
          id: t.id,
          label: t.label,
          enabled: t.enabled,
          muted: t.muted,
          readyState: t.readyState
        })));
      }
    }
  }, [audioDisabled, audioEnabled, applyAudioPlaybackState, stream?.name]);

  const handleAudioToggle = useCallback(() => {
    if (audioDisabled) return;
    const nextEnabled = !audioEnabledRef.current;
    audioEnabledRef.current = nextEnabled;
    setAudioEnabled(nextEnabled);
    applyAudioPlaybackState(nextEnabled);

    if (nextEnabled) {
      setListeningRequested(true);
      window.dispatchEvent(new CustomEvent('lightnvr:tile-audio-enabled', {
        detail: { streamName: stream.name },
      }));
    }

    if (!nextEnabled) return;

    const videoElement = videoRef.current;
    if (!videoElement) return;

    const playPromise = videoElement.play();
    if (playPromise && typeof playPromise.catch === 'function') {
      playPromise.catch((err) => {
        if (err?.name === 'AbortError') {
          console.log(`Audio enable play() was interrupted for stream ${stream?.name || 'unknown'}`);
          return;
        }

        console.warn(`Unable to enable camera audio for stream ${stream?.name || 'unknown'}:`, err);

        if (err?.name === 'NotAllowedError') {
          audioEnabledRef.current = false;
          setAudioEnabled(false);
          applyAudioPlaybackState(false);
          showStatusMessage(t('live.audioPlaybackBlocked'), 'error', 5000);
        }
      });
    }
  }, [audioDisabled, applyAudioPlaybackState, stream?.name, t]);

  const mobileGestures = useMobileTileGestures({
    streamName: stream.name,
    cellRef,
    videoRef,
    audioEnabled,
    onToggleAudio: audioDisabled ? undefined : handleAudioToggle,
    onRequestReorder,
    disabled: zoom.isZoomed || mobileGesturesDisabled,
  });

  // Clear the sub-stream fallback whenever the cell is no longer being forced
  // onto the main stream (i.e. it left fullscreen and the grid asked for the
  // sub-stream again) or the cell is pointed at a different camera. Both cases
  // already leave `effectiveUseSubStream` true, so clearing the flag here does
  // not itself trigger a reconnect — it just re-arms the fallback for the next
  // fullscreen attempt.
  useEffect(() => {
    if (useSubStream && subStreamFallback) {
      setSubStreamFallback(false);
    }
  }, [useSubStream, subStreamFallback]);

  useEffect(() => {
    setSubStreamFallback(false);
  }, [stream?.name]);

  // Initialize WebRTC connection when component mounts
  useEffect(() => {
    if (!stream || !stream.name || !videoRef.current) return;

    console.log(`Initializing WebRTC connection for stream ${stream.name}`);
    setIsLoading(true);
    setError(null);

    // Reset the refresh flag for this new connection attempt
    connectionRefreshRequestedRef.current = false;

    // Store cleanup functions
    let connectionTimeout: number | null = null;
    let videoDataTimeout: number | null = null;
    let go2rtcBaseUrl: string | null = null;

    // Server-configurable WebRTC timeouts (ms). Populated in initWebRTC from
    // /api/client-config; seeded with the previous hardcoded defaults so behaviour is
    // unchanged when the server does not supply values. Lets Docker users tune
    // these via lightnvr.ini / env / settings API without rebuilding the bundle.
    let webrtcConnectionTimeoutMs = 30000;
    let webrtcIceRecoveryTimeoutMs = 5000;

    // Cell-scoped abort: cancels queued/in-flight gated requests on unmount
    // or when this effect re-runs (retry, sub-stream switch).
    const cellAbortController = new AbortController();
    abortControllerRef.current = cellAbortController;
    const cellAbortSignal = cellAbortController.signal;

    // Async function to initialize WebRTC
    const initWebRTC = async () => {
      // Get the go2rtc base URL from settings
      try {
        go2rtcBaseUrl = await getGo2rtcBaseUrl();
        console.log(`Using go2rtc base URL: ${go2rtcBaseUrl}`);
      } catch (err) {
        console.warn('Failed to get go2rtc URL from settings, using default:', err);
        go2rtcBaseUrl = `${window.location.origin}/go2rtc`;
      }
      if (cellAbortSignal.aborted) return;

      // Load server-configurable connection timeouts (falls back to defaults)
      try {
        const timeouts = await getWebRTCTimeouts();
        webrtcConnectionTimeoutMs = timeouts.connectionMs;
        webrtcIceRecoveryTimeoutMs = timeouts.iceRecoveryMs;
      } catch (err) {
        console.warn('Failed to load WebRTC timeouts, using defaults:', err);
      }
      if (cellAbortSignal.aborted) return;

      // Fetch ICE server configuration from API (includes TURN if configured)
      let iceServers: RTCIceServer[] = [{ urls: 'stun:stun.l.google.com:19302' }];
      try {
        const iceConfig = await getIceServers({signal: cellAbortSignal});
        iceServers = iceConfig.ice_servers;
      } catch (err) {
        console.warn('Failed to fetch ICE servers config, using defaults:', err);
      }
      if (cellAbortSignal.aborted) return;

      // Create a new RTCPeerConnection
      const pc = new RTCPeerConnection({
        iceTransportPolicy: 'all',
        bundlePolicy: 'balanced',
        rtcpMuxPolicy: 'require',
        iceCandidatePoolSize: 0,
        iceServers,
      });

      peerConnectionRef.current = pc;
      if (cellAbortSignal.aborted) {
        if (pc.signalingState !== 'closed') pc.close();
        if (peerConnectionRef.current === pc) peerConnectionRef.current = null;
        return;
      }

      // A failed attempt must release its peer and pending work immediately,
      // rather than keeping them alive until the next automatic retry.
      const stopConnectionAttempt = () => {
        cellAbortController.abort();
        clearTimeout(connectionTimeout as number | undefined);
        clearTimeout(videoDataTimeout as number | undefined);
        // A superseded attempt can reject after the replacement has started.
        // Never clear the replacement peer's monitoring interval.
        if (peerConnectionRef.current === pc) {
          clearInterval(connectionMonitorRef.current as number | undefined);
          connectionMonitorRef.current = null;
        }
        pc.ontrack = null;
        pc.oniceconnectionstatechange = null;
        if (pc.signalingState !== 'closed') pc.close();
        if (peerConnectionRef.current === pc) peerConnectionRef.current = null;
      };

      // Queue time is not camera startup time. Start the overall deadline only
      // when this tile gets its first signaling slot; retries share that budget.
      const startConnectionTimeout = () => {
        if (connectionTimeout !== null) return;
        connectionTimeout = setTimeout(() => {
          if (pc.iceConnectionState === 'connected' || pc.iceConnectionState === 'completed') return;
          console.error(`WebRTC connection timeout for stream ${stream.name}, ICE state: ${pc.iceConnectionState}`);
          setError(t('live.connectionTimeoutCheckNetwork'));
          setIsLoading(false);
          stopConnectionAttempt();
        }, webrtcConnectionTimeoutMs);
      };

      // Set up event handlers
      let videoTransceiver: RTCRtpTransceiver | undefined;
      let compatibilityRetryRequested = forceH264;
      const h264Codecs = h264ReceiverCodecs(globalThis.RTCRtpReceiver?.getCapabilities?.('video'));
      const retryWithH264 = () => {
        if (cellAbortSignal.aborted || !h264Codecs.length || !videoTransceiver?.setCodecPreferences || !shouldRetryWithH264({
          alreadyRetried: compatibilityRetryRequested, codec: stream.codec, useSubStream: effectiveUseSubStream,
        })) return false;
        compatibilityRetryRequested = true;
        setForceH264(true);
        showStatusMessage(t('live.h264CompatibilityRetry'), 'warning', 5000);
        return true;
      };

      pc.ontrack = (event) => {
      console.log(`Track received for stream ${stream.name}: ${event.track.kind}`, event);
      console.log(`Track muted: ${event.track.muted}, enabled: ${event.track.enabled}, readyState: ${event.track.readyState}`);

      const videoElement = videoRef.current;
      if (!videoElement) {
        console.error(`Video element not found for stream ${stream.name}`);
        return;
      }

      if (!remoteStreamRef.current) {
        remoteStreamRef.current = new MediaStream();
      }

      const remoteStream = remoteStreamRef.current;
      if (!remoteStream.getTracks().some(track => track.id === event.track.id)) {
        remoteStream.addTrack(event.track);
      }

      if (videoElement.srcObject !== remoteStream) {
        videoElement.srcObject = remoteStream;
      }

      applyAudioPlaybackState(audioEnabledRef.current);
      console.log(`Remote stream tracks for ${stream.name}:`,
        remoteStream.getTracks().map(t => `${t.kind}:${t.readyState}:muted=${t.muted}`));

      if (event.track.kind === 'video') {
        console.log(`Video track received for stream ${stream.name}`);

        // Track retry attempts for play()
        let playRetryCount = 0;
        const maxPlayRetries = 3;
        let playRetryTimeout: number | null = null;

        // Function to attempt play with retry logic
        const attemptPlay = () => {
          if (!videoElement || !videoElement.paused) {
            // Already playing or element gone
            return;
          }

          console.log(`Attempting to play video for stream ${stream.name} (attempt ${playRetryCount + 1})`);
          videoElement.play()
            .then(() => {
              console.log(`Video play() succeeded for stream ${stream.name}`);
              playRetryCount = 0; // Reset on success
              if (playRetryTimeout !== null) {
                clearTimeout(playRetryTimeout);
                playRetryTimeout = null;
              }
            })
            .catch(err => {
              // AbortError is expected when srcObject changes or another play() is called
              // Don't treat it as a fatal error, just log and potentially retry
              if (err.name === 'AbortError') {
                console.log(`Video play() was interrupted for stream ${stream.name}, will retry if needed`);
                playRetryCount++;
                if (playRetryCount < maxPlayRetries) {
                  // Retry after a short delay
                  if (playRetryTimeout !== null) {
                    clearTimeout(playRetryTimeout);
                  }
                  playRetryTimeout = setTimeout(attemptPlay, 500);
                }
              } else if (err.name === 'NotAllowedError' && audioEnabledRef.current) {
                // Unmuting reconnects, and a browser may refuse to autoplay the
                // new connection with sound. Keep the video playing muted.
                console.warn(`Audio autoplay blocked for stream ${stream.name}, continuing muted`);
                audioEnabledRef.current = false;
                setAudioEnabled(false);
                applyAudioPlaybackState(false);
                showStatusMessage(t('live.audioPlaybackBlocked'), 'error', 5000);
                attemptPlay();
              } else if (err.name === 'NotAllowedError') {
                console.warn(`Autoplay blocked for stream ${stream.name}, user interaction required`);
                setError(t('live.webrtcAutoplayBlocked'));
              } else {
                console.error(`Video play() failed for stream ${stream.name}:`, err);
              }
            });
        };

        // Set a timeout to detect if no video data is received.
        // When ICE is connected but no video frames have arrived, go2rtc is
        // likely still establishing the RTSP connection to the camera.  We
        // keep the loading indicator up and periodically re-check instead of
        // immediately showing an error.
        if (videoDataTimeout) {
          clearTimeout(videoDataTimeout);
        }
        let videoDataCheckCount = 0;

        const scheduleVideoDataCheck = () => {
          videoDataTimeout = setTimeout(() => {
            videoDataCheckCount++;

            // Require playable video; metadata dimensions alone are insufficient.
            if (hasDecodedVideo(videoElement)) {
              return;
            }

            // Determine current ICE state (may be null if pc was cleaned up)
            const iceState = peerConnectionRef.current
              ? peerConnectionRef.current.iceConnectionState
              : 'closed';

            console.warn(
              `No video data for stream ${stream.name} after ${videoDataCheckCount * VIDEO_DATA_CHECK_INTERVAL_MS / 1000}s ` +
              `(check ${videoDataCheckCount}/${MAX_VIDEO_DATA_CHECKS}, ICE: ${iceState}, ` +
              `readyState: ${videoElement ? videoElement.readyState : 'N/A'})`
            );

            // ICE itself failed or closed — show error immediately
            if (iceState === 'failed' || iceState === 'closed') {
              setError(t('live.webrtcConnectionLostRetry'));
              setIsLoading(false);
              return;
            }

            // ICE is still connected/checking — camera stream may still be
            // coming up.  Keep loading state and schedule another check unless
            // we've exceeded the maximum wait time.
            if (videoDataCheckCount < MAX_VIDEO_DATA_CHECKS) {
              console.log(`ICE still ${iceState} for stream ${stream.name}, waiting for camera stream...`);
              // Re-attempt play() in case the element got stuck. Failures here are non-fatal;
              // the surrounding retry logic will handle recovery.
              if (videoElement && videoElement.paused) {
                videoElement.play().catch(err => {
                  console.debug(`Non-fatal error calling play() for stream ${stream.name}:`, err);
                });
              }

              // With ICE connected but no video data, retry this player's
              // WebRTC connection without restarting the shared source.
              // Uses a dedicated counter (noDataReconnectAttemptsRef) so that
              // the ICE-connected reset of reconnectAttemptsRef doesn't
              // inadvertently allow infinite no-data retries.
              //
              // Before spending a reconnect attempt, check whether we are only
              // on the main stream because this cell is fullscreen (#468). If a
              // sub-stream exists, ICE is connected and no frames are arriving,
              // the most likely cause is that the link cannot carry the main
              // stream's bitrate — reconnecting to the same source would fail
              // the same way, so step down to the sub-stream instead.
              if (
                (iceState === 'connected' || iceState === 'completed') &&
                shouldFallbackFullscreenToSubStream({
                  fullscreenUpgraded,
                  effectiveUseSubStream,
                  noVideoCheckCount: videoDataCheckCount,
                })
              ) {
                console.log(
                  `Falling back to sub-stream for fullscreen cell ${stream.name}: ICE connected but ` +
                  `no video data after ${videoDataCheckCount * VIDEO_DATA_CHECK_INTERVAL_MS / 1000}s ` +
                  `(main stream bitrate likely exceeds available bandwidth)`
                );
                showStatusMessage(t('live.fullscreenSubStreamFallback', { stream: stream.name }), 'warning', 5000);
                setSubStreamFallback(true);
                return; // Stop check chain; the effect re-runs against the sub-stream
              }

              if (
                videoDataCheckCount >= MIN_NO_DATA_CHECKS_BEFORE_RETRY &&
                (iceState === 'connected' || iceState === 'completed') &&
                retryWithH264()
              ) return;

              if (
                videoDataCheckCount >= MIN_NO_DATA_CHECKS_BEFORE_RETRY &&
                (iceState === 'connected' || iceState === 'completed') &&
                !connectionRefreshRequestedRef.current &&
                noDataReconnectAttemptsRef.current < MAX_NO_DATA_RECONNECT_ATTEMPTS
              ) {
                connectionRefreshRequestedRef.current = true;
                noDataReconnectAttemptsRef.current++;
                console.log(
                  `Retrying local WebRTC player for stream ${stream.name}: ICE connected but no video data ` +
                  `after ${videoDataCheckCount * VIDEO_DATA_CHECK_INTERVAL_MS / 1000}s ` +
                  `(attempt ${noDataReconnectAttemptsRef.current}/${MAX_NO_DATA_RECONNECT_ATTEMPTS})`
                );
                lastFrame.capture(); // failure teardown: keep the last frame (#974)
                setRetryCount(prev => prev + 1);
                return; // Stop check chain; the retry useEffect run starts fresh
              }

              scheduleVideoDataCheck();
            } else {
              // The video startup deadline expired — show an actionable error.
              console.error(`Stream ${stream.name} connected but no video data after ${MAX_VIDEO_DATA_CHECKS * VIDEO_DATA_CHECK_INTERVAL_MS / 1000}s`);
              setError(t('live.noDecodableVideo'));
              setIsLoading(false);
            }
          }, VIDEO_DATA_CHECK_INTERVAL_MS);
        };

        scheduleVideoDataCheck();

        // Add event handlers
        videoElement.onloadedmetadata = () => {
          console.log(`Video metadata loaded for stream ${stream.name}`);
          // Metadata (including an audio track) does not prove that a video
          // frame can be decoded. Keep the first-frame deadline until playing.
        };

        videoElement.onloadeddata = () => {
          console.log(`Video data loaded for stream ${stream.name}`);
        };

        videoElement.onplaying = () => {
          if (!hasDecodedVideo(videoElement)) return;
          console.log(`Video playing for stream ${stream.name}`);
          setIsLoading(false);
          setIsPlaying(true);
          // Clear any error (e.g., if video starts playing after timeout error was shown)
          setError(null);
          // Video is genuinely playing — reset the no-data retry counter so
          // future interruptions get a fresh set of auto-reconnect attempts.
          noDataReconnectAttemptsRef.current = 0;
          reconnectAttemptsRef.current = 0;
          // Clear timeouts since video is playing
          if (videoDataTimeout) {
            clearTimeout(videoDataTimeout);
            videoDataTimeout = null;
          }
          if (playRetryTimeout) {
            clearTimeout(playRetryTimeout);
            playRetryTimeout = null;
          }
        };

        videoElement.onwaiting = () => {
          console.log(`Video waiting for data for stream ${stream.name}`);
          // If video is waiting and paused, try to play again after a short delay
          // This handles cases where the video gets stuck in waiting state
          if (videoElement.paused && playRetryCount < maxPlayRetries) {
            console.log(`Video paused while waiting for stream ${stream.name}, scheduling retry`);
            if (playRetryTimeout) {
              clearTimeout(playRetryTimeout);
            }
            playRetryTimeout = setTimeout(attemptPlay, 1000);
          }
        };

        videoElement.onstalled = () => {
          console.warn(`Video stalled for stream ${stream.name}`);
          // Try to recover from stalled state
          if (videoElement.paused && playRetryCount < maxPlayRetries) {
            console.log(`Attempting to recover from stalled state for stream ${stream.name}`);
            if (playRetryTimeout) {
              clearTimeout(playRetryTimeout);
            }
            playRetryTimeout = setTimeout(attemptPlay, 1000);
          }
        };

        videoElement.onerror = (event) => {
          if (retryWithH264()) return;
          console.error(`Error loading video for stream ${stream.name}:`, event);
          if (videoElement.error) {
            console.error(`Video error code: ${videoElement.error.code}, message: ${videoElement.error.message}`);
          }
          setError(t('live.browserVideoDecodeFailed'));
          setIsLoading(false);
          // Clear retry timeout on error
          if (playRetryTimeout) {
            clearTimeout(playRetryTimeout);
            playRetryTimeout = null;
          }
        };

        // Start initial playback attempt
        attemptPlay();
      } else if (event.track.kind === 'audio') {
        console.log(`Audio track received for stream ${stream.name}`);
        applyAudioPlaybackState(audioEnabledRef.current);

        if (audioEnabledRef.current) {
          videoElement.play().catch(err => {
            if (err.name !== 'AbortError') {
              console.warn(`Failed to resume playback after audio track for stream ${stream.name}:`, err);
            }
          });
        }
      }
    };

    const retryLocalIceConnection = () => {
      // A connection can reach ICE "connected" before it delivers a frame.
      // Only onplaying resets this budget, so repeated empty connections
      // eventually surface an error instead of looping indefinitely.
      if (cellAbortSignal.aborted || connectionRefreshRequestedRef.current) return true;
      if (reconnectAttemptsRef.current >= MAX_ICE_RECONNECT_ATTEMPTS) return false;
      connectionRefreshRequestedRef.current = true;
      reconnectAttemptsRef.current++;
      console.log(`Retrying local WebRTC player for stream ${stream.name} ` +
        `(attempt ${reconnectAttemptsRef.current}/${MAX_ICE_RECONNECT_ATTEMPTS})`);
      lastFrame.capture();
      setIsPlaying(false);
      setIsLoading(true);
      setRetryCount(prev => prev + 1);
      return true;
    };

    const handleIceConnectionStateChange = () => {
      console.log(`ICE connection state for stream ${stream.name}: ${pc.iceConnectionState}`);

      if (pc.iceConnectionState === 'connected' || pc.iceConnectionState === 'completed') {
        // Connection is established or completed — start monitoring and reset counters
        // Clear any pending disconnect-recovery timeout since we've recovered
        if (disconnectRecoveryTimeoutRef.current) {
          clearTimeout(disconnectRecoveryTimeoutRef.current);
          disconnectRecoveryTimeoutRef.current = null;
        }
        startConnectionMonitoring();
        if (error) {
          console.log(`WebRTC connection restored for stream ${stream.name}`);
          setError(null);
        }
      } else if (pc.iceConnectionState === 'failed') {
        console.error(`WebRTC ICE connection failed for stream ${stream.name}`);

        // Stop connection monitoring
        if (connectionMonitorRef.current) {
          clearInterval(connectionMonitorRef.current);
          connectionMonitorRef.current = null;
        }

        // Retry only this player. Restarting the shared go2rtc source from an
        // automatic client retry disrupts every viewer and can create a
        // refresh feedback loop on multi-view dashboards (#457).
        if (!retryLocalIceConnection()) {
          setError(t('live.webrtcIceConnectionFailed'));
          setIsLoading(false);
        }
      } else if (pc.iceConnectionState === 'disconnected') {
        // Connection is temporarily disconnected, log but don't show error yet
        console.warn(`WebRTC ICE connection disconnected for stream ${stream.name}, attempting to recover...`);

        // Stop connection monitoring while disconnected
        if (connectionMonitorRef.current) {
          clearInterval(connectionMonitorRef.current);
          connectionMonitorRef.current = null;
        }

        // Clear any existing disconnect-recovery timeout before scheduling a new one
        if (disconnectRecoveryTimeoutRef.current) {
          clearTimeout(disconnectRecoveryTimeoutRef.current);
          disconnectRecoveryTimeoutRef.current = null;
        }

        // Set a timeout to check if the connection recovers on its own
        disconnectRecoveryTimeoutRef.current = setTimeout(() => {
          // Clear the ref since this timeout is now firing
          disconnectRecoveryTimeoutRef.current = null;
          if (peerConnectionRef.current === pc &&
              (pc.iceConnectionState === 'disconnected' || pc.iceConnectionState === 'failed')) {
            console.error(`WebRTC ICE connection could not recover for stream ${stream.name}`);
            if (!retryLocalIceConnection()) {
              setError(t('live.webrtcConnectionLostPleaseRetry'));
              setIsLoading(false);
            }
          } else if (peerConnectionRef.current === pc) {
            console.log(`WebRTC ICE connection recovered for stream ${stream.name}, current state: ${pc.iceConnectionState}`);
          }
        }, webrtcIceRecoveryTimeoutMs); // Grace window to see if connection recovers (configurable)
      } else if (pc.iceConnectionState === 'closed') {
        // Stop monitoring when closed
        if (connectionMonitorRef.current) {
          clearInterval(connectionMonitorRef.current);
          connectionMonitorRef.current = null;
        }
      }
    };

    pc.oniceconnectionstatechange = handleIceConnectionStateChange;

    // Handle ICE gathering state changes (debug level: this fires once per
    // state transition per cell, which is noisy on multi-camera grids).
    pc.onicegatheringstatechange = () => {
      console.debug(`ICE gathering state for stream ${stream.name}: ${pc.iceGatheringState}`);
    };

    // Log ICE candidates at debug level. go2rtc's HTTP WebRTC endpoint
    // (/api/webrtc) has no trickle-ICE channel — there is no server-side
    // route that accepts candidates, so candidates travel to go2rtc inside
    // the SDP offer itself (see the bounded gathering wait below). Trickle
    // would require go2rtc's WebSocket API (/api/ws), which the HTTP-only
    // /go2rtc/ reverse proxy does not forward.
    pc.onicecandidate = (event) => {
      if (event.candidate) {
        console.debug(`ICE candidate for stream ${stream.name}:`, event.candidate.candidate);
      } else {
        console.debug(`ICE gathering complete for stream ${stream.name}`);
      }
    };

    // Add video transceiver
    videoTransceiver = pc.addTransceiver('video', {direction: 'recvonly'});
    if (forceH264 && h264Codecs.length && videoTransceiver.setCodecPreferences) {
      videoTransceiver.setCodecPreferences(h264Codecs);
    }

    if (webrtcAudioDirection === 'none') {
      console.log(`Not requesting audio for stream ${stream.name}`);
    } else if (webrtcAudioDirection === 'sendrecv') {
      // Use sendrecv to allow both receiving audio from camera and sending audio to camera.
      console.log(`Adding audio transceiver with sendrecv for backchannel on stream ${stream.name}`);
      const audioTransceiver = pc.addTransceiver('audio', {direction: 'sendrecv'});
      // Store reference to the audio sender for later use
      audioSenderRef.current = audioTransceiver.sender;
    } else {
      // Just receive audio from the camera (if available)
      pc.addTransceiver('audio', {direction: 'recvonly'});
    }

    // Note: srcObject will be set in the ontrack event handler when we receive the remote stream

    // Connect directly to go2rtc for WebRTC
    // go2rtcBaseUrl is set at the start of initWebRTC from settings

    // Create and send offer
    pc.createOffer()
      .then(offer => {
        console.log(`Created offer for stream ${stream.name}`);
        // For debugging, log a short preview of the SDP
        if (offer && offer.sdp) {
          const preview = offer.sdp.substring(0, 120).replace(/\n/g, '\\n');
          console.log(`SDP offer preview for ${stream.name}: ${preview}...`);
        }
        return pc.setLocalDescription(offer);
      })
      .then(() => {
        // ICE gathering runs in the background once the local description is
        // set. go2rtc's HTTP endpoint has no trickle channel, so any candidate
        // that is going to reach it must be baked into this offer. Wait for
        // gathering to complete, bounded so an unreachable STUN/TURN server
        // can only stall the connect by the timeout, not by the browser's
        // multi-second gathering timeout.
        console.log(
          `Set local description for stream ${stream.name}, waiting for ICE gathering ` +
          `(up to ${DEFAULT_ICE_GATHERING_TIMEOUT_MS}ms)...`
        );
        return waitForIceGathering(pc, DEFAULT_ICE_GATHERING_TIMEOUT_MS, cellAbortSignal);
      })
      .then((gatherOutcome) => {
        if (gatherOutcome === ICE_GATHER_OUTCOME.TIMEOUT) {
          console.warn(
            `ICE gathering timed out after ${DEFAULT_ICE_GATHERING_TIMEOUT_MS}ms for stream ` +
            `${stream.name}, sending offer with partial candidates`
          );
        }

        console.log(`Sending offer directly to go2rtc for stream ${stream.name} (ICE gathering: ${gatherOutcome})`);

        // Send the offer to go2rtc through the shared connection gate. The
        // gate bounds concurrent offers page-wide and enforces a per-attempt
        // timeout — go2rtc holds this request open while it dials the camera's
        // RTSP source, so an offline camera would otherwise pin one of the
        // browser's per-host connections for tens of seconds.
        //
        // Retry on 404 (stream not ready) or 500 (server overloaded / race
        // condition) with exponential backoff; the slot is released between
        // attempts so other cameras aren't starved while we back off.

        const effectiveName = effectiveUseSubStream ? `${stream.name}_sub` : stream.name;
        const offerGateOpts = {
          priority: priorityForStreamStatus(stream.status),
          signal: cellAbortSignal,
          // FFmpeg startup may legitimately exceed the shared gate's 10s
          // default when several high-resolution cameras start together.
          timeoutMs: webrtcConnectionTimeoutMs,
        };
        const sendOfferWithRetry = async (attempt: number): Promise<string> => {
          const { response, bodyText } = await streamConnectionGate.run(
            async (signal) => {
              signal.throwIfAborted();
              startConnectionTimeout();
              const response = await fetch(`${go2rtcBaseUrl}/api/webrtc?src=${encodeURIComponent(effectiveName)}`, {
                method: 'POST',
                headers: {
                  'Content-Type': 'application/sdp',
                },
                body: pc.localDescription!.sdp,
                signal,
              });
              // Keep both the slot and cancellation wired through body reading.
              // fetch() resolves at headers, before the SDP has necessarily arrived.
              const bodyText = await response.text();
              return { response, bodyText };
            },
            offerGateOpts
          );
          cellAbortSignal.throwIfAborted();

          if (!response.ok) {
            // Check whether the go2rtc error body indicates the camera source is
            // unreachable (e.g. "dial tcp <ip>:554: connect: no route to host").
            // These patterns come from go2rtc's streams/add_consumer pipeline and
            // are much more actionable than a generic "500 Internal Server Error".
            // An unreachable source won't recover within the retry window, so
            // fail fast and let the auto-retry backoff handle it.
            const failure = classifyLiveVideoError(bodyText);
            if (failure.retryable && (response.status === 404 || response.status === 500) && attempt < MAX_OFFER_RETRIES) {
              const delay = BASE_RETRY_DELAY_MS * Math.pow(2, attempt);
              console.warn(`go2rtc returned ${response.status} for stream ${stream.name} (attempt ${attempt + 1}/${MAX_OFFER_RETRIES + 1}), retrying in ${delay}ms...`);
              await new Promise(resolve => setTimeout(resolve, delay));
              return sendOfferWithRetry(attempt + 1);
            }
            console.error(`go2rtc /api/webrtc error for stream ${stream.name}: status=${response.status}, category=${failure.key}`);
            throw new Error(t(failure.key));
          }
          return bodyText;
        };

        return sendOfferWithRetry(0);
      })
      .then(sdpAnswer => {
        cellAbortSignal.throwIfAborted();
        console.log(`Received SDP answer from go2rtc for stream ${stream.name}`);
        // Debug: Check if audio is in the SDP answer
        const hasAudio = sdpAnswer.includes('m=audio');
        console.log(`SDP answer contains audio: ${hasAudio} for stream ${stream.name}`);
        if (hasAudio) {
          // Find the audio section and log a snippet
          const audioIndex = sdpAnswer.indexOf('m=audio');
          console.log(`SDP audio section preview: ${sdpAnswer.substring(audioIndex, audioIndex + 200)}...`);
        }
        // go2rtc returns raw SDP, wrap it in RTCSessionDescription
        const answer: RTCSessionDescriptionInit = {
          type: 'answer',
          sdp: sdpAnswer
        };
        return pc.setRemoteDescription(new RTCSessionDescription(answer));
      })
      .then(() => {
        console.log(`Set remote description for stream ${stream.name}, ICE state: ${pc.iceConnectionState}`);
      })
      .catch(error => {
        // Component unmounted or attempt superseded — nothing to report
        if (isGateAbort(error) || cellAbortSignal.aborted) {
          stopConnectionAttempt();
          return;
        }
        console.error(`Error setting up WebRTC for stream ${stream.name}:`, error);
        setError(isGateTimeout(error)
          ? t('live.connectionTimeoutCheckNetwork')
          : (error.message || t('live.failedToEstablishWebrtcConnection')));
        setIsLoading(false);
        stopConnectionAttempt();
      });

    // Set up connection quality monitoring
    const startConnectionMonitoring = () => {
      // Clear any existing monitor
      if (connectionMonitorRef.current) {
        clearInterval(connectionMonitorRef.current);
      }
      
      // Start a new monitor
      connectionMonitorRef.current = setInterval(() => {
        if (!peerConnectionRef.current) return;
        
        // Get connection stats
        peerConnectionRef.current.getStats().then(stats => {
          let packetsLost = 0;
          let packetsReceived = 0;
          let currentRtt = 0;
          let jitter = 0;
          
          stats.forEach((report: WebRTCStatsEntry) => {
            if (report.type === 'inbound-rtp' && report.kind === 'video') {
              packetsLost = report.packetsLost || 0;
              packetsReceived = report.packetsReceived || 0;
              jitter = report.jitter || 0;
            }
            
            if (report.type === 'candidate-pair' && report.state === 'succeeded') {
              currentRtt = report.currentRoundTripTime || 0;
            }
          });
          
          // Calculate packet loss percentage
          const totalPackets = packetsReceived + packetsLost;
          const lossPercentage = totalPackets > 0 ? (packetsLost / totalPackets) * 100 : 0;
          
          // Determine connection quality
          let quality = 'unknown';
          
          if (packetsReceived > 0) {
            if (
              lossPercentage < CONNECTION_QUALITY_THRESHOLDS.good.maxLossPercent &&
              currentRtt < CONNECTION_QUALITY_THRESHOLDS.good.maxRttSeconds &&
              jitter < CONNECTION_QUALITY_THRESHOLDS.good.maxJitterSeconds
            ) {
              quality = 'good';
            } else if (
              lossPercentage < CONNECTION_QUALITY_THRESHOLDS.fair.maxLossPercent &&
              currentRtt < CONNECTION_QUALITY_THRESHOLDS.fair.maxRttSeconds &&
              jitter < CONNECTION_QUALITY_THRESHOLDS.fair.maxJitterSeconds
            ) {
              quality = 'fair';
            } else if (
              lossPercentage < CONNECTION_QUALITY_THRESHOLDS.poor.maxLossPercent &&
              currentRtt < CONNECTION_QUALITY_THRESHOLDS.poor.maxRttSeconds
            ) {
              quality = 'poor';
            } else {
              quality = 'bad';
            }
          }
          
          // Update connection quality state if changed
          setConnectionQuality(prevQuality => {
            if (quality !== prevQuality) {
              console.log(`WebRTC connection quality for stream ${stream.name} changed to ${quality}`);
              console.log(`Stats: loss=${lossPercentage.toFixed(2)}%, rtt=${(currentRtt * 1000).toFixed(0)}ms, jitter=${(jitter * 1000).toFixed(0)}ms`);
              return quality;
            }
            return prevQuality;
          });

          if (shouldFallbackFullscreenToSubStream({
            fullscreenUpgraded,
            effectiveUseSubStream,
            connectionQuality: quality,
          })) {
            console.log(
              `Falling back to sub-stream for fullscreen cell ${stream.name}: ` +
              `main-stream WebRTC quality is ${quality}`
            );
            showStatusMessage(t('live.fullscreenSubStreamFallback', { stream: stream.name }), 'warning', 5000);
            setSubStreamFallback(true);
          }
        }).catch(err => {
          console.warn(`Error getting WebRTC stats for stream ${stream.name}:`, err);
        });
      }, 10000); // Check every 10 seconds
    };
    
    // Start monitoring once we have a connection
    if (peerConnectionRef.current && peerConnectionRef.current.iceConnectionState === 'connected') {
      startConnectionMonitoring();
    }
    
    }; // End of initWebRTC async function

    // Concurrency is bounded by the shared stream connection gate (the offer
    // fetch is gated), so no per-cell stagger delay is needed here.
    initWebRTC();

    // Cleanup function
    const cleanupWebRTCResources = () => {
      console.log(`Cleaning up WebRTC connection for stream ${stream.name}`);

      // Clear timeouts
      if (connectionTimeout) {
        clearTimeout(connectionTimeout);
        connectionTimeout = null;
      }
      if (videoDataTimeout) {
        clearTimeout(videoDataTimeout);
        videoDataTimeout = null;
      }
      if (disconnectRecoveryTimeoutRef.current) {
        clearTimeout(disconnectRecoveryTimeoutRef.current);
        disconnectRecoveryTimeoutRef.current = null;
      }

      // Stop connection monitoring
      if (connectionMonitorRef.current) {
        clearInterval(connectionMonitorRef.current);
        connectionMonitorRef.current = null;
      }

      // Abort any pending fetch requests
      cellAbortController.abort();
      if (abortControllerRef.current === cellAbortController) {
        abortControllerRef.current = null;
      }

      // Cancel pending permission/track requests as well as active audio.
      talkSessionRef.current?.stop();

      // Clean up audio level monitoring
      if (audioLevelIntervalRef.current) {
        clearInterval(audioLevelIntervalRef.current);
        audioLevelIntervalRef.current = null;
      }
      if (audioContextRef.current) {
        audioContextRef.current.close().catch((err) => {
          // Log close errors to aid diagnosis of audio cleanup issues
          console.error('Failed to close AudioContext:', err);
        });
        audioContextRef.current = null;
      }
      analyserRef.current = null;

      // Clean up video element
      if (videoRef.current && videoRef.current.srcObject) {
        const tracks = (videoRef.current.srcObject as MediaStream).getTracks();
        tracks.forEach(track => track.stop());
        videoRef.current.srcObject = null;
      }
      remoteStreamRef.current = null;

      // Close peer connection
      if (peerConnectionRef.current) {
        peerConnectionRef.current.close();
        peerConnectionRef.current = null;
      }

      // Reset audio sender ref
      audioSenderRef.current = null;
    };

    return cleanupWebRTCResources;
    // Note: depend on stream?.name (not the stream object) so the periodic
    // /api/streams status refetch doesn't tear down healthy connections when
    // it produces new object identities every poll cycle.
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, [stream?.name, retryCount, effectiveUseSubStream, forceH264, audioDisabled, webrtcAudioDirection, t, applyAudioPlaybackState]);

  // Auto-retry when stream status transitions back to 'Running' while the
  // error overlay is visible (e.g. camera came back online after an outage).
  useEffect(() => {
    const prev = prevStatusRef.current;
    prevStatusRef.current = stream.status;
    if (error && stream.status === 'Running' && prev !== 'Running') {
      console.log(`[WebRTC ${stream.name}] Status changed to Running — auto-retrying after error`);
      reconnectAttemptsRef.current = 0;
      connectionRefreshRequestedRef.current = false;
      noDataReconnectAttemptsRef.current = 0;
      setError(null);
      setIsLoading(true);
      setRetryCount(c => c + 1);
    }
  }, [stream.status, error]);

  /**
   * Refresh the stream's go2rtc registration
   * This is useful when WebRTC connections fail due to stale go2rtc state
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

  // Retry only this browser player. Shared-source refresh is reserved for the
  // explicitly labelled force-refresh control (#457).
  const handleRetry = () => {
    console.log(`Retry requested for stream ${stream?.name}`);

    // Clean up existing connection
    if (peerConnectionRef.current) {
      peerConnectionRef.current.close();
      peerConnectionRef.current = null;
    }

    if (videoRef.current && videoRef.current.srcObject) {
      const tracks = (videoRef.current.srcObject as MediaStream).getTracks();
      tracks.forEach(track => track.stop());
      videoRef.current.srcObject = null;
    }
    remoteStreamRef.current = null;

    // Reset state
    setError(null);
    setIsLoading(true);
    setIsPlaying(false);

    // Reset auto-retry counters on manual retry (user gets fresh attempts)
    reconnectAttemptsRef.current = 0;
    connectionRefreshRequestedRef.current = false;
    noDataReconnectAttemptsRef.current = 0;

    // Increment retry count to trigger useEffect re-run
    setRetryCount(prev => prev + 1);
  };

  const handleForceRefresh = async () => {
    await refreshStreamRegistration();
    await new Promise(resolve => setTimeout(resolve, 2000));
    handleRetry();
  };

  // Auto-retry while the error overlay is visible — recovers unattended
  // monitoring dashboards from transient drops (camera reboot, network
  // blip, server restart) without a human clicking Retry. Returns the
  // ticking countdown for the button label, or null when no retry is
  // pending. Clicking the button manually cancels the timer (handleRetry
  // clears `error` which unmounts the effect).
  const autoRetryCountdown = useAutoRetry(error, handleRetry);

  useEffect(() => {
    if (error && onTransportFailure) onTransportFailure(error);
  }, [error, onTransportFailure]);

  /**
   * Pause stream for privacy — sets privacy_mode=true without touching the enabled flag.
   */
  const handlePauseForPrivacy = async () => {
    setIsTogglingEnabled(true);
    try {
      const res = await fetch(`/api/streams/${encodeURIComponent(stream.name)}`, {
        method: 'PUT',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ set_privacy_mode: true }),
      });
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      setPrivacyActive(true);
      setShowPrivacyConfirm(false);
      queryClient.invalidateQueries({ queryKey: ['streams'] });
    } catch (err) {
      showStatusMessage(`${t('live.pauseForPrivacy')}: ${(err as Error).message}`, 'error', 5000);
      setShowPrivacyConfirm(false);
    } finally {
      setIsTogglingEnabled(false);
    }
  };

  /**
   * Resume stream from privacy mode.
   */
  const handleResumeFromPrivacy = async () => {
    setIsTogglingEnabled(true);
    try {
      const res = await fetch(`/api/streams/${encodeURIComponent(stream.name)}`, {
        method: 'PUT',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ set_privacy_mode: false }),
      });
      if (!res.ok) throw new Error(`HTTP ${res.status}`);
      setPrivacyActive(false);
      queryClient.invalidateQueries({ queryKey: ['streams'] });
    } catch (err) {
      showStatusMessage(`${t('live.resumeStream')}: ${(err as Error).message}`, 'error', 5000);
    } finally {
      setIsTogglingEnabled(false);
    }
  };

  // Start audio level monitoring
  const startAudioLevelMonitoring = useCallback((localStream: MediaStream) => {
    try {
      // Create audio context and analyser for level monitoring
      const audioContext = new (window.AudioContext || window.webkitAudioContext!)();
      const analyser = audioContext.createAnalyser();
      analyser.fftSize = 256;

      const source = audioContext.createMediaStreamSource(localStream);
      source.connect(analyser);

      audioContextRef.current = audioContext;
      analyserRef.current = analyser;

      // Start monitoring audio levels
      const dataArray = new Uint8Array(analyser.frequencyBinCount);
      audioLevelIntervalRef.current = setInterval(() => {
        if (analyserRef.current) {
          analyserRef.current.getByteFrequencyData(dataArray);
          // Calculate average level
          const average = dataArray.reduce((a, b) => a + b, 0) / dataArray.length;
          // Normalize to 0-100
          setAudioLevel(Math.min(100, Math.round((average / 128) * 100)));
        }
      }, 50);
    } catch (err) {
      console.warn('Failed to start audio level monitoring:', err);
    }
  }, []);

  // Stop audio level monitoring
  const stopAudioLevelMonitoring = useCallback(() => {
    if (audioLevelIntervalRef.current) {
      clearInterval(audioLevelIntervalRef.current);
      audioLevelIntervalRef.current = null;
    }
    if (audioContextRef.current) {
      audioContextRef.current.close().catch((err) => {
        // Log close errors to aid diagnosis of audio cleanup issues
        console.error('Failed to close AudioContext:', err);
      });
      audioContextRef.current = null;
    }
    analyserRef.current = null;
    setAudioLevel(0);
  }, []);

  if (!talkSessionRef.current) {
    talkSessionRef.current = createPushToTalk({
      onStarted: (localStream) => {
        startAudioLevelMonitoring(localStream);
        setIsTalking(true);
      },
      onStopped: () => {
        stopAudioLevelMonitoring();
        setIsTalking(false);
      },
      onDetachError: (err) => console.warn('Failed to detach backchannel audio:', err),
    });
  }

  // Capture the sender before requesting permission; a reconnect must not
  // attach this request's microphone to a different peer connection.
  const startTalking = useCallback(async () => {
    const sender = audioSenderRef.current;
    if (audioDisabled || !stream.backchannel_enabled || !sender) return;
    setMicrophoneError(null);
    try {
      await talkSessionRef.current!.start(sender, () => navigator.mediaDevices.getUserMedia({
        audio: { echoCancellation: true, noiseSuppression: true, autoGainControl: true },
      }));
    } catch (err) {
      console.error(`Failed to start backchannel audio for stream ${stream.name}:`, err);
      if ((err as Error).name === 'NotAllowedError') {
        setMicrophoneError(t('live.microphoneAccessDenied'));
      } else if ((err as Error).name === 'NotFoundError') {
        setMicrophoneError(t('live.noMicrophoneFound'));
      } else {
        setMicrophoneError(t('live.microphoneErrorWithMessage', { message: (err as Error).message }));
      }
    }
  }, [audioDisabled, stream, t]);

  // Always cancel, even if a settings update just disabled backchannel audio.
  const stopTalking = useCallback(() => {
    talkSessionRef.current?.stop();
  }, []);

  // Keep keyboard ownership across renders while callbacks follow current props.
  const talkCallbacksRef = useRef({ start: startTalking, stop: stopTalking });
  talkCallbacksRef.current = { start: startTalking, stop: stopTalking };
  const talkKeyboardRef = useRef<ReturnType<typeof createPushToTalkKeyboard> | null>(null);
  if (!talkKeyboardRef.current) {
    talkKeyboardRef.current = createPushToTalkKeyboard(
      () => { void talkCallbacksRef.current.start(); },
      () => talkCallbacksRef.current.stop(),
    );
  }
  useEffect(() => {
    if (talkMode !== 'ptt' || audioDisabled || !stream.backchannel_enabled) return;
    const cancel = () => talkKeyboardRef.current?.cancel();
    window.addEventListener('blur', cancel);
    return () => {
      window.removeEventListener('blur', cancel);
      cancel();
    };
  }, [talkMode, audioDisabled, stream.backchannel_enabled]);

  // Toggle talk mode handler
  const handleTalkToggle = useCallback(() => {
    if (talkMode === 'toggle') {
      if (isTalking) {
        stopTalking();
      } else {
        startTalking();
      }
    }
  }, [talkMode, isTalking, startTalking, stopTalking]);

  // Player telemetry (TTFF, rebuffer, WebRTC RTT tracking)
  useEffect(() => {
    const video = videoRef.current;
    if (!video || !stream?.name) return;

    const telemetry = createPlayerTelemetry(stream.name, 'webrtc');

    const onPlaying = () => telemetry.recordFirstFrame();
    const onWaiting = () => telemetry.recordRebufferStart();
    const onCanPlay = () => telemetry.recordRebufferEnd();

    video.addEventListener('playing', onPlaying);
    video.addEventListener('waiting', onWaiting);
    video.addEventListener('canplay', onCanPlay);

    // Poll WebRTC stats for RTT
    const rttInterval = setInterval(() => {
      const pc = peerConnectionRef.current;
      if (!pc) return;
      pc.getStats().then(stats => {
        stats.forEach((report: WebRTCStatsEntry) => {
          if (report.type === 'candidate-pair' && report.state === 'succeeded' && report.currentRoundTripTime) {
            telemetry.updateRtt(report.currentRoundTripTime * 1000); // Convert to ms
          }
        });
      }).catch(() => {});
    }, 5000);

    return () => {
      video.removeEventListener('playing', onPlaying);
      video.removeEventListener('waiting', onWaiting);
      video.removeEventListener('canplay', onCanPlay);
      clearInterval(rttInterval);
      telemetry.destroy();
    };
  }, [stream?.name]);

  return (
    <div /* eslint-disable-line jsx-a11y/click-events-have-key-events, jsx-a11y/no-static-element-interactions -- pointer shortcut; the tile toolbar has a keyboard-reachable fullscreen button */
      className="video-cell"
      data-stream-name={stream.name}
      data-stream-id={streamId}
      data-sub-stream={effectiveUseSubStream ? 'true' : 'false'}
      data-zoom-scale={zoom.isZoomed ? zoom.scale.toFixed(2) : undefined}
      data-mobile-chrome={mobileGestures.chromeVisible ? 'visible' : 'hidden'}
      onPointerDown={mobileGestures.onPointerDown}
      onPointerMove={mobileGestures.onPointerMove}
      onPointerUp={mobileGestures.onPointerUp}
      onPointerCancel={mobileGestures.onPointerCancel}
      onContextMenu={mobileGestures.onContextMenu}
      onClick={(event) => {
        if (mobileGestures.onClick(event)) return;
        if (shouldToggleFullscreenFromTap(event, alwaysFullscreenOnTap, zoom.isZoomed,
          cellRef.current, getNativeFullscreenElement())) {
          onToggleFullscreen(stream.name, event, cellRef.current);
        }
      }}
      onDblClick={(event) => {
        if (shouldToggleFullscreenFromDoubleClick(
          event,
          alwaysFullscreenOnTap,
          zoom.isZoomed
        )) {
          onToggleFullscreen(stream.name, event, cellRef.current);
        }
      }}
      ref={(el) => {
        // The cell is already `position: relative; overflow: hidden`, which is
        // exactly what the zoom viewport needs, so it doubles as the zoom
        // container. Overlays are siblings of the <video>, so only the video
        // is transformed — labels and controls stay put and stay legible.
        cellRef.current = el;
        zoom.containerRef.current = el;
      }}
      style={{
        position: 'relative',
        pointerEvents: 'auto',
        zIndex: 1,
        cursor: zoom.isZoomed ? 'move' : undefined,
        touchAction: zoom.touchAction
      }}
    >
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
          Hidden while zoomed: the canvas is sized to the cell, not to the
          transformed video, so its boxes would sit somewhere other than the
          objects they describe. */}
      {stream.detection_based_recording && stream.detection_model && showDetections && !zoom.isZoomed && !eptzEnabled && (
        <DetectionOverlay
          ref={detectionOverlayRef}
          streamName={stream.name}
          videoRef={videoRef}
          enabled={isPlaying}
          detectionModel={stream.detection_model}
        />
      )}

      {/* Digital zoom level + reset. Only present while zoomed, so it costs
          nothing in the normal case and is the obvious way back to 1×. */}
      {zoom.isZoomed && (
        <button
          type="button"
          onClick={(e) => { e.stopPropagation(); zoom.reset(); }}
          title={t('live.resetZoom')}
          aria-label={t('live.resetZoom')}
          style={{
            position: 'absolute',
            bottom: '10px',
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

      {/* Stream name overlay with connection quality indicator */}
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
            zIndex: 3,
            display: 'flex',
            alignItems: 'center',
            gap: '8px'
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

          {/* Connection quality indicator - only show when we have quality data and stream is playing */}
          {isPlaying && connectionQuality !== 'unknown' && (
            <div
              className={`connection-quality-indicator quality-${connectionQuality}`}
              title={t('live.connectionQuality', { quality: t(`live.connectionQuality.${connectionQuality}`) })}
              style={{
                width: '10px',
                height: '10px',
                borderRadius: '50%',
                backgroundColor:
                  connectionQuality === 'good' ? '#10B981' :  // Green
                  connectionQuality === 'fair' ? '#FBBF24' :  // Yellow
                  connectionQuality === 'poor' ? '#F97316' :  // Orange
                  connectionQuality === 'bad' ? '#EF4444' :   // Red
                  '#6B7280',                                  // Gray (unknown)
                boxShadow: '0 0 4px rgba(0, 0, 0, 0.3)'
              }}
            />
          )}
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
          zIndex: 5,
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
        {/* Audio playback toggle button (for hearing camera audio) */}
        {!audioDisabled && isPlaying && (
          <button
            className={`audio-toggle-btn ${audioEnabled ? 'active' : ''}`}
            title={audioEnabled ? t('live.muteCameraAudio') : t('live.unmuteCameraAudio')}
            onClick={handleAudioToggle}
            style={{
              backgroundColor: audioEnabled ? 'rgba(34, 197, 94, 0.8)' : 'transparent',
              border: 'none',
              padding: '5px',
              borderRadius: '4px',
              color: 'white',
              cursor: 'pointer',
              transition: 'background-color 0.2s ease'
            }}
            onMouseOver={(e) => !audioEnabled && (e.currentTarget.style.backgroundColor = 'rgba(255, 255, 255, 0.2)')}
            onFocus={(e) => !audioEnabled && (e.currentTarget.style.backgroundColor = 'rgba(255, 255, 255, 0.2)')}
            onMouseOut={(e) => !audioEnabled && (e.currentTarget.style.backgroundColor = 'transparent')}
            onBlur={(e) => !audioEnabled && (e.currentTarget.style.backgroundColor = 'transparent')}
          >
            {/* Speaker icon - different icon based on muted state */}
            {audioEnabled ? (
              <svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="white" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
                <polygon points="11 5 6 9 2 9 2 15 6 15 11 19 11 5"></polygon>
                <path d="M15.54 8.46a5 5 0 0 1 0 7.07"></path>
                <path d="M19.07 4.93a10 10 0 0 1 0 14.14"></path>
              </svg>
            ) : (
              <svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="white" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
                <polygon points="11 5 6 9 2 9 2 15 6 15 11 19 11 5"></polygon>
                <line x1="23" y1="9" x2="17" y2="15"></line>
                <line x1="17" y1="9" x2="23" y2="15"></line>
              </svg>
            )}
          </button>
        )}
        {/* Two-way audio controls for backchannel */}
        {!audioDisabled && stream.backchannel_enabled && isPlaying && (
          <div style={{ display: 'flex', alignItems: 'center', gap: '4px', position: 'relative' }}>
            {/* Mode toggle button */}
            <button
              className="talk-mode-btn"
              title={talkMode === 'ptt' ? t('live.switchToToggleMode') : t('live.switchToPushToTalkMode')}
              onClick={() => setTalkMode(talkMode === 'ptt' ? 'toggle' : 'ptt')}
              style={{
                backgroundColor: 'transparent',
                border: 'none',
                padding: '3px',
                borderRadius: '4px',
                color: 'white',
                cursor: 'pointer',
                fontSize: '10px',
                opacity: 0.7
              }}
            >
              {t(talkMode === 'ptt' ? 'live.pushToTalkShort' : 'live.toggleTalkShort')}
            </button>
            {/* Main microphone button */}
            <button
              className={`ptt-btn ${isTalking ? 'talking' : ''}`}
              title={talkMode === 'ptt'
                ? (isTalking ? t('live.releaseToStopTalking') : t('live.holdToTalk'))
                : (isTalking ? t('live.clickToStopTalking') : t('live.clickToStartTalking'))}
              aria-label={talkMode === 'ptt'
                ? (isTalking ? t('live.releaseToStopTalking') : t('live.holdToTalk'))
                : (isTalking ? t('live.clickToStopTalking') : t('live.clickToStartTalking'))}
              onMouseDown={talkMode === 'ptt' ? startTalking : undefined}
              onMouseUp={talkMode === 'ptt' ? stopTalking : undefined}
              onMouseLeave={talkMode === 'ptt' ? stopTalking : undefined}
              onTouchStart={talkMode === 'ptt' ? (e) => { e.preventDefault(); startTalking(); } : undefined}
              onTouchEnd={talkMode === 'ptt' ? (e) => { e.preventDefault(); stopTalking(); } : undefined}
              onTouchCancel={talkMode === 'ptt' ? stopTalking : undefined}
              onKeyDown={talkMode === 'ptt' ? talkKeyboardRef.current.keyDown : undefined}
              onKeyUp={talkMode === 'ptt' ? talkKeyboardRef.current.keyUp : undefined}
              onClick={talkMode === 'toggle' ? handleTalkToggle : undefined}
              style={{
                backgroundColor: isTalking ? 'rgba(239, 68, 68, 0.8)' : 'transparent',
                border: 'none',
                padding: '5px',
                borderRadius: '4px',
                color: 'white',
                cursor: 'pointer',
                transition: 'background-color 0.2s ease',
                position: 'relative'
              }}
              onMouseOver={(e) => !isTalking && (e.currentTarget.style.backgroundColor = 'rgba(255, 255, 255, 0.2)')}
              onFocus={(e) => !isTalking && (e.currentTarget.style.backgroundColor = 'rgba(255, 255, 255, 0.2)')}
              onMouseOut={(e) => !isTalking && (e.currentTarget.style.backgroundColor = 'transparent')}
              onBlur={(e) => {
                if (talkMode === 'ptt') talkKeyboardRef.current?.cancel();
                if (!isTalking) e.currentTarget.style.backgroundColor = 'transparent';
              }}
            >
              {/* Microphone icon */}
              <svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill={isTalking ? 'white' : 'none'} stroke="white" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
                <path d="M12 2a3 3 0 0 0-3 3v7a3 3 0 0 0 6 0V5a3 3 0 0 0-3-3Z"></path>
                <path d="M19 10v2a7 7 0 0 1-14 0v-2"></path>
                <line x1="12" x2="12" y1="19" y2="22"></line>
              </svg>
              {/* Audio level indicator */}
              {isTalking && audioLevel > 0 && (
                <div
                  style={{
                    position: 'absolute',
                    bottom: '-4px',
                    left: '50%',
                    transform: 'translateX(-50%)',
                    width: '20px',
                    height: '3px',
                    backgroundColor: 'rgba(0, 0, 0, 0.3)',
                    borderRadius: '2px',
                    overflow: 'hidden'
                  }}
                >
                  <div
                    style={{
                      width: `${audioLevel}%`,
                      height: '100%',
                      backgroundColor: audioLevel > 70 ? '#22c55e' : audioLevel > 30 ? '#eab308' : '#ef4444',
                      transition: 'width 0.05s ease-out'
                    }}
                  />
                </div>
              )}
            </button>
          </div>
        )}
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
        {/* Force refresh stream button - show during connecting (isLoading) or playing */}
        {(isPlaying || isLoading) && (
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
          <svg xmlns="http://www.w3.org/2000/svg" width="24" height="24" viewBox="0 0 24 24" fill="none" stroke="white" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round"><path d="M8 3H5a2 2 0 0 0-2 2v3m18 0V5a2 2 0 0 0-2-2h-3m0 18h3a2 2 0 0 0 2-2v-3M3 16v3a2 2 0 0 0 2 2h3"></path></svg>
        </button>
      </div>
      )}

      {/* PTZ Controls overlay */}
      <PTZControls
        stream={stream}
        isVisible={showPTZControls}
        onClose={() => setShowPTZControls(false)}
      />

      {/* Microphone error indicator */}
      {microphoneError && (
        <div
          style={{
            position: 'absolute',
            bottom: '60px',
            insetInlineEnd: '10px',
            backgroundColor: 'rgba(239, 68, 68, 0.9)',
            color: 'white',
            padding: '8px 12px',
            borderRadius: '4px',
            fontSize: '12px',
            maxWidth: '200px',
            zIndex: 6
          }}
        >
          {microphoneError}
        </div>
      )}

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
            zIndex: 10,
            textAlign: 'center',
            pointerEvents: 'auto',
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
              onClick={(e) => {
                e.stopPropagation();
                e.preventDefault();
                console.log(`Retry button clicked for stream ${stream?.name}`);
                handleRetry();
              }}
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
                transition: 'background-color 0.2s ease',
                pointerEvents: 'auto'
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
      <ConfirmDialog
        isOpen={showRefreshConfirm}
        onClose={() => setShowRefreshConfirm(false)}
        onConfirm={handleForceRefresh}
        title={t('live.forceRefreshStream')}
        message={t('live.forceRefreshWarning')}
        confirmLabel={t('common.refresh')}
      />

      {/* Inline pause-for-privacy confirmation overlay */}
      {canControlPrivacy && showPrivacyConfirm && (
        <div style={{
          position: 'absolute', top: 0, left: 0, right: 0, bottom: 0,
          backgroundColor: 'rgba(0,0,0,0.75)', zIndex: 20,
          display: 'flex', flexDirection: 'column',
          alignItems: 'center', justifyContent: 'center', gap: '12px',
          padding: '16px', textAlign: 'center'
        }}>
          <p style={{ color: 'white', fontSize: '14px', maxWidth: '240px', lineHeight: '1.4' }}>
            {t('live.pauseForPrivacyConfirm')}
          </p>
          <div style={{ display: 'flex', gap: '8px' }}>
            <button
              onClick={handlePauseForPrivacy}
              disabled={isTogglingEnabled}
              style={{
                padding: '6px 16px', backgroundColor: '#7c3aed', color: 'white',
                border: 'none', borderRadius: '4px', cursor: 'pointer', fontWeight: 'bold', fontSize: '13px'
              }}
            >
              {t('live.pauseForPrivacy')}
            </button>
            <button
              onClick={() => setShowPrivacyConfirm(false)}
              style={{
                padding: '6px 16px', backgroundColor: 'rgba(255,255,255,0.2)', color: 'white',
                border: '1px solid rgba(255,255,255,0.4)', borderRadius: '4px', cursor: 'pointer', fontSize: '13px'
              }}
            >
              {t('common.cancel')}
            </button>
          </div>
        </div>
      )}

      {/* Privacy mode overlay */}
      {privacyActive && (
        <div style={{
          position: 'absolute', top: 0, left: 0, right: 0, bottom: 0,
          backgroundColor: 'rgba(0,0,0,0.85)', zIndex: 15,
          display: 'flex', flexDirection: 'column',
          alignItems: 'center', justifyContent: 'center', gap: '12px'
        }}>
          <svg xmlns="http://www.w3.org/2000/svg" width="40" height="40" viewBox="0 0 24 24" fill="none" stroke="rgba(255,255,255,0.5)" strokeWidth="1.5" strokeLinecap="round" strokeLinejoin="round">
            <path d="M17.94 17.94A10.07 10.07 0 0 1 12 20c-7 0-11-8-11-8a18.45 18.45 0 0 1 5.06-5.94"/>
            <path d="M9.9 4.24A9.12 9.12 0 0 1 12 4c7 0 11 8 11 8a18.5 18.5 0 0 1-2.16 3.19"/>
            <line x1="1" y1="1" x2="23" y2="23"/>
          </svg>
          <p style={{ color: 'rgba(255,255,255,0.7)', fontSize: '14px' }}>{t('live.streamPausedForPrivacy')}</p>
          {canControlPrivacy && <button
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

      {/* WebRTC mode indicator */}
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
          WebRTC
        </div>
      )}      
    </div>
  );
}
