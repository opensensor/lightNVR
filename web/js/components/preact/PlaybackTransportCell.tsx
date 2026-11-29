import { useCallback, useEffect, useMemo, useRef, useState } from 'preact/hooks';
import { HLSVideoCell } from './HLSVideoCell.tsx';
import { MSEVideoCell } from './MSEVideoCell.tsx';
import { WebRTCVideoCell } from './WebRTCVideoCell.tsx';
import { useI18n } from '../../i18n.ts';
import {
  buildPlaybackTransportPlan,
  isPlaybackFallback,
  shouldFallbackPlaybackTransport,
} from '../../utils/playback-transport.ts';
import type { PlaybackFailure } from '../../utils/playback-transport.ts';
import type { LiveTransport } from '../../types/core.ts';
import type { PlaybackTransportCellProps } from '../../types/live-transport.ts';

const CELLS = {
  webrtc: WebRTCVideoCell,
  mse: MSEVideoCell,
  hls: HLSVideoCell,
};

const transportName = (value: LiveTransport | undefined) => (({
  webrtc: 'WebRTC',
  mse: 'MSE',
  hls: 'HLS',
} as Partial<Record<string, string>>)[value as string] || value || 'Playback');

/** Selects and, when configured, falls back between renderers for one tile. */
export function PlaybackTransportCell({
  stream,
  offerings,
  defaultTransport = 'webrtc',
  forcedTransport = null,
  fullscreenUpgraded = false,
  ...cellProps
}: PlaybackTransportCellProps) {
  const { t } = useI18n();
  const plan = useMemo(
    () => buildPlaybackTransportPlan(
      stream?.playback_transport,
      offerings,
      defaultTransport,
      forcedTransport
    ),
    [stream?.playback_transport, offerings?.webrtc, offerings?.mse,
      offerings?.hls, defaultTransport, forcedTransport]
  );
  const [transportIndex, setTransportIndex] = useState(0);
  const [transportEpoch, setTransportEpoch] = useState(0);
  const hiddenFailureRef = useRef(false);

  useEffect(() => {
    hiddenFailureRef.current = false;
    setTransportIndex(0);
  }, [stream?.name, stream?.playback_transport, offerings?.webrtc,
    offerings?.mse, offerings?.hls, defaultTransport, forcedTransport]);

  useEffect(() => {
    const resumePreferredTransport = () => {
      // Only recover when page is visible *and* a hidden-time failure was recorded.
      // This keeps ordinary visibility toggles from remounting a healthy player and
      // makes recovery idempotent after the first successful resume.
      if (document.visibilityState === 'hidden' || !hiddenFailureRef.current) return;
      hiddenFailureRef.current = false;
      setTransportIndex(0);
      // A failed WebRTC cell may still be index zero. Remount it to start a
      // fresh peer immediately when the browser resumes the page.
      setTransportEpoch((current) => current + 1);
    };
    document.addEventListener('visibilitychange', resumePreferredTransport);
    return () => document.removeEventListener('visibilitychange', resumePreferredTransport);
  }, []);

  const activeTransport = plan.available[transportIndex];
  const hasRuntimeFallback = transportIndex + 1 < plan.available.length;
  const sourceUnavailableMessage = t('live.cannotConnectToSource');
  const handleTransportFailure = useCallback((failure: PlaybackFailure) => {
    if (hasRuntimeFallback && shouldFallbackPlaybackTransport(failure, {
      streamStatus: stream?.status || stream?.state,
      sourceUnavailableMessage,
    })) {
      // Background tabs may pause media and network activity. Keep the
      // preferred player selected until the page is visible again, then
      // retry it with a fresh connection instead of pinning the tile to HLS.
      if (document.visibilityState === 'hidden') {
        hiddenFailureRef.current = true;
        return;
      }
      setTransportIndex((current) => Math.min(current + 1, plan.available.length - 1));
    }
  }, [hasRuntimeFallback, plan.available.length, sourceUnavailableMessage,
    stream?.status, stream?.state]);

  if (!activeTransport) {
    const unavailable = plan.unavailable[0] || plan.requested[0];
    return (
      <div className="video-cell bg-black text-white flex items-center justify-center min-h-48 rounded-lg">
        <div className="max-w-sm p-5 text-center" role="alert">
          <div className="text-3xl mb-2" aria-hidden="true">⚠</div>
          <p className="font-semibold">{stream?.name}</p>
          <p className="mt-1 text-sm text-white/80">
            {t('live.playbackTransportUnavailable', { transport: transportName(unavailable) })}
          </p>
        </div>
      </div>
    );
  }

  const Cell = CELLS[activeTransport];
  const fallbackUsed = isPlaybackFallback(plan, activeTransport, transportIndex);

  return (
    <>
      <Cell
        key={`${stream?.name}:${activeTransport}:${transportEpoch}`}
        stream={stream}
        {...cellProps}
        fullscreenUpgraded={activeTransport === 'webrtc' ? fullscreenUpgraded : undefined}
        onTransportFailure={handleTransportFailure}
      />
      {fallbackUsed && (
        <span
          className="absolute top-2 inset-s-2 z-30 rounded bg-amber-600/90 px-2 py-1 text-xs font-semibold text-white pointer-events-none"
          title={t('live.playbackFallbackUsed', { transport: transportName(activeTransport) })}
        >
          {t('live.playbackFallbackUsed', { transport: transportName(activeTransport) })}
        </span>
      )}
    </>
  );
}

export default PlaybackTransportCell;
