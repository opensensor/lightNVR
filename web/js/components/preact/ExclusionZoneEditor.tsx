/**
 * Exclusion Zone Editor Component
 *
 * Interactive canvas-based editor for exclusion zones. Exclusion zones
 * suppress detections whose anchor point (the centre of the detection's
 * bounding box) falls inside the polygon; pixels remain visible — this is
 * not a privacy mask.
 *
 * Unlike the detection-zone editor, state is persisted per zone through the
 * exclusion-zone CRUD API as the user edits, so there is no bulk save.
 */

import { useState, useRef, useEffect } from 'preact/hooks';
import { getGo2rtcBaseUrl } from '../../utils/settings-utils.ts';
import { nowMilliseconds } from '../../utils/date-utils.ts';
import { useI18n } from '../../i18n.ts';
import { AlertDialog } from './common/ModalDialog.tsx';
import {
  MAX_ZONE_POINTS,
  appendZonePoint,
  computeImageLetterbox,
  canvasPointToImageFraction,
  imageFractionToCanvasPoint,
  resolveImageAspect,
} from '../../utils/zone-editor-geometry.ts';
import type { ImageLetterbox } from '../../utils/zone-editor-geometry.ts';
import {
  listExclusionZones,
  createExclusionZone,
  updateExclusionZone,
  deleteExclusionZone,
} from '../../api/exclusionZones.ts';
import type { ExclusionZone } from '../../types/streams.ts';
import type { ZonePoint } from '../../types/streams.ts';

export interface ExclusionZoneEditorProps {
  streamName: string;
  streamWidth?: number;
  streamHeight?: number;
  onClose: () => void;
}

const EXCLUSION_COLOR = '#f59e0b'; // amber-500; exclusion zones read as warning/amber vs detection blue/primary
const MIN_ZONE_POINTS = 3;

/** A vertex of a zone in the zone list. */
interface ZonePointRef {
  zoneIndex: number;
  pointIndex: number;
}

interface ZoneDrag {
  zoneIndex: number;
  startX: number;
  startY: number;
}

/** A polygon being drawn that has not been persisted yet. */
interface DraftZone {
  name: string;
  polygon: ZonePoint[];
}

/**
 * Pick a unique default zone name ("Exclusion zone N") so that the
 * server's save-by-name semantics can never overwrite an existing zone
 * when a new draft is created.
 */
function uniqueZoneName(existing: ExclusionZone[], base: string): string {
  const names = new Set(existing.map((zone) => zone.name));
  if (!names.has(base)) return base;
  for (let i = 2; ; i++) {
    const candidate = `${base} ${i}`;
    if (!names.has(candidate)) return candidate;
  }
}

/**
 * ExclusionZoneEditor Component
 * Draw and edit exclusion zones on a stream preview. Edits are persisted
 * immediately via the exclusion-zone CRUD API (create/rename/redraw/delete).
 */
export function ExclusionZoneEditor({ streamName, streamWidth, streamHeight, onClose }: ExclusionZoneEditorProps) {
  const { t } = useI18n();
  const canvasRef = useRef<HTMLCanvasElement | null>(null);
  const imageRef = useRef<HTMLImageElement | null>(null);
  const snapshotTimeoutRef = useRef<ReturnType<typeof setTimeout> | null>(null);
  // Where the image is actually drawn within the canvas (letterboxed).
  const letterboxRef = useRef<ImageLetterbox>({ offsetX: 0, offsetY: 0, drawWidth: 0, drawHeight: 0 });
  const [zones, setZones] = useState<ExclusionZone[]>([]);
  const [loadError, setLoadError] = useState('');
  const [currentZone, setCurrentZone] = useState<DraftZone | null>(null);
  const [selectedZoneIndex, setSelectedZoneIndex] = useState<number | null>(null);
  const [imageLoaded, setImageLoaded] = useState(false);
  const [snapshotUrl, setSnapshotUrl] = useState<string | null>(null);
  const [snapshotAttempt, setSnapshotAttempt] = useState(0);
  const [snapshotError, setSnapshotError] = useState(false);
  const [editMode, setEditMode] = useState('draw'); // 'draw', 'edit', 'delete'
  const [hoveredPoint, setHoveredPoint] = useState<ZonePointRef | null>(null);
  const [draggedPoint, setDraggedPoint] = useState<ZonePointRef | null>(null);
  const [draggedZone, setDraggedZone] = useState<ZoneDrag | null>(null);
  const [busy, setBusy] = useState(false);
  const [opError, setOpError] = useState('');
  const zonesDirtyRef = useRef(false);
  // Name of the zone when its input gained focus; used to detect a real rename on blur.
  const nameAtFocusRef = useRef('');

  const loadZones = async () => {
    try {
      setLoadError('');
      const list = await listExclusionZones(streamName);
      setZones(list);
      return list;
    } catch (error) {
      console.error('Error loading exclusion zones:', error);
      setLoadError(error instanceof Error ? error.message : String(error));
      return [];
    }
  };

  // Load zones from the backend API
  useEffect(() => {
    let isActive = true;
    setCurrentZone(null);
    setSelectedZoneIndex(null);
    setDraggedPoint(null);
    setDraggedZone(null);
    setHoveredPoint(null);
    setLoadError('');
    const run = async () => {
      try {
        const list = await listExclusionZones(streamName);
        if (isActive) setZones(list);
      } catch (error) {
        console.error('Error loading exclusion zones:', error);
        if (isActive) setLoadError(error instanceof Error ? error.message : String(error));
      }
    };

    if (streamName) {
      run();
    }
    return () => { isActive = false; };
  }, [streamName]);

  // Load snapshot for the stream
  useEffect(() => {
    setImageLoaded(false);
    setSnapshotError(false);
    setSnapshotUrl(null);
    if (streamName) {
      let isActive = true;

      // Use go2rtc's snapshot API endpoint via lightNVR reverse proxy
      const loadSnapshot = async () => {
        try {
          const go2rtcBaseUrl = await getGo2rtcBaseUrl();
          if (!isActive) return;
          // Add cache-busting parameter to force fresh snapshot
          const timestamp = nowMilliseconds();
          const url = `${go2rtcBaseUrl}/api/frame.jpeg?src=${encodeURIComponent(streamName)}&t=${timestamp}`;
          setSnapshotUrl(url);
        } catch (err) {
          if (!isActive) return;
          console.warn('Failed to get go2rtc URL, using origin proxy:', err);
          const timestamp = nowMilliseconds();
          const url = `${window.location.origin}/go2rtc/api/frame.jpeg?src=${encodeURIComponent(streamName)}&t=${timestamp}`;
          setSnapshotUrl(url);
        }
      };

      loadSnapshot();

      // Set a timeout to show canvas anyway after 10 seconds
      const timeout = setTimeout(() => {
        if (!isActive) return;
        snapshotTimeoutRef.current = null;
        console.warn('Snapshot not loaded, showing canvas without background');
        setImageLoaded(true);
        setSnapshotError(true);
      }, 10000);
      snapshotTimeoutRef.current = timeout;

      return () => {
        isActive = false;
        clearTimeout(timeout);
        if (snapshotTimeoutRef.current === timeout) snapshotTimeoutRef.current = null;
      };
    }
  }, [streamName, snapshotAttempt]);

  const clearSnapshotTimeout = () => {
    if (snapshotTimeoutRef.current !== null) {
      clearTimeout(snapshotTimeoutRef.current);
      snapshotTimeoutRef.current = null;
    }
  };

  // Read a CSS custom property and return a usable hsl() colour string.
  // The project's theme variables are stored as bare "H S% L%" triplets so we
  // must wrap them in hsl() before passing them to a Canvas 2D context.
  const getThemeColor = (varName: string, fallback: string) => {
    const val = getComputedStyle(document.documentElement).getPropertyValue(varName).trim();
    return val ? `hsl(${val})` : fallback;
  };

  // Draw zones on canvas
  const drawCanvas = () => {
    const canvas = canvasRef.current;
    const image = imageRef.current;
    if (!canvas) return;

    const ctx = canvas.getContext('2d')!;
    const rect = canvas.getBoundingClientRect();

    canvas.width = rect.width;
    canvas.height = rect.height;

    ctx.clearRect(0, 0, canvas.width, canvas.height);

    // Pick an aspect ratio to letterbox against: the loaded snapshot when
    // available, otherwise the stream's configured resolution.
    const imageAspect = resolveImageAspect(image, imageLoaded, snapshotError, streamWidth, streamHeight);
    const letterbox = imageAspect
      ? computeImageLetterbox(canvas.width, canvas.height, imageAspect)
      : { offsetX: 0, offsetY: 0, drawWidth: canvas.width, drawHeight: canvas.height };
    letterboxRef.current = letterbox;

    // Draw the image if loaded
    if (image && imageLoaded && !snapshotError) {
      ctx.fillStyle = '#000';
      ctx.fillRect(0, 0, canvas.width, canvas.height);
      ctx.drawImage(image, letterbox.offsetX, letterbox.offsetY, letterbox.drawWidth, letterbox.drawHeight);
    } else {
      ctx.fillStyle = getThemeColor('--card', '#ffffff');
      ctx.fillRect(0, 0, canvas.width, canvas.height);

      ctx.save();
      ctx.beginPath();
      ctx.rect(letterbox.offsetX, letterbox.offsetY, letterbox.drawWidth, letterbox.drawHeight);
      ctx.clip();

      // Draw grid using the current theme's border colour
      ctx.strokeStyle = getThemeColor('--border', '#e5e7eb');
      ctx.lineWidth = 1;
      for (let i = letterbox.offsetX; i < letterbox.offsetX + letterbox.drawWidth; i += 50) {
        ctx.beginPath();
        ctx.moveTo(i, letterbox.offsetY);
        ctx.lineTo(i, letterbox.offsetY + letterbox.drawHeight);
        ctx.stroke();
      }
      for (let i = letterbox.offsetY; i < letterbox.offsetY + letterbox.drawHeight; i += 50) {
        ctx.beginPath();
        ctx.moveTo(letterbox.offsetX, i);
        ctx.lineTo(letterbox.offsetX + letterbox.drawWidth, i);
        ctx.stroke();
      }
      ctx.restore();
    }

    // Draw existing exclusion zones
    zones.forEach((zone, index) => {
      const isSelected = index === selectedZoneIndex;
      drawZone(ctx, zone, letterboxRef.current, isSelected, false, index);
    });

    // Draw the polygon being drawn
    if (currentZone && currentZone.polygon.length > 0) {
      drawZone(ctx, { ...currentZone, id: '__draft__', stream_name: streamName, created_at: 0, updated_at: 0 },
        letterboxRef.current, true, true, null);
    }
  };

  // Draw a single zone. `letterbox` maps a point's stored [0,1] image
  // fraction to canvas pixels -- see zone-editor-geometry.ts.
  const drawZone = (
    ctx: CanvasRenderingContext2D,
    zone: ExclusionZone,
    letterbox: ImageLetterbox,
    isSelected: boolean,
    isDrawing = false,
    zoneIndex: number | null = null
  ) => {
    if (!zone.polygon || zone.polygon.length === 0) return;

    ctx.save();

    ctx.beginPath();
    zone.polygon.forEach((point, i) => {
      const { x, y } = imageFractionToCanvasPoint(point.x, point.y, letterbox);
      if (i === 0) {
        ctx.moveTo(x, y);
      } else {
        ctx.lineTo(x, y);
      }
    });

    if (!isDrawing) {
      ctx.closePath();
    }

    const color = EXCLUSION_COLOR;
    ctx.fillStyle = isSelected ? `${color}40` : `${color}20`;
    ctx.fill();

    ctx.strokeStyle = isSelected ? color : `${color}b3`;
    ctx.lineWidth = isSelected ? 3 : 2;
    ctx.setLineDash([6, 4]);
    ctx.stroke();
    ctx.setLineDash([]);

    // Draw points
    zone.polygon.forEach((point, i) => {
      const { x, y } = imageFractionToCanvasPoint(point.x, point.y, letterbox);

      const isHovered = hoveredPoint && hoveredPoint.zoneIndex === zoneIndex && hoveredPoint.pointIndex === i;
      const isDragged = draggedPoint && draggedPoint.zoneIndex === zoneIndex && draggedPoint.pointIndex === i;

      ctx.beginPath();
      ctx.arc(x, y, (isHovered || isDragged) ? 8 : (isSelected ? 6 : 4), 0, 2 * Math.PI);
      ctx.fillStyle = (isHovered || isDragged) ? '#ffffff' : (isSelected ? color : '#ffffff');
      ctx.fill();
      ctx.strokeStyle = color;
      ctx.lineWidth = (isHovered || isDragged) ? 3 : 2;
      ctx.stroke();
    });

    // Draw zone label
    if (zone.name && zone.polygon.length > 0) {
      const avgX = zone.polygon.reduce((sum, p) => sum + p.x, 0) / zone.polygon.length;
      const avgY = zone.polygon.reduce((sum, p) => sum + p.y, 0) / zone.polygon.length;
      const { x: centerX, y: centerY } = imageFractionToCanvasPoint(avgX, avgY, letterbox);

      ctx.fillStyle = color;
      ctx.font = 'bold 14px sans-serif';
      ctx.textAlign = 'center';
      ctx.textBaseline = 'middle';

      const textMetrics = ctx.measureText(zone.name);
      ctx.fillStyle = '#ffffff';
      ctx.fillRect(centerX - textMetrics.width / 2 - 4, centerY - 10, textMetrics.width + 8, 20);

      ctx.fillStyle = color;
      ctx.fillText(zone.name, centerX, centerY);
    }

    ctx.restore();
  };

  // Redraw canvas when zones or image changes
  useEffect(() => {
    drawCanvas();
  });

  // Redraw on resize too; the canvas is `w-full h-full` in a responsive
  // modal, so a container resize invalidates letterboxRef otherwise.
  useEffect(() => {
    const canvas = canvasRef.current;
    if (!canvas || typeof ResizeObserver === 'undefined') return;
    const observer = new ResizeObserver(() => drawCanvas());
    observer.observe(canvas);
    return () => observer.disconnect();
  });

  // Persist polygon edits after a drag ends.
  const persistPolygon = async (index: number) => {
    const zone = zones[index];
    if (!zone) return;
    try {
      await updateExclusionZone(streamName, zone.id, { name: zone.name, polygon: zone.polygon });
    } catch (error) {
      console.error('Failed to update exclusion zone:', error);
      setOpError(t('exclusionZones.saveFailed', { message: error instanceof Error ? error.message : String(error) }));
      await loadZones();
    }
  };

  // Handle mouse down
  const handleMouseDown = (e: MouseEvent) => {
    const canvas = canvasRef.current;
    if (!canvas) return;

    const rect = canvas.getBoundingClientRect();
    const { x, y } = canvasPointToImageFraction(
      e.clientX - rect.left, e.clientY - rect.top, letterboxRef.current);

    if (editMode === 'edit') {
      // Check if clicking on a point to drag
      const point = findPointNearCursor(x, y);
      if (point) {
        setDraggedPoint(point);
        setSelectedZoneIndex(point.zoneIndex);
        zonesDirtyRef.current = false;
        return;
      }

      // Check if clicking inside a zone to drag the whole zone
      const clickedZoneIndex = findZoneAtPoint(x, y);
      if (clickedZoneIndex !== null) {
        setDraggedZone({ zoneIndex: clickedZoneIndex, startX: x, startY: y });
        setSelectedZoneIndex(clickedZoneIndex);
        zonesDirtyRef.current = false;
        return;
      }

      // Otherwise deselect
      setSelectedZoneIndex(null);
    }
  };

  // Handle mouse move
  const handleMouseMove = (e: MouseEvent) => {
    const canvas = canvasRef.current;
    if (!canvas) return;

    const rect = canvas.getBoundingClientRect();
    const { x, y } = canvasPointToImageFraction(
      e.clientX - rect.left, e.clientY - rect.top, letterboxRef.current);

    // Update cursor style based on hover
    if (editMode === 'edit' && !draggedPoint && !draggedZone) {
      const point = findPointNearCursor(x, y);
      if (point) {
        canvas.style.cursor = 'move';
        setHoveredPoint(point);
      } else {
        const zoneIndex = findZoneAtPoint(x, y);
        canvas.style.cursor = zoneIndex !== null ? 'grab' : 'default';
        setHoveredPoint(null);
      }
    }

    // Handle point dragging
    if (draggedPoint) {
      canvas.style.cursor = 'move';
      const newZones = [...zones];
      const originalZone = newZones[draggedPoint.zoneIndex]!;
      const newPolygon = [...originalZone.polygon];
      newPolygon[draggedPoint.pointIndex] = { x: clamp01(x), y: clamp01(y) };
      newZones[draggedPoint.zoneIndex] = { ...originalZone, polygon: newPolygon };
      zonesDirtyRef.current = true;
      setZones(newZones);
    }

    // Handle zone dragging
    if (draggedZone) {
      canvas.style.cursor = 'grabbing';
      const deltaX = x - draggedZone.startX;
      const deltaY = y - draggedZone.startY;

      const newZones = [...zones];
      const originalZone = newZones[draggedZone.zoneIndex]!;

      // Move all points by the delta
      newZones[draggedZone.zoneIndex] = {
        ...originalZone,
        polygon: originalZone.polygon.map(point => ({
          x: clamp01(point.x + deltaX),
          y: clamp01(point.y + deltaY)
        })),
      };

      setZones(newZones);
      zonesDirtyRef.current = true;
      // Update start position for next move
      setDraggedZone({ ...draggedZone, startX: x, startY: y });
    }
  };

  const clamp01 = (value: number) => Math.min(1, Math.max(0, value));

  // Handle mouse up
  const handleMouseUp = () => {
    const draggedIndex = draggedPoint ? draggedPoint.zoneIndex : draggedZone ? draggedZone.zoneIndex : null;
    setDraggedPoint(null);
    setDraggedZone(null);
    const canvas = canvasRef.current;
    if (canvas) {
      canvas.style.cursor = 'default';
    }
    // Persist the polygon edit if anything actually moved.
    if (draggedIndex !== null && zonesDirtyRef.current) {
      zonesDirtyRef.current = false;
      persistPolygon(draggedIndex);
    }
  };

  // Handle canvas click (for draw and delete modes)
  const handleCanvasClick = (e: MouseEvent) => {
    const canvas = canvasRef.current;
    if (!canvas) return;

    const rect = canvas.getBoundingClientRect();
    const { x, y } = canvasPointToImageFraction(
      e.clientX - rect.left, e.clientY - rect.top, letterboxRef.current);

    if (editMode === 'draw') {
      // Add point to current zone
      if (!currentZone) {
        setCurrentZone({
          name: uniqueZoneName(zones, t('exclusionZones.zoneNumber', { number: zones.length + 1 })),
          polygon: [{ x, y }],
        });
      } else {
        setCurrentZone({
          ...currentZone,
          polygon: appendZonePoint(currentZone.polygon, { x, y })
        });
      }
    } else if (editMode === 'delete') {
      // Delete zone
      const clickedZoneIndex = findZoneAtPoint(x, y);
      if (clickedZoneIndex !== null) {
        void deleteZoneAt(clickedZoneIndex);
      }
    }
  };

  // Find zone at point
  const findZoneAtPoint = (x: number, y: number) => {
    for (let i = zones.length - 1; i >= 0; i--) {
      const zone = zones[i]!;
      if (isPointInPolygon({ x, y }, zone.polygon)) {
        return i;
      }
    }
    return null;
  };

  // Find point near cursor (for dragging)
  const findPointNearCursor = (x: number, y: number, threshold = 0.02) => {
    for (let i = 0; i < zones.length; i++) {
      const zone = zones[i]!;
      for (let j = 0; j < zone.polygon.length; j++) {
        const point = zone.polygon[j]!;
        const distance = Math.sqrt(Math.pow(point.x - x, 2) + Math.pow(point.y - y, 2));
        if (distance < threshold) {
          return { zoneIndex: i, pointIndex: j };
        }
      }
    }
    return null;
  };

  // Check if point is in polygon
  const isPointInPolygon = (point: ZonePoint, polygon: ZonePoint[]) => {
    let inside = false;
    for (let i = 0, j = polygon.length - 1; i < polygon.length; j = i++) {
      const xi = polygon[i]!.x, yi = polygon[i]!.y;
      const xj = polygon[j]!.x, yj = polygon[j]!.y;

      const intersect = ((yi > point.y) !== (yj > point.y))
        && (point.x < (xj - xi) * (point.y - yi) / (yj - yi) + xi);
      if (intersect) inside = !inside;
    }
    return inside;
  };

  // Complete current zone: create it on the backend
  const completeZone = async () => {
    if (!currentZone || currentZone.polygon.length < MIN_ZONE_POINTS || busy) return;
    setBusy(true);
    try {
      await createExclusionZone(streamName, { name: currentZone.name, polygon: currentZone.polygon });
      setCurrentZone(null);
      const list = await loadZones();
      setSelectedZoneIndex(list.length - 1);
    } catch (error) {
      console.error('Failed to create exclusion zone:', error);
      setOpError(t('exclusionZones.saveFailed', { message: error instanceof Error ? error.message : String(error) }));
    } finally {
      setBusy(false);
    }
  };

  // Cancel current zone
  const cancelZone = () => {
    setCurrentZone(null);
  };

  // Delete a zone via the API and drop it from local state
  const deleteZoneAt = async (index: number) => {
    const zone = zones[index];
    if (!zone || busy) return;
    setBusy(true);
    try {
      await deleteExclusionZone(streamName, zone.id);
      setZones((prev) => prev.filter((_, i) => i !== index));
      setSelectedZoneIndex(null);
    } catch (error) {
      console.error('Failed to delete exclusion zone:', error);
      setOpError(t('exclusionZones.deleteFailed', { message: error instanceof Error ? error.message : String(error) }));
    } finally {
      setBusy(false);
    }
  };

  // Rename a zone on blur; empty names revert to the pre-focus value.
  const renameZone = async (index: number, rawName: string) => {
    const trimmed = rawName.trim();
    const zone = zones[index];
    if (!zone) return;
    const original = nameAtFocusRef.current;
    if (!trimmed) {
      // Revert the in-memory edit; nothing is sent to the server.
      setZones((prev) => prev.map((z, i) => (i === index ? { ...z, name: original || zone.name } : z)));
      return;
    }
    if (trimmed === original) return;
    setZones((prev) => prev.map((z, i) => (i === index ? { ...z, name: trimmed } : z)));
    try {
      await updateExclusionZone(streamName, zone.id, { name: trimmed, polygon: zone.polygon });
    } catch (error) {
      console.error('Failed to rename exclusion zone:', error);
      setOpError(t('exclusionZones.saveFailed', { message: error instanceof Error ? error.message : String(error) }));
      await loadZones();
    }
  };

  const updateZoneName = (index: number, value: string) => {
    const newZones = [...zones];
    newZones[index] = { ...newZones[index]!, name: value };
    setZones(newZones);
  };

  return <>
    <div className="app-modal-overlay app-modal-overlay--nested fixed inset-0 bg-black bg-opacity-75 flex items-center justify-center p-4">
      <div className="bg-card text-card-foreground rounded-lg shadow-xl w-full max-w-7xl max-h-[95vh] overflow-hidden flex flex-col">
        {/* Header */}
        <div className="flex justify-between items-center p-6 border-b border-border">
          <div>
            <div className="flex items-center gap-3">
              <h3 className="text-2xl font-bold">{t('exclusionZones.title')}</h3>
              <span className="text-xs font-semibold uppercase tracking-wide px-2 py-1 rounded border border-amber-500/60 bg-amber-500/15 text-amber-600 dark:text-amber-400">
                {t('exclusionZones.badge')}
              </span>
            </div>
            <p className="text-sm text-muted-foreground mt-1">
              {t('exclusionZones.subtitle', { streamName })}
            </p>
            <p className="text-xs text-amber-700 dark:text-amber-400 mt-2 max-w-xl">
              {t('exclusionZones.help')}
            </p>
          </div>
          <button
            onClick={onClose}
            className="text-muted-foreground hover:text-foreground transition-colors p-2 rounded-full hover:bg-muted"
            aria-label={t('common.close')}
            title={t('common.close')}
          >
            <svg className="w-6 h-6" fill="none" stroke="currentColor" viewBox="0 0 24 24">
              <path strokeLinecap="round" strokeLinejoin="round" strokeWidth={2} d="M6 18L18 6M6 6l12 12" />
            </svg>
          </button>
        </div>

        {loadError && (
          <div className="mx-6 mt-4 rounded-md border border-[hsl(var(--danger))] bg-[hsl(var(--danger-muted))] text-[hsl(var(--danger-muted-foreground))] px-4 py-2 text-sm" role="alert">
            {t('exclusionZones.loadFailed', { message: loadError })}
          </div>
        )}

        {/* Content */}
        <div className="flex-1 overflow-hidden flex">
          {/* Canvas Area */}
          <div className="flex-1 p-6 flex flex-col">
            <div className="flex-1 relative bg-muted rounded-lg overflow-hidden">
              {snapshotUrl && (
                <img
                  key={snapshotUrl}
                  ref={imageRef}
                  src={snapshotUrl}
                  alt={t('zoneEditor.streamPreviewAlt')}
                  className="hidden"
                  crossOrigin="anonymous"
                  onLoad={(event) => {
                    if (event.currentTarget !== imageRef.current) return;
                    clearSnapshotTimeout();
                    setImageLoaded(true);
                    setSnapshotError(false);
                    drawCanvas();
                  }}
                  onError={(e) => {
                    if (e.currentTarget !== imageRef.current) return;
                    clearSnapshotTimeout();
                    console.error('Failed to load exclusion-zone snapshot:', e);
                    setSnapshotError(true);
                    setImageLoaded(true); // Show canvas anyway
                  }}
                />
              )}
              <canvas
                ref={canvasRef}
                onClick={handleCanvasClick}
                onMouseDown={handleMouseDown}
                onMouseMove={handleMouseMove}
                onMouseUp={handleMouseUp}
                onMouseLeave={handleMouseUp}
                className="w-full h-full cursor-crosshair"
                style={{ display: imageLoaded ? 'block' : 'none', minHeight: '400px' }}
              />
              {!imageLoaded && (
                <div className="absolute inset-0 flex items-center justify-center flex-col space-y-2">
                  <div className="animate-spin rounded-full h-12 w-12 border-b-2 border-amber-500"></div>
                  <p className="text-muted-foreground">{t('zoneEditor.loadingSnapshot')}</p>
                  <p className="text-xs text-muted-foreground">{t('zoneEditor.usingGo2rtcSnapshotApi')}</p>
                </div>
              )}
              {imageLoaded && snapshotError && (
                <div className="absolute top-4 inset-s-4 bg-[hsl(var(--warning-muted))] border border-[hsl(var(--warning))] text-[hsl(var(--warning-muted-foreground))] px-3 py-2 rounded text-sm">
                  ⚠️ {t('zoneEditor.snapshotUnavailable')}
                  <button
                    type="button"
                    className="ms-2 underline"
                    onClick={() => setSnapshotAttempt(attempt => attempt + 1)}
                  >
                    {t('common.retry')}
                  </button>
                </div>
              )}
            </div>

            {/* Toolbar */}
            <div className="mt-4 flex items-center justify-between bg-muted p-3 rounded-lg">
              <div className="flex space-x-2">
                <button
                  onClick={() => setEditMode('draw')}
                  className={`px-4 py-2 rounded ${editMode === 'draw' ? 'bg-amber-500 text-black' : 'bg-background'}`}
                >
                  ✏️ {t('zoneEditor.drawZone')}
                </button>
                <button
                  onClick={() => setEditMode('edit')}
                  className={`px-4 py-2 rounded ${editMode === 'edit' ? 'bg-amber-500 text-black' : 'bg-background'}`}
                >
                  ✋ {t('zoneEditor.selectZone')}
                </button>
                <button
                  onClick={() => setEditMode('delete')}
                  className={`px-4 py-2 rounded ${editMode === 'delete' ? 'bg-[hsl(var(--danger))] text-[hsl(var(--danger-foreground))]' : 'bg-background'}`}
                >
                  🗑️ {t('common.delete')}
                </button>
              </div>

              {currentZone && (
                <div className="flex space-x-2 items-center">
                  <button onClick={completeZone} disabled={currentZone.polygon.length < MIN_ZONE_POINTS || busy} className="btn-success disabled:opacity-50">
                    {t('zoneEditor.completeZoneWithPoints', { count: currentZone.polygon.length })}
                  </button>
                  <button onClick={cancelZone} className="btn-secondary">
                    {t('common.cancel')}
                  </button>
                  {currentZone.polygon.length < MIN_ZONE_POINTS && (
                    <span role="status" className="self-center text-sm text-muted-foreground">
                      {t('exclusionZones.minPoints', { count: MIN_ZONE_POINTS })}
                    </span>
                  )}
                  {currentZone.polygon.length >= MAX_ZONE_POINTS && (
                    <span role="status" className="self-center text-sm text-muted-foreground">
                      {t('zoneEditor.maxPointsReached', { count: MAX_ZONE_POINTS })}
                    </span>
                  )}
                </div>
              )}
            </div>
          </div>

          {/* Sidebar - Exclusion zone list */}
          <div className="w-80 border-s border-border p-6 overflow-y-auto">
            <h4 className="font-semibold mb-4">{t('exclusionZones.zonesCount', { count: zones.length })}</h4>

            {zones.length === 0 && (
              <p className="text-sm text-muted-foreground">
                {t('exclusionZones.noZones')}
              </p>
            )}

            {zones.map((zone, index) => (
              <div /* eslint-disable-line jsx-a11y/click-events-have-key-events, jsx-a11y/no-static-element-interactions -- pointer shortcut; keyboard focus entering the row selects it too */
                key={zone.id}
                className={`mb-3 p-3 rounded border ${
                  index === selectedZoneIndex ? 'border-amber-500 bg-amber-500/10' : 'border-border'
                }`}
                aria-current={index === selectedZoneIndex ? 'true' : undefined}
                onFocusIn={(event: FocusEvent) => {
                  // Keyboard only: re-rendering on pointer focus would break the first input interaction.
                  if ((event.target as HTMLElement).matches(':focus-visible')) setSelectedZoneIndex(index);
                }}
                onClick={() => setSelectedZoneIndex(index)}
              >
                <div className="flex items-center justify-between gap-2 mb-2">
                  <span className="text-[10px] font-semibold uppercase tracking-wide px-2 py-0.5 rounded border border-amber-500/60 bg-amber-500/15 text-amber-700 dark:text-amber-400">
                    {t('exclusionZones.badge')}
                  </span>
                  <button
                    type="button"
                    className="text-muted-foreground hover:text-[hsl(var(--danger))] transition-colors p-1 rounded"
                    aria-label={t('common.delete')}
                    title={t('common.delete')}
                    disabled={busy}
                    onClick={(e) => {
                      e.stopPropagation();
                      void deleteZoneAt(index);
                    }}
                  >
                    <svg className="w-4 h-4" fill="none" stroke="currentColor" viewBox="0 0 24 24">
                      <path strokeLinecap="round" strokeLinejoin="round" strokeWidth={2} d="M19 7l-.867 12.142A2 2 0 0116.138 21H7.862a2 2 0 01-1.995-1.858L5 7m5 4v6m4-6v6m1-10V4a1 1 0 00-1-1h-4a1 1 0 00-1 1v3M4 7h16" />
                    </svg>
                  </button>
                </div>

                <input
                  type="text"
                  value={zone.name}
                  onFocus={() => { nameAtFocusRef.current = zone.name; }}
                  onChange={(e) => updateZoneName(index, (e.target as HTMLInputElement).value)}
                  onBlur={(e) => void renameZone(index, (e.target as HTMLInputElement).value)}
                  onKeyDown={(e) => {
                    if (e.key === 'Enter') (e.target as HTMLInputElement).blur();
                  }}
                  className="w-full mb-2 px-2 py-1 border border-input rounded bg-background text-foreground"
                  placeholder={t('zoneEditor.zoneNamePlaceholder')}
                />

                <p className="text-xs text-muted-foreground">
                  {t('zoneEditor.pointsCount', { count: zone.polygon.length })}
                </p>
              </div>
            ))}
          </div>
        </div>

        {/* Footer */}
        <div className="flex justify-end space-x-3 p-6 border-t border-border">
          <button onClick={onClose} className="btn-primary">
            {t('common.done')}
          </button>
        </div>
      </div>
    </div>
    <AlertDialog
      isOpen={Boolean(opError)}
      onClose={() => setOpError('')}
      title={t('exclusionZones.title')}
      message={opError}
      closeLabel={t('common.close')}
    />
  </>;
}
