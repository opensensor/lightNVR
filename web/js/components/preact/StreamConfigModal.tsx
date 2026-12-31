import { blocksMotion } from '../../utils/motionFilter.ts';
import { getStreamZones } from '../../api/mediaLifecycle.ts';
/**
 * Stream Configuration Modal Component
 * Expanded, responsive modal with accordion sections for stream configuration
 */

import { useState, useEffect, useRef, useCallback } from 'preact/hooks';
import { ZoneEditor } from './ZoneEditor.tsx';
import { ExclusionZoneEditor } from './ExclusionZoneEditor.tsx';
import { AsyncButton } from './AsyncButton.tsx';
import { obfuscateUrlCredentials } from '../../utils/url-utils.ts';
import { useI18n } from '../../i18n.ts';
import { showStatusMessage } from './ToastContainer.tsx';
import type { ComponentChildren } from 'preact';
import type { LiveTransport, TransportOfferings } from '../../types/core.ts';
import type {
  DetectionModel,
  DetectionZone,
  ExpandedSections,
  StreamFormState,
  StreamInputHandler,
} from '../../types/streams.ts';
import { inlineSideOfArrow } from '../../utils/a11y.ts';

interface RecordingScheduleGridProps {
  schedule: boolean[];
  onChange: (schedule: boolean[]) => void;
}

interface AccordionSectionProps {
  title: ComponentChildren;
  isExpanded: boolean;
  onToggle: () => void;
  children?: ComponentChildren;
  badge?: ComponentChildren;
}

export interface StreamConfigModalProps {
  isEditing: boolean;
  isCloning?: boolean;
  currentStream: StreamFormState;
  detectionModels: DetectionModel[];
  expandedSections: ExpandedSections;
  onToggleSection: (section: keyof ExpandedSections) => void;
  onInputChange: StreamInputHandler;
  onThresholdChange: (event: Event) => void;
  onTestConnection: () => void;
  /** Returns the save promise so AsyncButton can track it. */
  onSave: (event?: Event) => unknown;
  onClose: () => void;
  onRefreshModels: () => void;
  audioDisabled?: boolean;
  hideCredentials?: boolean;
  transportOfferings?: TransportOfferings;
}

const primaryAccentStyle = { accentColor: 'hsl(var(--primary))' };
const HOURS_PER_DAY = 24;
const HOURS_PER_WEEK = 7 * HOURS_PER_DAY;

const isCustomApiUrl = (url: unknown) =>
  typeof url === 'string' && (url.startsWith('http://') || url.startsWith('https://'));

const getDetectionModelSelectValue = (modelValue: string) => {
  if (!modelValue) {
    return '';
  }
  return isCustomApiUrl(modelValue) ? 'api-detection' : modelValue;
};

/**
 * Recording Schedule Grid Component
 * Interactive 7-day × 24-hour weekly grid for scheduling continuous recording
 */
export function RecordingScheduleGrid({ schedule, onChange }: RecordingScheduleGridProps) {
  const { t } = useI18n();
  const isDragging = useRef(false);
  const dragValue = useRef(true);
  const cellsRef = useRef<HTMLDivElement | null>(null);
  const [focusedCell, setFocusedCell] = useState({ day: 0, hour: 0 });

  const DAYS = [
    t('streamsConfig.sunShort'),
    t('streamsConfig.monShort'),
    t('streamsConfig.tueShort'),
    t('streamsConfig.wedShort'),
    t('streamsConfig.thuShort'),
    t('streamsConfig.friShort'),
    t('streamsConfig.satShort')
  ];
  const HOURS = Array.from({ length: HOURS_PER_DAY }, (_, i) => {
    if (i === 0) return '12am';
    if (i < 12) return `${i}am`;
    if (i === 12) return '12pm';
    return `${i - 12}pm`;
  });

  useEffect(() => {
    const handleMouseUp = () => { isDragging.current = false; };
    window.addEventListener('mouseup', handleMouseUp);
    return () => window.removeEventListener('mouseup', handleMouseUp);
  }, []);

  const handleCellMouseDown = useCallback((e: MouseEvent, dayIdx: number, hourIdx: number) => {
    e.preventDefault();
    const newVal = !schedule[dayIdx * HOURS_PER_DAY + hourIdx];
    dragValue.current = newVal;
    isDragging.current = true;
    const s = schedule.slice();
    s[dayIdx * HOURS_PER_DAY + hourIdx] = newVal;
    onChange(s);
  }, [schedule, onChange]);

  const handleCellMouseEnter = useCallback((dayIdx: number, hourIdx: number) => {
    if (!isDragging.current) return;
    const s = schedule.slice();
    s[dayIdx * HOURS_PER_DAY + hourIdx] = dragValue.current;
    onChange(s);
  }, [schedule, onChange]);

  const handleCellKeyDown = (e: KeyboardEvent, dayIdx: number, hourIdx: number) => {
    if (e.key === ' ' || e.key === 'Enter') {
      e.preventDefault();
      const s = schedule.slice();
      s[dayIdx * HOURS_PER_DAY + hourIdx] = !schedule[dayIdx * HOURS_PER_DAY + hourIdx];
      onChange(s);
      return;
    }
    const side = inlineSideOfArrow(e.key);
    let day = dayIdx;
    let hour = hourIdx;
    if (side) day += side === 'end' ? 1 : -1;
    else if (e.key === 'ArrowDown') hour += 1;
    else if (e.key === 'ArrowUp') hour -= 1;
    else return;
    e.preventDefault();
    day = Math.min(Math.max(day, 0), DAYS.length - 1);
    hour = Math.min(Math.max(hour, 0), HOURS_PER_DAY - 1);
    setFocusedCell({ day, hour });
    cellsRef.current?.querySelector<HTMLElement>(`[data-schedule-cell="${day}-${hour}"]`)?.focus();
  };

  const toggleDay = useCallback((dayIdx: number) => {
    const allOn = Array.from({ length: HOURS_PER_DAY }).every(
      (_, h) => schedule[dayIdx * HOURS_PER_DAY + h]
    );
    const s = schedule.slice();
    for (let h = 0; h < HOURS_PER_DAY; h++) s[dayIdx * HOURS_PER_DAY + h] = !allOn;
    onChange(s);
  }, [schedule, onChange]);

  const toggleHour = useCallback((hourIdx: number) => {
    const allOn = Array.from({ length: 7 }).every((_, d) => schedule[d * HOURS_PER_DAY + hourIdx]);
    const s = schedule.slice();
    for (let d = 0; d < 7; d++) s[d * HOURS_PER_DAY + hourIdx] = !allOn;
    onChange(s);
  }, [schedule, onChange]);

  /** Build the boolean pattern array for a given preset key */
  const getPresetPattern = useCallback((preset: string) => {
    const p: boolean[] = Array(HOURS_PER_WEEK).fill(false);
    if (preset === 'weekdays') {
      for (let d = 1; d <= 5; d++) for (let h = 0; h < HOURS_PER_DAY; h++) p[d * HOURS_PER_DAY + h] = true;
    } else if (preset === 'business') {
      for (let d = 1; d <= 5; d++) for (let h = 8; h < 18; h++) p[d * HOURS_PER_DAY + h] = true;
    } else if (preset === 'nights') {
      for (let d = 0; d < 7; d++) {
        for (let h = 0; h < 6; h++) p[d * HOURS_PER_DAY + h] = true;
        for (let h = 20; h < HOURS_PER_DAY; h++) p[d * HOURS_PER_DAY + h] = true;
      }
    } else if (preset === 'weekends') {
      for (const d of [0, 6]) for (let h = 0; h < HOURS_PER_DAY; h++) p[d * HOURS_PER_DAY + h] = true;
    }
    return p;
  }, []);

  /** Check if every hour in a preset's pattern is currently enabled */
  const isPresetActive = useCallback((presetKey: string) => {
    const pattern = getPresetPattern(presetKey);
    return pattern.some(Boolean) && pattern.every((on, i) => !on || schedule[i]);
  }, [schedule, getPresetPattern]);

  const applyPreset = useCallback((preset: string) => {
    // Absolute presets — always replace the entire schedule
    if (preset === 'all') { onChange(Array(HOURS_PER_WEEK).fill(true)); return; }
    if (preset === 'none') { onChange(Array(HOURS_PER_WEEK).fill(false)); return; }

    // Toggleable presets — OR on / remove off
    const pattern = getPresetPattern(preset);
    const active = isPresetActive(preset);
    const s = schedule.slice();
    for (let i = 0; i < HOURS_PER_WEEK; i++) {
      if (pattern[i]) s[i] = !active;
    }
    onChange(s);
  }, [schedule, onChange, getPresetPattern, isPresetActive]);

  const scheduledHours = schedule.filter(Boolean).length;
  const PRESETS = [
    { key: 'all', label: '24/7' },
    { key: 'weekdays', label: t('streamsConfig.weekdays') },
    { key: 'business', label: t('streamsConfig.businessHours') },
    { key: 'nights', label: t('streamsConfig.nights') },
    { key: 'weekends', label: t('streamsConfig.weekends') },
    { key: 'none', label: t('streamsConfig.clearAll') },
  ];

  return (
    <div className="space-y-2 select-none" style={{ userSelect: 'none' }}>
      {/* Presets & counter */}
      <div className="flex flex-wrap items-center gap-1.5">
        <span className="text-xs text-muted-foreground font-medium">{t('streamsConfig.quickSelect')}:</span>
        {PRESETS.map(p => {
          const toggleable = p.key !== 'all' && p.key !== 'none';
          const active = toggleable && isPresetActive(p.key);
          return (
            <button
              key={p.key}
              type="button"
              onClick={() => applyPreset(p.key)}
              className={`px-2 py-0.5 text-xs rounded-full border transition-all duration-150 font-medium ${
                active
                  ? 'bg-primary text-primary-foreground border-primary shadow-sm'
                  : 'border-border hover:bg-primary/10 hover:border-primary/40 hover:text-primary'
              }`}
            >
              {p.label}
            </button>
          );
        })}
        <span className="ms-auto text-xs font-semibold text-primary tabular-nums">
          {t('streamsConfig.hoursPerWeek', { count: scheduledHours })}
        </span>
      </div>

      {/* Grid */}
      <div className="overflow-x-auto rounded-lg border border-border bg-card p-3">
        <div style={{ minWidth: '340px' }}>
          {/* Day header row */}
          <div className="flex mb-1">
            <div className="flex-shrink-0" style={{ width: '28px' }} />
            {DAYS.map((day, dayIdx) => (
              <button
                key={day}
                type="button"
                title={t('streamsConfig.toggleAllDay', { day })}
                onClick={() => toggleDay(dayIdx)}
                className="flex-1 text-center text-[10px] font-semibold text-muted-foreground hover:text-primary hover:bg-primary/10 rounded transition-colors py-0.5 leading-none"
              >
                {day}
              </button>
            ))}
          </div>

          {/* Hour rows */}
          <div ref={cellsRef} role="group" aria-label={t('streamsConfig.onASchedule')}>
          {HOURS.map((hourLabel, hourIdx) => (
            <div key={hourIdx} className="flex items-center" style={{ height: '13px', marginBottom: '1px' }}>
              {/* Hour label — clickable to toggle row */}
              <button
                type="button"
                title={t('streamsConfig.toggleHourAllDays', { hour: hourLabel })}
                onClick={() => toggleHour(hourIdx)}
                className="flex-shrink-0 flex items-center justify-end pe-1.5 hover:text-primary transition-colors"
                style={{ width: '28px', height: '13px' }}
              >
                {hourIdx % 3 === 0 && (
                  <span className="text-[9px] text-muted-foreground leading-none">{hourLabel}</span>
                )}
              </button>
              {/* Day cells */}
              {DAYS.map((_, dayIdx) => {
                const isActive = !!schedule[dayIdx * HOURS_PER_DAY + hourIdx];
                return (
                  <div
                    key={dayIdx}
                    role="checkbox"
                    aria-checked={isActive}
                    aria-label={`${DAYS[dayIdx]} ${hourLabel}`}
                    data-schedule-cell={`${dayIdx}-${hourIdx}`}
                    tabIndex={focusedCell.day === dayIdx && focusedCell.hour === hourIdx ? 0 : -1}
                    onFocus={() => setFocusedCell({ day: dayIdx, hour: hourIdx })}
                    onKeyDown={(e) => handleCellKeyDown(e, dayIdx, hourIdx)}
                    className={`flex-1 rounded-sm cursor-pointer transition-colors focus-visible:outline focus-visible:outline-2 focus-visible:outline-primary ${
                      isActive
                        ? 'bg-primary/70 hover:bg-primary'
                        : 'bg-muted/40 hover:bg-muted/80'
                    }`}
                    style={{ height: '12px', margin: '0 1px' }}
                    onMouseDown={(e) => handleCellMouseDown(e, dayIdx, hourIdx)}
                    onMouseEnter={() => handleCellMouseEnter(dayIdx, hourIdx)}
                  />
                );
              })}
            </div>
          ))}
          </div>

          {/* Legend */}
          <div className="flex items-center justify-end gap-3 mt-2 pt-2 border-t border-border/50">
            <div className="flex items-center gap-1">
              <div className="w-3 h-2.5 rounded-sm bg-muted/40 border border-border/30" />
              <span className="text-[10px] text-muted-foreground">{t('streamsConfig.noRecording')}</span>
            </div>
            <div className="flex items-center gap-1">
              <div className="w-3 h-2.5 rounded-sm bg-primary/70" />
              <span className="text-[10px] text-muted-foreground">{t('streamsConfig.recordingActive')}</span>
            </div>
            <span className="text-[10px] text-muted-foreground italic">{t('streamsConfig.clickHeadersOrDragCells')}</span>
          </div>
        </div>
      </div>
    </div>
  );
}

/**
 * Accordion Section Component
 */
function AccordionSection({ title, isExpanded, onToggle, children, badge }: AccordionSectionProps) {
  return (
    <div className="border border-border rounded-lg mb-3">
      <button
        type="button"
        onClick={onToggle}
        className="w-full flex items-center justify-between p-4 text-start hover:bg-muted/50 transition-colors rounded-t-lg"
      >
        <div className="flex items-center space-x-2">
          <h4 className="text-md font-semibold text-foreground">{title}</h4>
          {badge && (
            <span className="px-2 py-0.5 text-xs rounded-full bg-primary/10 text-primary">
              {badge}
            </span>
          )}
        </div>
        <svg
          className={`w-5 h-5 transition-transform ${isExpanded ? 'transform rotate-180' : ''}`}
          fill="none"
          stroke="currentColor"
          viewBox="0 0 24 24"
        >
          <path strokeLinecap="round" strokeLinejoin="round" strokeWidth={2} d="M19 9l-7 7-7-7" />
        </svg>
      </button>
      {isExpanded && (
        <div className="p-4 pt-3 space-y-4 border-t border-border">
          {children}
        </div>
      )}
    </div>
  );
}

/**
 * Main Stream Configuration Modal
 */
export function StreamConfigModal({
  isEditing,
  isCloning = false,
  currentStream,
  detectionModels,
  expandedSections,
  onToggleSection,
  onInputChange,
  onThresholdChange,
  onTestConnection,
  onSave,
  onClose,
  onRefreshModels,
  audioDisabled = false,
  hideCredentials = false,
  transportOfferings = { webrtc: true, mse: true, hls: true }
}: StreamConfigModalProps) {
  const { t } = useI18n();
  const [showZoneEditor, setShowZoneEditor] = useState(false);
  const [showExclusionZoneEditor, setShowExclusionZoneEditor] = useState(false);
  const [detectionZones, setDetectionZones] = useState<DetectionZone[]>(currentStream.detectionZones || []);

  // Keep a ref to onInputChange so the zones-load effect never needs it as a
  // dependency. If we put onInputChange in the dependency array, calling it
  // would trigger a parent re-render, which would create a new onInputChange
  // function, which would cause the effect to re-run and re-fetch zones again,
  // leading to an infinite (or at least very noisy) loop of fetches.
  const onInputChangeRef = useRef(onInputChange);
  // Always point the ref to the latest onInputChange so the effect below can
  // safely use onInputChangeRef.current without depending on onInputChange
  // itself. This gives us "latest callback" semantics without re-running the
  // effect whenever the parent recreates onInputChange.
  useEffect(() => {
    onInputChangeRef.current = onInputChange;
  }, [onInputChange]);

  // Load zones from API when the modal opens for an existing stream.
  //
  // IMPORTANT: This effect intentionally only depends on isEditing and
  // currentStream.name. It does NOT depend on onInputChange by design:
  // - We only want to fetch zones when the target stream changes or when we
  //   switch into/out of editing mode, not whenever the parent re-renders.
  // - onInputChange is typically recreated on each parent render; including it
  //   would cause this effect to re-run and re-fetch zones far more often than
  //   needed, potentially creating an infinite loop (fetch → onInputChange →
  //   parent re-render → new onInputChange → effect re-run → fetch ...).
  //
  // Using onInputChangeRef.current inside the effect lets us always call the
  // latest onInputChange implementation without adding it to the dependency
  // array, which is why the ref pattern is used here.
  useEffect(() => {
    const loadZones = async () => {
      if (!isEditing || !currentStream.name) {
        return;
      }

      try {
        const data = await getStreamZones(currentStream.name);
        setDetectionZones(data.zones);
        onInputChangeRef.current({ target: { name: 'detectionZones', value: data.zones } });
      } catch (error) {
        console.error('Error loading zones:', error);
        const errorMessage = ((error as Error) && (error as Error).message) ? (error as Error).message : String(error || '');
        showStatusMessage(
          t('streamsConfig.zonesLoadError', { errorMessage }),
          'error'
        );
      }
    };

    loadZones();
  }, [isEditing, currentStream.name]);

  const handleZonesChange = (zones: DetectionZone[]) => {
    setDetectionZones(zones);
    // Update currentStream with new zones
    onInputChange({ target: { name: 'detectionZones', value: zones } });
  };

  return (
    <>
      {showZoneEditor && (
        <ZoneEditor
          streamName={currentStream.name}
          streamWidth={currentStream.width}
          streamHeight={currentStream.height}
          zones={detectionZones}
          onZonesChange={handleZonesChange}
          onClose={() => setShowZoneEditor(false)}
        />
      )}
      {showExclusionZoneEditor && (
        <ExclusionZoneEditor
          streamName={currentStream.name}
          streamWidth={currentStream.width}
          streamHeight={currentStream.height}
          onClose={() => setShowExclusionZoneEditor(false)}
        />
      )}
    <div id="stream-modal" className="app-modal-overlay fixed inset-0 bg-black bg-opacity-50 flex items-center justify-center p-4">
      <div className="bg-card text-card-foreground rounded-lg shadow-xl w-full max-w-5xl max-h-[95vh] overflow-hidden flex flex-col">
        {/* Header */}
        <div className="flex justify-between items-center p-6 border-b border-border flex-shrink-0">
          <div>
            <h3 className="text-2xl font-bold">{isEditing ? t('streams.editStream') : isCloning ? t('streams.cloneStream') : t('streams.addStream')}</h3>
            <p className="text-sm text-muted-foreground mt-1">
              {t('streamsConfig.subtitle')}
            </p>
          </div>
          <button
            onClick={onClose}
            aria-label={t('common.close')}
            className="text-muted-foreground hover:text-foreground transition-colors p-2 rounded-full hover:bg-muted"
          >
            <svg className="w-6 h-6" fill="none" stroke="currentColor" viewBox="0 0 24 24">
              <path strokeLinecap="round" strokeLinejoin="round" strokeWidth={2} d="M6 18L18 6M6 6l12 12" />
            </svg>
          </button>
        </div>

        {/* Scrollable Content */}
        <div className="flex-1 overflow-y-auto p-6">
          <form id="stream-form" className="space-y-3">

            {/* Basic Settings Section */}
            <AccordionSection
              title={t('streamsConfig.basicSettings')}
              isExpanded={expandedSections.basic}
              onToggle={() => onToggleSection('basic')}
            >
              <div className="grid grid-cols-1 md:grid-cols-2 gap-4">
                <div className="md:col-span-2">
                  <label htmlFor="stream-name" className="block text-sm font-medium mb-2">
                    {t('streamsConfig.streamName')} <span className="text-destructive">*</span>
                  </label>
                  <input
                    type="text"
                    id="stream-name"
                    name="name"
                    className={`w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground ${isEditing ? 'bg-muted/30' : ''}`}
                    value={currentStream.name}
                    onChange={onInputChange}
                    disabled={isEditing}
                    required
                    pattern="[A-Za-z0-9_\-][A-Za-z0-9._\-]*"
                    title={t('streamsConfig.streamNameAllowedChars')}
                    placeholder={t('streamsConfig.streamNamePlaceholder')}
                  />
                  {isEditing ? (
                    <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.streamNameImmutable')}</p>
                  ) : (
                    <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.streamNameAllowedChars')}</p>
                  )}
                </div>

                <div className="md:col-span-2">
                  <label htmlFor="stream-url" className="block text-sm font-medium mb-2">
                    {t('streamsConfig.streamUrl')} <span className="text-destructive">*</span>
                  </label>
                  <input
                    type="text"
                    id="stream-url"
                    dir="ltr"
                    name="url"
                    className={`w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground ${hideCredentials ? 'cursor-not-allowed opacity-75' : ''}`}
                    placeholder={t('streamsConfig.streamUrlPlaceholder')}
                    value={hideCredentials ? obfuscateUrlCredentials(currentStream.url) : currentStream.url}
                    onChange={onInputChange}
                    required
                    readOnly={hideCredentials}
                    title={hideCredentials ? t('streamsConfig.urlCredentialsHiddenTitle') : ''}
                  />
                  <p className="mt-1 text-xs text-muted-foreground">
                    {hideCredentials ? t('streamsConfig.urlCredentialsHidden') : t('streamsConfig.rtspUrlHelp')}
                  </p>
                </div>

                <div className="md:col-span-2">
                  <label htmlFor="stream-sub-url" className="block text-sm font-medium mb-2">
                    {t('streamsConfig.subStreamUrl')}
                  </label>
                  <input
                    type="text"
                    id="stream-sub-url"
                    dir="ltr"
                    name="subStreamUrl"
                    className={`w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground ${hideCredentials ? 'cursor-not-allowed opacity-75' : ''}`}
                    placeholder={t('streamsConfig.subStreamUrlPlaceholder')}
                    value={hideCredentials ? obfuscateUrlCredentials(currentStream.subStreamUrl || '') : (currentStream.subStreamUrl || '')}
                    onChange={onInputChange}
                    readOnly={hideCredentials}
                  />
                  <p className="mt-1 text-xs text-muted-foreground">
                    {t('streamsConfig.subStreamUrlHelp')}
                  </p>
                </div>

                <div className="md:col-span-2">
                  <label htmlFor="stream-admin-url" className="block text-sm font-medium mb-2">
                    {t('streamsConfig.cameraAdminUrl')}
                  </label>
                  <input
                    type="text"
                    id="stream-admin-url"
                    dir="ltr"
                    name="adminUrl"
                    className={`w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground ${hideCredentials ? 'cursor-not-allowed opacity-75' : ''}`}
                    placeholder="http://192.168.1.100/"
                    value={hideCredentials ? obfuscateUrlCredentials(currentStream.adminUrl || '') : (currentStream.adminUrl || '')}
                    onChange={onInputChange}
                    readOnly={hideCredentials}
                    title={hideCredentials ? t('streamsConfig.urlCredentialsHiddenTitle') : ''}
                  />
                  <p className="mt-1 text-xs text-muted-foreground">
                    {t('streamsConfig.cameraAdminUrlHelpBefore')} <span className="font-mono">http://</span> {t('streamsConfig.cameraAdminUrlHelpOr')} <span className="font-mono">https://</span> {t('streamsConfig.cameraAdminUrlHelpAfter')}
                  </p>
                </div>

                <div>
                  <label className="block text-sm font-medium mb-1" htmlFor="stream-tags">
                    {t('streamsConfig.streamTags')}
                  </label>
                  <input
                    type="text"
                    id="stream-tags"
                    name="tags"
                    className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                    placeholder={t('streamsConfig.streamTagsPlaceholder')}
                    value={currentStream.tags || ''}
                    onChange={onInputChange}
                    maxLength={255}
                  />
                  <p className="mt-1 text-xs text-muted-foreground">
                    {t('streamsConfig.streamTagsHelpBefore')} <span className="font-mono">outdoor,critical</span>. {t('streamsConfig.streamTagsHelpAfter')}
                  </p>
                  {(() => {
                    const tagsArray = (currentStream.tags || '').split(',').map(tag => tag.trim()).filter(Boolean);
                    return tagsArray.length > 0 && (
                      <div className="mt-2 flex flex-wrap gap-1">
                        {tagsArray.map(tag => (
                          <span key={tag} className="inline-flex items-center px-2 py-0.5 rounded text-xs font-medium bg-primary/10 text-primary border border-primary/20">
                            #{tag}
                          </span>
                        ))}
                      </div>
                    );
                  })()}
                </div>

                <div className="flex items-center space-x-6">
                  <label className="flex items-center space-x-2 cursor-pointer">
                    <input
                      type="checkbox"
                      id="stream-enabled"
                      name="enabled"
                      className="h-4 w-4 rounded border-input"
                      style={primaryAccentStyle}
                      checked={currentStream.enabled}
                      onChange={onInputChange}
                    />
                    <span className="text-sm font-medium">{t('streamsConfig.streamActive')}</span>
                  </label>
                  <label className="flex items-center space-x-2 cursor-pointer">
                    <input
                      type="checkbox"
                      id="stream-streaming-enabled"
                      name="streamingEnabled"
                      className="h-4 w-4 rounded border-input"
                      style={primaryAccentStyle}
                      checked={currentStream.streamingEnabled}
                      onChange={onInputChange}
                    />
                    <span className="text-sm font-medium">{t('streamsConfig.liveViewEnabled')}</span>
                  </label>
                </div>

                <div>
                  <label htmlFor="stream-playback-transport" className="block text-sm font-medium mb-2">
                    {t('streamsConfig.playbackTransport')}
                  </label>
                  <select
                    id="stream-playback-transport"
                    name="playbackTransport"
                    className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                    value={currentStream.playbackTransport || 'auto'}
                    onChange={onInputChange}
                  >
                    <option value="auto">{t('playbackTransport.auto')}</option>
                    <option value="webrtc_only" disabled={!transportOfferings.webrtc}>{t('playbackTransport.webrtcOnly')}</option>
                    <option value="mse_only" disabled={!transportOfferings.mse}>{t('playbackTransport.mseOnly')}</option>
                    <option value="hls_only" disabled={!transportOfferings.hls}>{t('playbackTransport.hlsOnly')}</option>
                    <option value="webrtc_then_mse" disabled={!transportOfferings.webrtc || !transportOfferings.mse}>{t('playbackTransport.webrtcThenMse')}</option>
                    <option value="mse_then_hls" disabled={!transportOfferings.mse || !transportOfferings.hls}>{t('playbackTransport.mseThenHls')}</option>
                  </select>
                  <p className="mt-1 text-xs text-muted-foreground">
                    {t('streamsConfig.playbackTransportHelp')}
                  </p>
                  {(() => {
                    const required = ({
                      webrtc_only: ['webrtc'], mse_only: ['mse'], hls_only: ['hls'],
                      webrtc_then_mse: ['webrtc', 'mse'], mse_then_hls: ['mse', 'hls'],
                    } as Partial<Record<string, LiveTransport[]>>)[currentStream.playbackTransport] || [];
                    const unavailable = required.filter((name) => !transportOfferings[name]);
                    return unavailable.length > 0 ? (
                      <p className="mt-1 text-xs text-warning" role="alert">
                        {t('streamsConfig.playbackTransportUnavailable', { transports: unavailable.join(', ').toUpperCase() })}
                      </p>
                    ) : null;
                  })()}
                </div>

                <div className="flex items-center">
                  <label className="flex items-center space-x-2 cursor-pointer">
                    <input
                      type="checkbox"
                      id="stream-is-onvif"
                      name="isOnvif"
                      className="h-4 w-4 rounded border-input"
                      style={primaryAccentStyle}
                      checked={currentStream.isOnvif}
                      onChange={onInputChange}
                    />
                    <span className="text-sm font-medium">{t('streamsConfig.onvifCamera')}</span>
                  </label>
                  <span className="ms-2 text-xs text-muted-foreground">{t('streamsConfig.onvifCameraHelp')}</span>
                </div>

                {/* ONVIF Credentials - shown when ONVIF Camera is enabled */}
                {currentStream.isOnvif && (
                  <div className="col-span-2 p-4 bg-muted/50 rounded-lg border border-border">
                    <h4 className="text-sm font-medium mb-3">{t('streamsConfig.onvifSettings')}</h4>
                    <p className="text-xs text-muted-foreground mb-3">
                      {t('streamsConfig.onvifSettingsHelp')}
                    </p>
                    <div className="grid grid-cols-1 md:grid-cols-4 gap-4">
                      <div>
                        <label htmlFor="stream-onvif-username" className="block text-sm font-medium mb-1">{t('auth.username')}</label>
                        <input
                          type="text"
                          id="stream-onvif-username"
                          name="onvifUsername"
                          className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                          placeholder="admin"
                          value={currentStream.onvifUsername || ''}
                          onChange={onInputChange}
                        />
                      </div>
                      <div>
                        <label htmlFor="stream-onvif-password" className="block text-sm font-medium mb-1">{t('auth.password')}</label>
                        <input
                          type="password"
                          id="stream-onvif-password"
                          name="onvifPassword"
                          className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                          placeholder="••••••••"
                          value={currentStream.onvifPassword || ''}
                          onChange={onInputChange}
                        />
                      </div>
                      <div>
                        <label htmlFor="stream-onvif-profile" className="block text-sm font-medium mb-1">{t('streamsConfig.profileOptional')}</label>
                        <input
                          type="text"
                          id="stream-onvif-profile"
                          name="onvifProfile"
                          className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                          placeholder="Profile_1"
                          value={currentStream.onvifProfile || ''}
                          onChange={onInputChange}
                        />
                      </div>
                      <div>
                        <label htmlFor="stream-onvif-port" className="block text-sm font-medium mb-1">{t('streamsConfig.onvifPort')}</label>
                        <input
                          type="number"
                          id="stream-onvif-port"
                          name="onvifPort"
                          className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                          placeholder="80"
                          min="0"
                          max="65535"
                          value={currentStream.onvifPort || 0}
                          onChange={onInputChange}
                        />
                        <p className="text-xs text-muted-foreground mt-1">{t('streamsConfig.zeroAutoDetect')}</p>
                      </div>
                    </div>
                  </div>
                )}

                <div>
                  <label className="block text-sm font-medium mb-2">{t('streams.resolution')}</label>
                  <span className="block w-full px-3 py-2 border border-input rounded-md bg-muted/30 text-muted-foreground">
                    {currentStream.width > 0 && currentStream.height > 0
                      ? `${currentStream.width}×${currentStream.height}`
                      : t('streamsConfig.autoDetected')}
                  </span>
                  <span className="text-xs text-muted-foreground mt-1 block">{t('streamsConfig.detectedFromSource')}</span>
                </div>

                <div>
                  <label className="block text-sm font-medium mb-2">{t('streams.fps')}</label>
                  <span className="block w-full px-3 py-2 border border-input rounded-md bg-muted/30 text-muted-foreground">
                    {currentStream.fps > 0 ? currentStream.fps : t('streamsConfig.autoDetected')}
                  </span>
                  <span className="text-xs text-muted-foreground mt-1 block">{t('streamsConfig.detectedFromSource')}</span>
                </div>

                <div>
                  <label htmlFor="stream-codec" className="block text-sm font-medium mb-2">{t('streams.codec')}</label>
                  <select
                    id="stream-codec"
                    name="codec"
                    className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                    value={(currentStream.codec || '').toLowerCase()}
                    onChange={onInputChange}
                  >
                    <option value="">{t('streamsConfig.codecAutoDetect')}</option>
                    <option value="h264">H.264 (AVC)</option>
                    <option value="hevc">H.265 (HEVC)</option>
                  </select>
                  <span className="text-xs text-muted-foreground mt-1 block">{t('streamsConfig.codecHelp')}</span>
                </div>

                <div>
                  <label htmlFor="stream-protocol" className="block text-sm font-medium mb-2">{t('streamsConfig.protocol')}</label>
                  <select
                    id="stream-protocol"
                    name="protocol"
                    className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                    value={currentStream.protocol}
                    onChange={onInputChange}
                  >
                    <option value="0">TCP</option>
                    <option value="1">UDP</option>
                  </select>
                </div>
              </div>
            </AccordionSection>

            {/* Recording Settings Section */}
            <AccordionSection
              title={t('streamsConfig.recordingSettings')}
              isExpanded={expandedSections.recording}
              onToggle={() => onToggleSection('recording')}
            >
              <div className="space-y-4">
                {/* Recording Mode Selection */}
                <div className="space-y-3">
                  <h5 className="text-sm font-semibold">{t('streamsConfig.recordingMode')}</h5>
                  <div className="space-y-2">
                    {/* Continuous Recording block (with optional schedule sub-option) */}
                    <div className={`rounded-lg border transition-colors ${currentStream.record ? 'border-primary/40 bg-primary/5' : 'border-border'}`}>
                      <label className="flex items-start space-x-3 cursor-pointer p-3 hover:bg-muted/30 transition-colors rounded-lg">
                        <input
                          type="checkbox"
                          id="stream-record"
                          name="record"
                          className="h-4 w-4 mt-0.5 rounded border-input"
                          style={primaryAccentStyle}
                          checked={currentStream.record}
                          onChange={onInputChange}
                        />
                        <div>
                          <span className="text-sm font-medium">{t('streamsConfig.enableContinuousRecording')}</span>
                          <p className="text-xs text-muted-foreground mt-1">
                            {currentStream.record && currentStream.recordOnSchedule
                              ? t('streamsConfig.recordingScheduleOnly')
                              : t('streamsConfig.recordAllVideoContinuously')}
                          </p>
                        </div>
                      </label>

                      {/* On a Schedule sub-option — visible when continuous recording is enabled */}
                      {currentStream.record && (
                        <div className="px-3 pb-3 ms-7 space-y-2">
                          <label className="flex items-center gap-2 cursor-pointer px-2 py-1.5 rounded-md hover:bg-primary/10 transition-colors group w-fit border border-transparent hover:border-primary/20">
                            <input
                              type="checkbox"
                              id="stream-record-on-schedule"
                              name="recordOnSchedule"
                              className="h-3.5 w-3.5 rounded border-input"
                              style={primaryAccentStyle}
                              checked={currentStream.recordOnSchedule || false}
                              onChange={onInputChange}
                            />
                            <span className="text-xs font-semibold group-hover:text-primary transition-colors">
                              📅 {t('streamsConfig.onASchedule')}
                            </span>
                            <span className="text-xs text-muted-foreground">— {t('streamsConfig.restrictRecordingToSchedule')}</span>
                          </label>

                          {currentStream.recordOnSchedule && (
                            <div className="rounded-xl border border-primary/25 bg-background p-3 shadow-sm">
                              <p className="text-xs text-muted-foreground mb-3 flex items-center gap-1.5">
                                <span className="text-primary">●</span>
                                {t('streamsConfig.scheduleGridHelp')}
                              </p>
                              <RecordingScheduleGrid
                                schedule={currentStream.recordingSchedule && currentStream.recordingSchedule.length === HOURS_PER_WEEK
                                  ? currentStream.recordingSchedule
                                  : Array(HOURS_PER_WEEK).fill(true)}
                                onChange={(s) => onInputChange({ target: { name: 'recordingSchedule', value: s } })}
                              />
                            </div>
                          )}
                        </div>
                      )}
                    </div>
                    <label className="flex items-start space-x-3 cursor-pointer p-3 rounded-lg border border-border hover:bg-muted/50 transition-colors">
                      <input
                        type="checkbox"
                        id="stream-detection-enabled"
                        name="detectionEnabled"
                        className="h-4 w-4 mt-0.5 rounded border-input"
                        style={primaryAccentStyle}
                        checked={currentStream.detectionEnabled}
                        onChange={onInputChange}
                      />
                      <div>
                        <span className="text-sm font-medium">{t('streamsConfig.enableDetectionRecording')}</span>
                        <p className="text-xs text-muted-foreground mt-1">
                          {t('streamsConfig.enableDetectionRecordingHelp')}
                        </p>
                      </div>
                    </label>
                    {currentStream.detectionEnabled && (
                      <div className="px-3 pb-3 ms-7 space-y-2">
                        <label className="flex items-center gap-2 cursor-pointer px-2 py-1.5 rounded-md hover:bg-primary/10 transition-colors group w-fit">
                          <input
                            type="checkbox"
                            id="stream-detection-record-on-schedule"
                            name="detectionRecordOnSchedule"
                            className="h-3.5 w-3.5 rounded border-input"
                            style={primaryAccentStyle}
                            checked={currentStream.detectionRecordOnSchedule || false}
                            onChange={onInputChange}
                          />
                          <span className="text-xs font-semibold">
                            📅 {t('streamsConfig.onASchedule')}
                          </span>
                          <span className="text-xs text-muted-foreground">
                            {t('streamsConfig.detectionScheduleHelpShort')}
                          </span>
                        </label>
                        {currentStream.detectionRecordOnSchedule && (
                          <div className="rounded-xl border border-primary/25 bg-background p-3 shadow-sm">
                            <p className="text-xs text-muted-foreground mb-3">
                              {t('streamsConfig.detectionScheduleHelp')}
                            </p>
                            <RecordingScheduleGrid
                              schedule={currentStream.detectionRecordingSchedule?.length === HOURS_PER_WEEK
                                ? currentStream.detectionRecordingSchedule
                                : Array(HOURS_PER_WEEK).fill(true)}
                              onChange={(schedule) => onInputChange({
                                target: { name: 'detectionRecordingSchedule', value: schedule }
                              })}
                            />
                          </div>
                        )}
                      </div>
                    )}
                  </div>

                  {/* Show info box based on recording mode selection */}
                  {currentStream.record && currentStream.detectionEnabled && (
                    <div className="p-3 rounded-md bg-muted border border-border">
                      <p className="text-sm text-muted-foreground">
                        <strong className="text-foreground">{t('streamsConfig.bothModesEnabled')}</strong> {t('streamsConfig.bothModesEnabledHelp')}
                      </p>
                    </div>
                  )}
                  {!currentStream.record && currentStream.detectionEnabled && (
                    <div className="p-3 rounded-md bg-muted border border-border">
                      <p className="text-sm text-muted-foreground">
                        <strong className="text-foreground">{t('streamsConfig.detectionOnlyMode')}</strong> {t('streamsConfig.detectionOnlyModeHelp')}
                      </p>
                    </div>
                  )}
                  {!currentStream.record && !currentStream.detectionEnabled && (
                    <div className="p-3 bg-muted border border-border rounded-md">
                      <p className="text-sm text-muted-foreground">
                        {t('streamsConfig.noRecordingModeSelected')}
                      </p>
                    </div>
                  )}
                </div>

                {/* Audio Settings */}
                <div className="border-t border-border pt-4">
                  <h5 className="text-sm font-semibold mb-3">{t('streamsConfig.audioSettings')}</h5>
                  {audioDisabled ? (
                    <div className="p-3 rounded-md bg-muted border border-border">
                      <p className="text-sm font-medium">{t('streamsConfig.audioDisabledByPolicy')}</p>
                      <p className="text-sm text-muted-foreground mt-1">
                        {t('streamsConfig.audioDisabledByPolicyHelp')}
                      </p>
                    </div>
                  ) : (
                    <>
                  <div className="flex items-center space-x-4">
                    <label className="flex items-center space-x-2 cursor-pointer">
                      <input
                        type="checkbox"
                        id="stream-record-audio"
                        name="recordAudio"
                        className="h-4 w-4 rounded border-input"
                        style={primaryAccentStyle}
                        checked={currentStream.recordAudio}
                        onChange={onInputChange}
                      />
                      <span className="text-sm font-medium">{t('streamsConfig.recordAudio')}</span>
                    </label>
                    <label className="flex items-center space-x-2 cursor-pointer">
                      <input
                        type="checkbox"
                        id="stream-backchannel-enabled"
                        name="backchannelEnabled"
                        className="h-4 w-4 rounded border-input"
                        style={primaryAccentStyle}
                        checked={currentStream.backchannelEnabled}
                        onChange={onInputChange}
                      />
                      <span className="text-sm font-medium">{t('streamsConfig.twoWayAudio')}</span>
                    </label>
                  </div>
                  <label
                    className={`touch-target mt-3 flex items-center space-x-2 ${currentStream.recordAudio ? 'cursor-pointer' : 'cursor-not-allowed opacity-60'}`}
                  >
                    <input
                      type="checkbox"
                      id="stream-audio-voice-enhancement"
                      name="audioVoiceEnhancement"
                      className="h-4 w-4 rounded border-input"
                      style={primaryAccentStyle}
                      checked={!!currentStream.audioVoiceEnhancement}
                      disabled={!currentStream.recordAudio}
                      onChange={onInputChange}
                    />
                    <span className="text-sm font-medium">{t('streamsConfig.audioVoiceEnhancement')}</span>
                  </label>
                  <p className="text-sm text-muted-foreground mt-2">
                    {t('streamsConfig.audioSettingsHelp')}
                  </p>
                    </>
                  )}
                </div>

                {/* AI Detection Settings - nested under recording */}
                {currentStream.detectionEnabled && (
                  <div className="border-t border-border pt-4">
                    <h5 className="text-sm font-semibold mb-3">{t('streamsConfig.aiDetectionSettings')}</h5>
                    <div className="space-y-4">
                      <div>
                        <label htmlFor="stream-detection-model" className="block text-sm font-medium mb-2">
                          {t('streamsConfig.detectionModel')}
                        </label>
                        <div className="flex space-x-2">
                          <select
                            id="stream-detection-model"
                            name="detectionModel"
                            className="flex-1 px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                            value={getDetectionModelSelectValue(currentStream.detectionModel)}
                            onChange={onInputChange}
                          >
                            <option value="">{t('streamsConfig.selectModel')}</option>
                            <option value="api-detection">
                              {t('streamsConfig.customApiModel')}
                            </option>
                            {/* The server also lists api-detection; it is the
                               option above, so skip it rather than show it twice. */}
                            {detectionModels.filter(model => model.id !== 'api-detection').map(model => (
                              /* Models this build cannot run are listed but not
                                 selectable, with the reason inline — silently
                                 omitting them made an installed model look
                                 missing. */
                              <option
                                key={model.id}
                                value={model.id}
                                disabled={model.supported === false}
                                title={model.unsupported_reason || undefined}
                              >
                                {model.name}
                                {model.supported === false ? ` — ${t('streamsConfig.modelNotSupportedByBuild')}` : ''}
                              </option>
                            ))}
                          </select>
                          <button
                            type="button"
                            onClick={onRefreshModels}
                            className="p-2 rounded-md bg-secondary hover:bg-secondary/80 text-secondary-foreground"
                            title={t('streamsConfig.refreshModels')}
                            aria-label={t('streamsConfig.refreshModels')}
                          >
                            <svg className="w-5 h-5" fill="currentColor" viewBox="0 0 20 20">
                              <path fillRule="evenodd" d="M4 2a1 1 0 011 1v2.101a7.002 7.002 0 0111.601 2.566 1 1 0 11-1.885.666A5.002 5.002 0 005.999 7H9a1 1 0 010 2H4a1 1 0 01-1-1V3a1 1 0 011-1zm.008 9.057a1 1 0 011.276.61A5.002 5.002 0 0014.001 13H11a1 1 0 110-2h5a1 1 0 011 1v5a1 1 0 11-2 0v-2.101a7.002 7.002 0 01-11.601-2.566 1 1 0 01.61-1.276z" clipRule="evenodd" />
                            </svg>
                          </button>
                        </div>

                        {!currentStream.detectionModel && (
                          <p className="mt-2 text-sm text-muted-foreground">
                            {t('streamsConfig.noDetectionModelHelp')}
                          </p>
                        )}

                        {/* Show info box and custom endpoint option for API detection */}
                        {(currentStream.detectionModel === 'api-detection' ||
                          isCustomApiUrl(currentStream.detectionModel)) && (
                          <div className="mt-3 space-y-3">
                            {/* Show info box only when using default endpoint */}
                            {currentStream.detectionModel === 'api-detection' && (
                              <div className="p-3 rounded-md bg-muted border border-border">
                                <p className="text-sm mb-2 text-muted-foreground">
                                  <strong className="text-foreground">ℹ️ {t('streamsConfig.usingDefaultApiEndpoint')}</strong>
                                </p>
                                <p className="text-xs mt-2 text-muted-foreground">
                                  {t('streamsConfig.configuredInLightnvrIni')} <code className="px-1 rounded bg-background">[api_detection]</code>
                                </p>
                                <p className="text-xs mt-2 text-muted-foreground">
                                  ⚠️ {t('streamsConfig.ensureLightObjectDetectRunning')}
                                </p>
                              </div>
                            )}

                            {/* Show custom endpoint input when using custom URL */}
                            {isCustomApiUrl(currentStream.detectionModel) && (
                              <div className="space-y-2">
                                <div className="flex items-center justify-between">
                                  <label htmlFor="stream-custom-api-url" className="block text-sm font-medium">
                                    {t('streamsConfig.customApiEndpointUrl')}
                                  </label>
                                  <button
                                    type="button"
                                    onClick={() => {
                                      // Switch back to default API detection
                                      const event = {
                                        target: {
                                          name: 'detectionModel',
                                          value: 'api-detection'
                                        }
                                      };
                                      onInputChange(event);
                                    }}
                                    className="text-xs text-muted-foreground hover:text-foreground transition-colors"
                                  >
                                    {t('streamsConfig.useDefaultEndpoint')}
                                  </button>
                                </div>
                                <input
                                  type="text"
                                  id="stream-custom-api-url"
                                  name="detectionModel"
                                  className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground font-mono text-sm"
                                  placeholder={t('streamsConfig.customApiEndpointPlaceholder')}
                                  value={currentStream.detectionModel}
                                  onChange={onInputChange}
                                />
                                <p className="text-xs text-muted-foreground">
                                  {t('streamsConfig.customApiEndpointHelp')}
                                </p>
                              </div>
                            )}

                            {/* Override button - show only when using default endpoint */}
                            {currentStream.detectionModel === 'api-detection' && (
                              <button
                                type="button"
                                onClick={() => {
                                  // Switch to custom API mode by setting a placeholder URL
                                  const event = {
                                    target: {
                                      name: 'detectionModel',
                                      value: 'http://'
                                    }
                                  };
                                  onInputChange(event);
                                }}
                                className="w-full px-3 py-2 bg-secondary hover:bg-secondary/80 text-secondary-foreground rounded-md text-sm font-medium transition-colors"
                              >
                                {t('streamsConfig.overrideWithCustomEndpoint')}
                              </button>
                            )}
                          </div>
                        )}
                      </div>

                      <div>
                        <label htmlFor="stream-detection-url" className="block text-sm font-medium mb-2">
                          {t('streamsConfig.detectionUrl')}
                        </label>
                        <input
                          type="text"
                          id="stream-detection-url"
                          dir="ltr"
                          name="detectionUrl"
                          className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground font-mono text-sm"
                          placeholder={t('streamsConfig.detectionUrlPlaceholder')}
                          value={currentStream.detectionUrl || ''}
                          onChange={onInputChange}
                        />
                        <p className="mt-1 text-xs text-muted-foreground">
                          {t('streamsConfig.detectionUrlHelp')}
                        </p>
                      </div>

                      <div>
                        <label htmlFor="stream-detection-threshold" className="block text-sm font-medium mb-2">
                          {t('streamsConfig.detectionThreshold')}: <span className="text-primary font-semibold">{currentStream.detectionThreshold}%</span>
                        </label>
                        <input
                          type="range"
                          id="stream-detection-threshold"
                          name="detectionThreshold"
                          className="w-full h-2 bg-muted rounded-lg appearance-none cursor-pointer"
                          min="0"
                          max="100"
                          step="1"
                          value={currentStream.detectionThreshold}
                          onInput={onThresholdChange}
                        />
                        <p className="mt-1 text-xs text-muted-foreground">
                          {t('streamsConfig.detectionThresholdHelp')}
                        </p>
                        {currentStream.detectionModel === 'motion' && (
                          <p className="mt-1 text-xs text-muted-foreground">
                            {t('streamsConfig.motionThresholdHelp')}
                          </p>
                        )}
                      </div>

                      <div className="grid grid-cols-1 md:grid-cols-3 gap-4">
                        <div>
                          <label htmlFor="stream-detection-interval" className="block text-sm font-medium mb-2">
                            {t('streamsConfig.detectionIntervalFrames')}
                          </label>
                          <input
                            type="number"
                            id="stream-detection-interval"
                            name="detectionInterval"
                            className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                            min="1"
                            max="100"
                            value={currentStream.detectionInterval}
                            onChange={onInputChange}
                          />
                          <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.detectionIntervalHelp')}</p>
                        </div>

                        <div>
                          <label htmlFor="stream-pre-buffer" className="block text-sm font-medium mb-2">
                            {t('streamsConfig.preDetectionBufferSec')}
                          </label>
                          <input
                            type="number"
                            id="stream-pre-buffer"
                            name="preBuffer"
                            className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                            min="0"
                            max="60"
                            value={currentStream.preBuffer}
                            onChange={onInputChange}
                          />
                          <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.preDetectionBufferHelp')}</p>
                        </div>

                        <div>
                          <label htmlFor="stream-post-buffer" className="block text-sm font-medium mb-2">
                            {t('streamsConfig.postDetectionBufferSec')}
                          </label>
                          <input
                            type="number"
                            id="stream-post-buffer"
                            name="postBuffer"
                            className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                            min="0"
                            max="300"
                            value={currentStream.postBuffer}
                            onChange={onInputChange}
                          />
                          <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.postDetectionBufferHelp')}</p>
                        </div>
                      </div>

                      {/* Detection Object Filter */}
                      <div>
                        <label htmlFor="stream-detection-object-filter" className="block text-sm font-medium mb-2">
                          {t('streamsConfig.objectFilterMode')}
                        </label>
                        <select
                          id="stream-detection-object-filter"
                          name="detectionObjectFilter"
                          className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                          value={currentStream.detectionObjectFilter || 'none'}
                          onChange={onInputChange}
                        >
                          <option value="none">{t('streamsConfig.objectFilterNone')}</option>
                          <option value="include">{t('streamsConfig.objectFilterInclude')}</option>
                          <option value="exclude">{t('streamsConfig.objectFilterExclude')}</option>
                        </select>
                        <p className="mt-1 text-xs text-muted-foreground">
                          {t('streamsConfig.objectFilterModeHelp')}
                        </p>
                      </div>

                      {blocksMotion(currentStream.detectionModel, currentStream.detectionObjectFilter, currentStream.detectionObjectFilterList) && (
                        <div role="alert" className="rounded border border-[hsl(var(--warning))] p-3 text-sm">
                          <p>{t('streamsConfig.motionFilterBlocked')}</p>
                          <button
                            type="button"
                            className="mt-2 underline"
                            onClick={() => onInputChange({ target: { name: 'detectionObjectFilter', value: 'none' } })}
                          >
                            {t('streamsConfig.disableObjectFilter')}
                          </button>
                        </div>
                      )}

                      {currentStream.detectionObjectFilter && currentStream.detectionObjectFilter !== 'none' && (
                        <div>
                          <label htmlFor="stream-detection-object-filter-list" className="block text-sm font-medium mb-2">
                            {currentStream.detectionObjectFilter === 'include' ? t('streamsConfig.includeObjects') : t('streamsConfig.excludeObjects')}
                          </label>
                          <input
                            type="text"
                            id="stream-detection-object-filter-list"
                            name="detectionObjectFilterList"
                            className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                            placeholder={t('streamsConfig.objectFilterListPlaceholder')}
                            value={currentStream.detectionObjectFilterList || ''}
                            onChange={onInputChange}
                          />
                          <p className="mt-1 text-xs text-muted-foreground">
                            {currentStream.detectionObjectFilter === 'include'
                              ? t('streamsConfig.includeObjectsHelp')
                              : t('streamsConfig.excludeObjectsHelp')}
                          </p>
                        </div>
                      )}
                    </div>
                  </div>
                )}

                {/* Retention Policy Settings */}
                <div className="border-t border-border pt-4">
                  <h5 className="text-sm font-semibold mb-3">{t('streamsConfig.retentionPolicy')}</h5>
                  <div className="grid grid-cols-1 md:grid-cols-3 gap-4">
                    <div>
                      <label htmlFor="retention-days" className="block text-sm font-medium mb-2">
                        {t('streamsConfig.retentionDays')}
                      </label>
                      <input
                        type="number"
                        id="retention-days"
                        name="retentionDays"
                        className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                        min="-1"
                        max="365"
                        value={currentStream.retentionDays ?? -1}
                        onChange={onInputChange}
                      />
                      <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.retentionDaysHelp')}</p>
                      <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.inheritGlobalSetting')}</p>
                    </div>
                    <div>
                      <label htmlFor="detection-retention-days" className="block text-sm font-medium mb-2">
                        {t('streamsConfig.detectionRetentionDays')}
                      </label>
                      <input
                        type="number"
                        id="detection-retention-days"
                        name="detectionRetentionDays"
                        className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                        min="-1"
                        max="365"
                        value={currentStream.detectionRetentionDays ?? -1}
                        onChange={onInputChange}
                      />
                      <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.detectionRetentionDaysHelp')}</p>
                      <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.inheritGlobalSetting')}</p>
                    </div>
                    <div>
                      <label htmlFor="max-storage-mb" className="block text-sm font-medium mb-2">
                        {t('streamsConfig.maxStorageMb')}
                      </label>
                      <input
                        type="number"
                        id="max-storage-mb"
                        name="maxStorageMb"
                        className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                        min="0"
                        step="100"
                        value={currentStream.maxStorageMb || 0}
                        onChange={onInputChange}
                      />
                      <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.maxStorageMbHelp')}</p>
                    </div>
                    <div>
                      <label htmlFor="tier-critical-multiplier" className="block text-sm font-medium mb-2">
                        {t('streamsConfig.tierCriticalMultiplier')}
                      </label>
                      <input
                        type="number"
                        id="tier-critical-multiplier"
                        name="tierCriticalMultiplier"
                        className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                        min="0"
                        step="0.25"
                        value={currentStream.tierCriticalMultiplier ?? 3.0}
                        onChange={onInputChange}
                      />
                    </div>
                    <div>
                      <label htmlFor="tier-important-multiplier" className="block text-sm font-medium mb-2">
                        {t('streamsConfig.tierImportantMultiplier')}
                      </label>
                      <input
                        type="number"
                        id="tier-important-multiplier"
                        name="tierImportantMultiplier"
                        className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                        min="0"
                        step="0.25"
                        value={currentStream.tierImportantMultiplier ?? 2.0}
                        onChange={onInputChange}
                      />
                    </div>
                    <div>
                      <label htmlFor="tier-ephemeral-multiplier" className="block text-sm font-medium mb-2">
                        {t('streamsConfig.tierEphemeralMultiplier')}
                      </label>
                      <input
                        type="number"
                        id="tier-ephemeral-multiplier"
                        name="tierEphemeralMultiplier"
                        className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                        min="0"
                        step="0.25"
                        value={currentStream.tierEphemeralMultiplier ?? 0.25}
                        onChange={onInputChange}
                      />
                    </div>
                    <div>
                      <label htmlFor="storage-priority" className="block text-sm font-medium mb-2">
                        {t('streamsConfig.storagePriority')}
                      </label>
                      <input
                        type="number"
                        id="storage-priority"
                        name="storagePriority"
                        className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                        min="1"
                        max="10"
                        value={currentStream.storagePriority ?? 5}
                        onChange={onInputChange}
                      />
                      <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.tierMultipliersHelp')}</p>
                    </div>
                  </div>
                </div>
              </div>
            </AccordionSection>

            {/* Detection Zones Section — hidden when cloning (stream doesn't exist yet, so zones can't be saved) */}
            {currentStream.detectionEnabled && !isCloning && (
              <AccordionSection
                title={t('streamsConfig.detectionZones')}
                isExpanded={expandedSections.zones}
                onToggle={() => onToggleSection('zones')}
                badge={t('streamsConfig.optional')}
              >
                <div className="space-y-4">
                  <p className="text-sm text-muted-foreground">
                    {t('streamsConfig.detectionZonesHelp')}
                  </p>

                  <div className="flex items-center justify-between p-4 bg-muted rounded-lg">
                    <div>
                      <p className="font-medium">
                        {detectionZones.length === 0 ? t('streamsConfig.noZonesConfigured') : t('streamsConfig.zonesConfigured', { count: detectionZones.length })}
                      </p>
                      {detectionZones.length > 0 && (
                        <p className="text-sm text-muted-foreground mt-1">
                          {t('streamsConfig.enabledZonesCount', { count: detectionZones.filter(z => z.enabled).length })}
                        </p>
                      )}
                    </div>
                    <button
                      type="button"
                      onClick={() => setShowZoneEditor(true)}
                      className="btn-primary"
                    >
                      {detectionZones.length === 0 ? t('streamsConfig.configureZones') : t('streamsConfig.editZones')}
                    </button>
                  </div>

                  {detectionZones.length > 0 && (
                    <div className="space-y-2">
                      <p className="text-sm font-medium">{t('streamsConfig.configuredZones')}:</p>
                      {detectionZones.map((zone) => (
                        <div
                          key={zone.id}
                          className="flex items-center justify-between p-3 bg-background border border-border rounded"
                        >
                          <div className="flex items-center space-x-3">
                            <div
                              className="w-4 h-4 rounded"
                              style={{ backgroundColor: zone.color || 'hsl(var(--primary))' }}
                            />
                            <span className="font-medium">{zone.name}</span>
                            <span className="text-sm text-muted-foreground">
                              {t('streamsConfig.zonePoints', { count: zone.polygon.length })}
                            </span>
                          </div>
                          <span className={`text-sm px-2 py-1 rounded ${zone.enabled ? 'bg-[hsl(var(--success-muted))] text-[hsl(var(--success-muted-foreground))]' : 'bg-muted text-muted-foreground'}`}>
                            {zone.enabled ? t('common.enabled') : t('common.disabled')}
                          </span>
                        </div>
                      ))}
                    </div>
                  )}

                  <div className="rounded-lg p-4 bg-[hsl(var(--info-muted))] border border-[hsl(var(--info)_/_0.3)]">
                    <div className="flex">
                      <svg className="w-5 h-5 me-2 flex-shrink-0 text-[hsl(var(--info))]" fill="currentColor" viewBox="0 0 20 20">
                        <path fillRule="evenodd" d="M18 10a8 8 0 11-16 0 8 8 0 0116 0zm-7-4a1 1 0 11-2 0 1 1 0 012 0zM9 9a1 1 0 000 2v3a1 1 0 001 1h1a1 1 0 100-2v-3a1 1 0 00-1-1H9z" clipRule="evenodd" />
                      </svg>
                      <div className="text-sm text-[hsl(var(--info-muted-foreground))]">
                        <p className="font-medium mb-1">{t('streamsConfig.zoneDetectionTips')}:</p>
                        <ul className="list-disc list-inside space-y-1 text-xs">
                          <li>{t('streamsConfig.zoneTipConfigure')}</li>
                          <li>{t('streamsConfig.zoneTipDrawPolygons')}</li>
                          <li>{t('streamsConfig.zoneTipIgnoreAreas')}</li>
                          <li>{t('streamsConfig.zoneTipMultipleZones')}</li>
                        </ul>
                      </div>
                    </div>
                  </div>
                </div>
              </AccordionSection>
            )}

            {/* Exclusion Zones Section — suppression overlays; same visibility rules as detection zones */}
            {currentStream.detectionEnabled && !isCloning && (
              <AccordionSection
                title={t('exclusionZones.title')}
                isExpanded={!!expandedSections.exclusionZones}
                onToggle={() => onToggleSection('exclusionZones')}
                badge={t('exclusionZones.badge')}
              >
                <div className="space-y-4">
                  <p className="text-sm text-muted-foreground">
                    {t('exclusionZones.help')}
                  </p>
                  <p className="text-xs text-muted-foreground">
                    {t('exclusionZones.anchorNote')}
                  </p>

                  <div className="flex items-center justify-between p-4 bg-muted rounded-lg">
                    <div>
                      <p className="font-medium">
                        {t('exclusionZones.subtitleShort')}
                      </p>
                    </div>
                    <button
                      type="button"
                      onClick={() => setShowExclusionZoneEditor(true)}
                      className="btn-primary"
                    >
                      {t('exclusionZones.configure')}
                    </button>
                  </div>
                </div>
              </AccordionSection>
            )}

            {/* INT_01: per-camera observation evidence for integrations (off by default). */}
            <AccordionSection
              title={t('streamsConfig.observationEvidence')}
              isExpanded={expandedSections.observation}
              onToggle={() => onToggleSection('observation')}
            >
              <div className="space-y-4">
                <p className="text-xs text-muted-foreground">{t('streamsConfig.observationEvidenceHelp')}</p>
                <div className="rounded-md border border-border bg-muted/30 p-3 text-xs text-muted-foreground">
                  {t('streamsConfig.observationEvidenceDetectorRequired')}
                </div>
                <label className="touch-target flex items-center gap-3 cursor-pointer">
                  <input
                    type="checkbox"
                    id="observation-evidence-enabled"
                    name="observationEvidenceEnabled"
                    className="h-4 w-4 text-primary focus:ring-primary border-input rounded"
                    checked={!!currentStream.observationEvidenceEnabled}
                    onChange={onInputChange}
                  />
                  <span className="text-sm font-medium">{t('streamsConfig.observationEvidenceEnable')}</span>
                </label>
                <div>
                  <label htmlFor="observation-labels" className="block text-sm font-medium mb-2">
                    {t('streamsConfig.observationLabels')}
                  </label>
                  <input
                    type="text"
                    id="observation-labels"
                    name="observationLabels"
                    className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                    maxLength={511}
                    value={currentStream.observationLabels ?? ''}
                    onChange={onInputChange}
                  />
                  <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.observationLabelsHelp')}</p>
                </div>
                <div className="grid grid-cols-1 md:grid-cols-2 gap-4">
                  <div>
                    <label htmlFor="observation-max-age-days" className="block text-sm font-medium mb-2">
                      {t('streamsConfig.observationMaxAgeDays')}
                    </label>
                    <input
                      type="number"
                      id="observation-max-age-days"
                      name="observationMaxAgeDays"
                      className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                      min="1"
                      max="90"
                      step="1"
                      value={currentStream.observationMaxAgeDays ?? 7}
                      onChange={onInputChange}
                    />
                  </div>
                  <div>
                    <label htmlFor="observation-max-mib" className="block text-sm font-medium mb-2">
                      {t('streamsConfig.observationMaxSizeMib')}
                    </label>
                    <input
                      type="number"
                      id="observation-max-mib"
                      name="observationMaxMib"
                      className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                      min="64"
                      max="1048576"
                      step="1"
                      value={currentStream.observationMaxMib ?? 2048}
                      onChange={onInputChange}
                    />
                  </div>
                </div>
                <p className="text-xs text-muted-foreground">{t('streamsConfig.observationBudgetHelp')}</p>
              </div>
            </AccordionSection>

            {/* T-G4D: per-camera sight health (covered/defocused/moved/frozen). Off by default. */}
            <AccordionSection
              title={t('streamsConfig.sightHealth')}
              isExpanded={expandedSections.sightHealth}
              onToggle={() => onToggleSection('sightHealth')}
            >
              <div className="space-y-4">
                <p className="text-xs text-muted-foreground">{t('streamsConfig.sightHealthHelp')}</p>
                <label className="touch-target flex items-center gap-3 cursor-pointer">
                  <input
                    type="checkbox"
                    id="sight-health-enabled"
                    name="sightHealthEnabled"
                    className="h-4 w-4 text-primary focus:ring-primary border-input rounded"
                    checked={!!currentStream.sightHealthEnabled}
                    onChange={onInputChange}
                  />
                  <span className="text-sm font-medium">{t('streamsConfig.sightHealthEnable')}</span>
                </label>
                <details className="rounded-md border border-border">
                  <summary className="cursor-pointer select-none px-3 py-2 text-sm font-medium text-muted-foreground">
                    {t('streamsConfig.sightHealthAdvanced')}
                  </summary>
                  <div className="space-y-4 px-3 pb-3 pt-1">
                    <p className="text-xs text-muted-foreground">{t('streamsConfig.sightHealthAdvancedHelp')}</p>
                    <div className="grid grid-cols-1 md:grid-cols-2 gap-4">
                      <div>
                        <label htmlFor="sight-health-variance-min" className="block text-sm font-medium mb-2">{t('streamsConfig.sightHealthVarianceMin')}</label>
                        <input type="number" id="sight-health-variance-min" name="sightHealthVarianceMin" min="0" step="0.1" className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground" value={currentStream.sightHealthVarianceMin} onChange={onInputChange} />
                      </div>
                      <div>
                        <label htmlFor="sight-health-mad-covered-max" className="block text-sm font-medium mb-2">{t('streamsConfig.sightHealthMadCoveredMax')}</label>
                        <input type="number" id="sight-health-mad-covered-max" name="sightHealthMadCoveredMax" min="0" step="0.1" className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground" value={currentStream.sightHealthMadCoveredMax} onChange={onInputChange} />
                      </div>
                      <div>
                        <label htmlFor="sight-health-moved-mad-min" className="block text-sm font-medium mb-2">{t('streamsConfig.sightHealthMovedMadMin')}</label>
                        <input type="number" id="sight-health-moved-mad-min" name="sightHealthMovedMadMin" min="0" step="0.1" className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground" value={currentStream.sightHealthMovedMadMin} onChange={onInputChange} />
                      </div>
                      <div>
                        <label htmlFor="sight-health-moved-pixel-fraction" className="block text-sm font-medium mb-2">{t('streamsConfig.sightHealthMovedPixelFraction')}</label>
                        <input type="number" id="sight-health-moved-pixel-fraction" name="sightHealthMovedPixelFraction" min="0" step="0.01" className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground" value={currentStream.sightHealthMovedPixelFraction} onChange={onInputChange} />
                      </div>
                      <div>
                        <label htmlFor="sight-health-moved-pixel-delta" className="block text-sm font-medium mb-2">{t('streamsConfig.sightHealthMovedPixelDelta')}</label>
                        <input type="number" id="sight-health-moved-pixel-delta" name="sightHealthMovedPixelDelta" min="0" step="0.5" className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground" value={currentStream.sightHealthMovedPixelDelta} onChange={onInputChange} />
                      </div>
                      <div>
                        <label htmlFor="sight-health-laplacian-ratio" className="block text-sm font-medium mb-2">{t('streamsConfig.sightHealthLaplacianRatio')}</label>
                        <input type="number" id="sight-health-laplacian-ratio" name="sightHealthLaplacianRatio" min="0" step="0.01" className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground" value={currentStream.sightHealthLaplacianRatio} onChange={onInputChange} />
                      </div>
                      <div>
                        <label htmlFor="sight-health-laplacian-floor" className="block text-sm font-medium mb-2">{t('streamsConfig.sightHealthLaplacianFloor')}</label>
                        <input type="number" id="sight-health-laplacian-floor" name="sightHealthLaplacianFloor" min="0" step="0.5" className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground" value={currentStream.sightHealthLaplacianFloor} onChange={onInputChange} />
                      </div>
                    </div>
                  </div>
                </details>
              </div>
            </AccordionSection>

            {/* Browser-side fisheye ePTZ (independent of mechanical ONVIF PTZ). */}
            <AccordionSection
              title={t('streamsConfig.eptzTitle')}
              isExpanded={expandedSections.eptz}
              onToggle={() => onToggleSection('eptz')}
              badge="WebGL2"
            >
              <div className="space-y-4">
                <label className="touch-target flex items-center gap-3 cursor-pointer">
                  <input
                    type="checkbox"
                    id="eptz-enabled"
                    name="eptzEnabled"
                    className="h-4 w-4 text-primary focus:ring-primary border-input rounded"
                    checked={!!currentStream.eptzEnabled}
                    onChange={onInputChange}
                  />
                  <span className="text-sm font-medium">{t('streamsConfig.eptzEnable')}</span>
                </label>
                <p className="text-xs text-muted-foreground">{t('streamsConfig.eptzHelp')}</p>

                {currentStream.eptzEnabled && (
                  <>
                    <div className="rounded-md border border-border bg-muted/30 p-3 text-xs text-muted-foreground">
                      {t('streamsConfig.eptzModelHelp')}
                    </div>
                    <div className="grid grid-cols-1 md:grid-cols-3 gap-4">
                      <div>
                        <label htmlFor="eptz-center-x" className="block text-sm font-medium mb-2">{t('streamsConfig.eptzCenterX')}</label>
                        <input type="number" id="eptz-center-x" name="eptzCenterX" min="0" max="1" step="0.001"
                          className="w-full px-3 py-2 border border-input rounded-md bg-background text-foreground"
                          value={currentStream.eptzCenterX} onChange={onInputChange} />
                      </div>
                      <div>
                        <label htmlFor="eptz-center-y" className="block text-sm font-medium mb-2">{t('streamsConfig.eptzCenterY')}</label>
                        <input type="number" id="eptz-center-y" name="eptzCenterY" min="0" max="1" step="0.001"
                          className="w-full px-3 py-2 border border-input rounded-md bg-background text-foreground"
                          value={currentStream.eptzCenterY} onChange={onInputChange} />
                      </div>
                      <div>
                        <label htmlFor="eptz-radius" className="block text-sm font-medium mb-2">{t('streamsConfig.eptzRadius')}</label>
                        <input type="number" id="eptz-radius" name="eptzRadius" min="0.05" max="1" step="0.001"
                          className="w-full px-3 py-2 border border-input rounded-md bg-background text-foreground"
                          value={currentStream.eptzRadius} onChange={onInputChange} />
                      </div>
                      <div>
                        <label htmlFor="eptz-fov" className="block text-sm font-medium mb-2">{t('streamsConfig.eptzLensFov')}</label>
                        <input type="number" id="eptz-fov" name="eptzFov" min="160" max="360" step="1"
                          className="w-full px-3 py-2 border border-input rounded-md bg-background text-foreground"
                          value={currentStream.eptzFov} onChange={onInputChange} />
                      </div>
                      <div>
                        <label htmlFor="eptz-rotation" className="block text-sm font-medium mb-2">{t('streamsConfig.eptzRotation')}</label>
                        <input type="number" id="eptz-rotation" name="eptzRotation" min="-360" max="360" step="1"
                          className="w-full px-3 py-2 border border-input rounded-md bg-background text-foreground"
                          value={currentStream.eptzRotation} onChange={onInputChange} />
                      </div>
                      <div>
                        <label htmlFor="eptz-default-yaw" className="block text-sm font-medium mb-2">{t('streamsConfig.eptzDefaultYaw')}</label>
                        <input type="number" id="eptz-default-yaw" name="eptzDefaultYaw" min="-360" max="360" step="1"
                          className="w-full px-3 py-2 border border-input rounded-md bg-background text-foreground"
                          value={currentStream.eptzDefaultYaw} onChange={onInputChange} />
                      </div>
                      <div>
                        <label htmlFor="eptz-default-tilt" className="block text-sm font-medium mb-2">{t('streamsConfig.eptzDefaultTilt')}</label>
                        <input type="number" id="eptz-default-tilt" name="eptzDefaultTilt" min="-90" max="30" step="1"
                          className="w-full px-3 py-2 border border-input rounded-md bg-background text-foreground"
                          value={currentStream.eptzDefaultTilt} onChange={onInputChange} />
                      </div>
                      <div>
                        <label htmlFor="eptz-default-view-fov" className="block text-sm font-medium mb-2">{t('streamsConfig.eptzViewFov')}</label>
                        <input type="number" id="eptz-default-view-fov" name="eptzDefaultViewFov" min="20" max="120" step="1"
                          className="w-full px-3 py-2 border border-input rounded-md bg-background text-foreground"
                          value={currentStream.eptzDefaultViewFov} onChange={onInputChange} />
                      </div>
                    </div>
                    <p className="text-xs text-muted-foreground">{t('streamsConfig.eptzCalibrationHelp')}</p>
                  </>
                )}
              </div>
            </AccordionSection>

            {/* PTZ Settings Section (ONVIF only) */}
            {currentStream.isOnvif && (
              <AccordionSection
                title={t('live.ptzControl')}
                isExpanded={expandedSections.ptz}
                onToggle={() => onToggleSection('ptz')}
                badge={t('streamsConfig.onvifOnly')}
              >
                <div className="space-y-4">
                  {/* Enable PTZ */}
                  <div className="flex items-center space-x-3">
                    <input
                      type="checkbox"
                      id="ptz-enabled"
                      name="ptzEnabled"
                      className="h-4 w-4 text-primary focus:ring-primary border-input rounded"
                      checked={currentStream.ptzEnabled || false}
                      onChange={onInputChange}
                    />
                    <label htmlFor="ptz-enabled" className="text-sm font-medium">
                      {t('streamsConfig.enablePtzControl')}
                    </label>
                  </div>
                  <p className="text-xs text-muted-foreground">
                    {t('streamsConfig.enablePtzControlHelp')}
                  </p>

                  {currentStream.ptzEnabled && (
                    <>
                      {/* PTZ Limits */}
                      <div className="grid grid-cols-1 md:grid-cols-3 gap-4 mt-4">
                        <div>
                          <label htmlFor="ptz-max-x" className="block text-sm font-medium mb-2">
                            {t('streamsConfig.maxPanX')}
                          </label>
                          <input
                            type="number"
                            id="ptz-max-x"
                            name="ptzMaxX"
                            className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                            min="0"
                            value={currentStream.ptzMaxX || 0}
                            onChange={onInputChange}
                          />
                          <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.zeroNoLimit')}</p>
                        </div>

                        <div>
                          <label htmlFor="ptz-max-y" className="block text-sm font-medium mb-2">
                            {t('streamsConfig.maxTiltY')}
                          </label>
                          <input
                            type="number"
                            id="ptz-max-y"
                            name="ptzMaxY"
                            className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                            min="0"
                            value={currentStream.ptzMaxY || 0}
                            onChange={onInputChange}
                          />
                          <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.zeroNoLimit')}</p>
                        </div>

                        <div>
                          <label htmlFor="ptz-max-z" className="block text-sm font-medium mb-2">
                            {t('streamsConfig.maxZoomZ')}
                          </label>
                          <input
                            type="number"
                            id="ptz-max-z"
                            name="ptzMaxZ"
                            className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                            min="0"
                            value={currentStream.ptzMaxZ || 0}
                            onChange={onInputChange}
                          />
                          <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.zeroNoLimit')}</p>
                        </div>
                      </div>

                      {/* Home Position Support */}
                      <div className="flex items-center space-x-3 mt-4">
                        <input
                          type="checkbox"
                          id="ptz-has-home"
                          name="ptzHasHome"
                          className="h-4 w-4 text-primary focus:ring-primary border-input rounded"
                          checked={currentStream.ptzHasHome || false}
                          onChange={onInputChange}
                        />
                        <label htmlFor="ptz-has-home" className="text-sm font-medium">
                          {t('streamsConfig.cameraSupportsHomePosition')}
                        </label>
                      </div>
                    </>
                  )}
                </div>
              </AccordionSection>
            )}

            {/* Advanced Settings Section */}
            <AccordionSection
              title={t('streamsConfig.advancedSettings')}
              isExpanded={expandedSections.advanced}
              onToggle={() => onToggleSection('advanced')}
            >
              <div className="grid grid-cols-1 md:grid-cols-2 gap-4">
                <div>
                  <label htmlFor="stream-priority" className="block text-sm font-medium mb-2">
                    {t('streamsConfig.streamPriority')}
                  </label>
                  <select
                    id="stream-priority"
                    name="priority"
                    className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                    value={currentStream.priority}
                    onChange={onInputChange}
                  >
                    <option value="1">{t('streamsConfig.priorityLow')}</option>
                    <option value="5">{t('streamsConfig.priorityMedium')}</option>
                    <option value="10">{t('streamsConfig.priorityHigh')}</option>
                  </select>
                  <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.streamPriorityHelp')}</p>
                </div>

                <div>
                  <label htmlFor="stream-segment" className="block text-sm font-medium mb-2">
                    {t('streamsConfig.segmentDurationSeconds')}
                  </label>
                  <input
                    type="number"
                    id="stream-segment"
                    name="segment"
                    className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                    min="30"
                    max="3600"
                    value={currentStream.segment}
                    onChange={onInputChange}
                  />
                  <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.segmentDurationHelp')}</p>
                </div>

                <div className="md:col-span-2">
                  <label htmlFor="motion-trigger-source" className="block text-sm font-medium mb-2">
                    {t('streamsConfig.motionTriggerSource')}
                  </label>
                  <input
                    type="text"
                    id="motion-trigger-source"
                    name="motionTriggerSource"
                    className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground"
                    placeholder={t('streamsConfig.motionTriggerSourcePlaceholder')}
                    value={currentStream.motionTriggerSource || ''}
                    onChange={onInputChange}
                  />
                  <p className="mt-1 text-xs text-muted-foreground">{t('streamsConfig.motionTriggerSourceHelp')}</p>
                </div>
              </div>
            </AccordionSection>

            {/* go2rtc Source Override Section */}
            <AccordionSection
              title={t('streamsConfig.go2rtcSourceOverride')}
              isExpanded={expandedSections.go2rtcOverride}
              onToggle={() => onToggleSection('go2rtcOverride')}
            >
              <div>
                <label htmlFor="go2rtc-source-override" className="block text-sm font-medium mb-2">
                  {t('streamsConfig.go2rtcSourceOverrideLabel')}
                </label>
                <textarea
                  id="go2rtc-source-override"
                  name="go2rtcSourceOverride"
                  className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground font-mono text-sm"
                  rows={4}
                  placeholder={"rtsp://admin:pass@camera/stream#transport=tcp\n\nOr multi-source:\n- rtsp://admin:pass@camera/main#transport=tcp\n- ffmpeg:camera1#video=h264#hardware"}
                  value={currentStream.go2rtcSourceOverride || ''}
                  onChange={onInputChange}
                />
                <p className="mt-1 text-xs text-muted-foreground">
                  {t('streamsConfig.go2rtcSourceOverrideHelp')}
                </p>
              </div>
            </AccordionSection>

            {/* Restream / Publish (RTMP to YouTube etc.) Section */}
            <AccordionSection
              title={t('streamsConfig.restream')}
              isExpanded={expandedSections.restream}
              onToggle={() => onToggleSection('restream')}
            >
              <div>
                <label htmlFor="publish-url" className="block text-sm font-medium mb-2">
                  {t('streamsConfig.publishUrl')}
                </label>
                <input
                  type="text"
                  id="publish-url"
                  name="publishUrl"
                  className="w-full px-3 py-2 border border-input rounded-md shadow-sm focus:ring-2 focus:ring-primary bg-background text-foreground font-mono text-sm"
                  placeholder="rtmp://a.rtmp.youtube.com/live2/xxxx-xxxx-xxxx-xxxx-xxxx"
                  value={currentStream.publishUrl || ''}
                  onChange={onInputChange}
                />
                <p className="mt-1 text-xs text-muted-foreground">
                  {t('streamsConfig.publishUrlHelp')}
                </p>
              </div>
            </AccordionSection>

          </form>
        </div>

        {/* Footer */}
        <div className="flex justify-between items-center p-6 border-t border-border flex-shrink-0 bg-muted/20">
          <button
            id="stream-test-btn"
            type="button"
            onClick={onTestConnection}
            className="px-4 py-2 bg-secondary text-secondary-foreground rounded-md hover:bg-secondary/80 transition-colors font-medium"
          >
            {t('streamsConfig.testConnection')}
          </button>
          <div className="flex space-x-3">
            <button
              id="stream-cancel-btn"
              type="button"
              onClick={onClose}
              className="px-6 py-2 border border-input rounded-md shadow-sm text-sm font-medium text-foreground bg-background hover:bg-muted transition-colors"
            >
              {t('common.cancel')}
            </button>
            {/* AsyncButton disables + spins while the POST/PUT is in flight so
                rapid taps can't fire multiple stream-save calls (#399 / PRD
                UXD_01 §5.1 / T1). Keeps the btn-primary class + "Add Stream"
                / "Update Stream" text verbatim so the Playwright selector in
                tests/integration/pages/StreamsPage.ts lines 52-56 still
                matches. onSave is expected to return a promise (StreamsView's
                handleSubmit now uses saveStreamMutation.mutateAsync). */}
            <AsyncButton
              id="stream-save-btn"
              type="button"
              onClick={onSave}
              className="px-6 py-2 btn-primary font-medium"
            >
              {isEditing ? t('streamsConfig.updateStream') : t('streams.addStream')}
            </AsyncButton>
          </div>
        </div>
      </div>
    </div>
    </>
  );
}
