import fs from 'node:fs';
import path from 'node:path';
import {
  DEFAULT_SIGHT_HEALTH_FORM_FIELDS,
  sightHealthFormFields,
  sightHealthPayloadFields,
  validateSightHealthForm,
} from '../js/utils/sight-health.ts';

/* T-G4D: per-camera sight health (camera obstruction) opt-in. */
describe('sight health settings', () => {
  test('defaults to off with the built-in thresholds', () => {
    expect(DEFAULT_SIGHT_HEALTH_FORM_FIELDS).toEqual({
      sightHealthEnabled: false,
      sightHealthVarianceMin: 8,
      sightHealthMadCoveredMax: 110,
      sightHealthMovedMadMin: 25,
      sightHealthMovedPixelFraction: 0.5,
      sightHealthMovedPixelDelta: 40,
      sightHealthLaplacianRatio: 0.35,
      sightHealthLaplacianFloor: 25,
    });
    // An older server that omits the fields maps to the same defaults.
    expect(sightHealthFormFields({})).toEqual(DEFAULT_SIGHT_HEALTH_FORM_FIELDS);
    expect(sightHealthFormFields({ sight_health_config: null })).toEqual(DEFAULT_SIGHT_HEALTH_FORM_FIELDS);
    expect(sightHealthPayloadFields(DEFAULT_SIGHT_HEALTH_FORM_FIELDS)).toEqual({
      sight_health_enabled: false,
      sight_health_config: {
        variance_min: 8,
        mad_covered_max: 110,
        moved_mad_min: 25,
        moved_pixel_fraction: 0.5,
        moved_pixel_delta: 40,
        laplacian_ratio: 0.35,
        laplacian_floor: 25,
      },
    });
  });

  test('the toggle and thresholds persist through the save payload', () => {
    const form = sightHealthFormFields({
      sight_health_enabled: true,
      sight_health_config: {
        variance_min: 12.5,
        mad_covered_max: 90,
        confirm_count: 5,
      },
    });
    expect(form.sightHealthEnabled).toBe(true);
    // Keys the core does not consume are ignored in the form state.
    expect(form.sightHealthVarianceMin).toBe(12.5);
    expect(form.sightHealthMadCoveredMax).toBe(90);
    // Unspecified thresholds keep their defaults.
    expect(form.sightHealthMovedMadMin).toBe(25);
    expect(sightHealthPayloadFields({ ...form, sightHealthEnabled: true })).toEqual({
      sight_health_enabled: true,
      sight_health_config: {
        variance_min: 12.5,
        mad_covered_max: 90,
        moved_mad_min: 25,
        moved_pixel_fraction: 0.5,
        moved_pixel_delta: 40,
        laplacian_ratio: 0.35,
        laplacian_floor: 25,
      },
    });
    // Edited numeric inputs hold strings.
    const strings = sightHealthPayloadFields({ ...form, sightHealthVarianceMin: '9.5' });
    expect(strings.sight_health_config.variance_min).toBe(9.5);
  });

  test('validates finite non-negative thresholds before saving', () => {
    expect(validateSightHealthForm(DEFAULT_SIGHT_HEALTH_FORM_FIELDS)).toBeNull();
    for (const key of [
      'sightHealthVarianceMin',
      'sightHealthMadCoveredMax',
      'sightHealthMovedMadMin',
      'sightHealthMovedPixelFraction',
      'sightHealthMovedPixelDelta',
      'sightHealthLaplacianRatio',
      'sightHealthLaplacianFloor',
    ]) {
      expect(validateSightHealthForm({ ...DEFAULT_SIGHT_HEALTH_FORM_FIELDS, [key]: 'not-a-number' }))
        .toBe('streamsConfig.sightHealthThresholdInvalid');
      expect(validateSightHealthForm({ ...DEFAULT_SIGHT_HEALTH_FORM_FIELDS, [key]: -1 }))
        .toBe('streamsConfig.sightHealthThresholdInvalid');
    }
  });

  test('the stream editor wires the section, defaults and payload', () => {
    const read = (file) => fs.readFileSync(path.resolve(__dirname, '../js/components/preact', file), 'utf8');
    const view = read('StreamsView.tsx');
    expect(view).toContain('...sightHealthFormFields(stream)');
    expect(view).toContain('...sightHealthPayloadFields(currentStream)');
    expect(view.match(/\.\.\.DEFAULT_SIGHT_HEALTH_FORM_FIELDS/g)?.length).toBeGreaterThanOrEqual(2);
    const modal = read('StreamConfigModal.tsx');
    expect(modal).toContain("t('streamsConfig.sightHealth')");
    expect(modal).toContain('name="sightHealthEnabled"');
    expect(modal).toContain("t('streamsConfig.sightHealthAdvanced')");
  });
});
