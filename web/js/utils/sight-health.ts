/**
 * T-G4D: per-camera sight-health settings (migration 0108).
 *
 * Sight health watches a downscaled grayscale copy of detection-sampled
 * frames and emits camera.obstructed / camera.view_restored events when the
 * view is covered, defocused, moved or frozen. Off by default; the server
 * enforces the same bounds as this form. Threshold keys mirror
 * src/video/sight_health.c; setting a threshold to its built-in default is
 * always accepted.
 */

type FormNumber = number | string;

export interface SightHealthFormFields {
  sightHealthEnabled: boolean;
  /** Covered when frame variance drops below this. */
  sightHealthVarianceMin: FormNumber;
  /** Covered when MAD vs the learnt reference exceeds this. */
  sightHealthMadCoveredMax: FormNumber;
  /** Moved when MAD vs the reference exceeds this. */
  sightHealthMovedMadMin: FormNumber;
  /** Moved when this fraction of pixels differ from the reference. */
  sightHealthMovedPixelFraction: FormNumber;
  /** Pixel-delta used for the changed-pixel count. */
  sightHealthMovedPixelDelta: FormNumber;
  /** Defocused when Laplacian variance falls below reference * ratio. */
  sightHealthLaplacianRatio: FormNumber;
  /** Defocused when Laplacian variance falls below this absolute floor. */
  sightHealthLaplacianFloor: FormNumber;
}

export interface SightHealthWireFields {
  sight_health_enabled?: boolean;
  sight_health_config?: {
    variance_min?: number;
    mad_covered_max?: number;
    moved_mad_min?: number;
    moved_pixel_fraction?: number;
    moved_pixel_delta?: number;
    laplacian_ratio?: number;
    laplacian_floor?: number;
  } | null;
}

export const SIGHT_HEALTH_DEFAULTS = Object.freeze({
  sightHealthEnabled: false,
  sightHealthVarianceMin: 8.0,
  sightHealthMadCoveredMax: 110.0,
  sightHealthMovedMadMin: 25.0,
  sightHealthMovedPixelFraction: 0.5,
  sightHealthMovedPixelDelta: 40.0,
  sightHealthLaplacianRatio: 0.35,
  sightHealthLaplacianFloor: 25.0,
});

export const DEFAULT_SIGHT_HEALTH_FORM_FIELDS: Readonly<SightHealthFormFields> =
  Object.freeze({ ...SIGHT_HEALTH_DEFAULTS });

const toFiniteNumber = (value: FormNumber): number => {
  const parsed = typeof value === 'number' ? value : Number(String(value).trim());
  return Number.isFinite(parsed) ? parsed : Number.NaN;
};

const pickThreshold = (value: unknown, fallback: number): number => {
  return typeof value === 'number' && Number.isFinite(value) && value >= 0
    ? value
    : fallback;
};

/** Map stream details to form fields; missing/invalid values take the defaults. */
export function sightHealthFormFields(stream: SightHealthWireFields): SightHealthFormFields {
  const cfg = stream.sight_health_config;
  return {
    sightHealthEnabled: stream.sight_health_enabled === true,
    sightHealthVarianceMin: pickThreshold(cfg?.variance_min, SIGHT_HEALTH_DEFAULTS.sightHealthVarianceMin),
    sightHealthMadCoveredMax: pickThreshold(cfg?.mad_covered_max, SIGHT_HEALTH_DEFAULTS.sightHealthMadCoveredMax),
    sightHealthMovedMadMin: pickThreshold(cfg?.moved_mad_min, SIGHT_HEALTH_DEFAULTS.sightHealthMovedMadMin),
    sightHealthMovedPixelFraction: pickThreshold(cfg?.moved_pixel_fraction, SIGHT_HEALTH_DEFAULTS.sightHealthMovedPixelFraction),
    sightHealthMovedPixelDelta: pickThreshold(cfg?.moved_pixel_delta, SIGHT_HEALTH_DEFAULTS.sightHealthMovedPixelDelta),
    sightHealthLaplacianRatio: pickThreshold(cfg?.laplacian_ratio, SIGHT_HEALTH_DEFAULTS.sightHealthLaplacianRatio),
    sightHealthLaplacianFloor: pickThreshold(cfg?.laplacian_floor, SIGHT_HEALTH_DEFAULTS.sightHealthLaplacianFloor),
  };
}

interface ThresholdSpec {
  key: keyof SightHealthFormFields;
}

const THRESHOLD_KEYS: ThresholdSpec[] = [
  { key: 'sightHealthVarianceMin' },
  { key: 'sightHealthMadCoveredMax' },
  { key: 'sightHealthMovedMadMin' },
  { key: 'sightHealthMovedPixelFraction' },
  { key: 'sightHealthMovedPixelDelta' },
  { key: 'sightHealthLaplacianRatio' },
  { key: 'sightHealthLaplacianFloor' },
];

/** The i18n key of the first invalid field, or null when the form is valid. */
export function validateSightHealthForm(form: SightHealthFormFields): string | null {
  for (const { key } of THRESHOLD_KEYS) {
    const value = toFiniteNumber(form[key] as FormNumber);
    if (!Number.isFinite(value) || value < 0) {
      return 'streamsConfig.sightHealthThresholdInvalid';
    }
  }
  return null;
}

/** Wire fields for POST/PUT. Call validateSightHealthForm first. */
export function sightHealthPayloadFields(form: SightHealthFormFields) {
  const numberOr = (value: FormNumber, fallback: number): number => {
    const parsed = toFiniteNumber(value);
    return Number.isFinite(parsed) && parsed >= 0 ? parsed : fallback;
  };
  return {
    sight_health_enabled: !!form.sightHealthEnabled,
    sight_health_config: {
      variance_min: numberOr(form.sightHealthVarianceMin, SIGHT_HEALTH_DEFAULTS.sightHealthVarianceMin),
      mad_covered_max: numberOr(form.sightHealthMadCoveredMax, SIGHT_HEALTH_DEFAULTS.sightHealthMadCoveredMax),
      moved_mad_min: numberOr(form.sightHealthMovedMadMin, SIGHT_HEALTH_DEFAULTS.sightHealthMovedMadMin),
      moved_pixel_fraction: numberOr(form.sightHealthMovedPixelFraction, SIGHT_HEALTH_DEFAULTS.sightHealthMovedPixelFraction),
      moved_pixel_delta: numberOr(form.sightHealthMovedPixelDelta, SIGHT_HEALTH_DEFAULTS.sightHealthMovedPixelDelta),
      laplacian_ratio: numberOr(form.sightHealthLaplacianRatio, SIGHT_HEALTH_DEFAULTS.sightHealthLaplacianRatio),
      laplacian_floor: numberOr(form.sightHealthLaplacianFloor, SIGHT_HEALTH_DEFAULTS.sightHealthLaplacianFloor),
    },
  };
}
