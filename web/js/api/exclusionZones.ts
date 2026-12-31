/**
 * Exclusion zones API client.
 *
 * Exclusion zones suppress detections whose anchor point (the centre of the
 * detection's bounding box) falls inside the polygon. They are per-zone CRUD
 * resources, independent of the bulk-saved detection zones (`/zones`).
 * Pixels remain visible; this is not a privacy mask.
 *
 * Unlike the storage/media clients this one validates shapes by hand: the
 * exclusion-zone endpoints are not yet part of the generated contract
 * (`web/generated/api`), so keep the checks deliberately small.
 */
import { enhancedFetch } from '../fetch-utils.ts';
import type { EnhancedFetchOptions } from '../fetch-utils.ts';
import type { ExclusionZone, ExclusionZonesResponse, ZonePoint } from '../types/streams.ts';

export interface ExclusionZoneInput {
  name: string;
  polygon: ZonePoint[];
  /** Optional client-generated id (max 63 chars); a uuid is generated otherwise. */
  id?: string;
}

export interface ExclusionZoneSaved {
  success: boolean;
  id: string;
  /** true when a new zone was created, false when an existing one was replaced (same name). */
  created: boolean;
  message: string;
}

export interface ExclusionZoneUpdated {
  success: boolean;
  id: string;
  message: string;
}

export interface ExclusionZoneDeleted {
  success: boolean;
  message: string;
}

function encodeSegment(value: string): string {
  if (!value || value.includes('/')) {
    throw new Error('Stream name must be a single path segment');
  }
  return encodeURIComponent(value);
}

function isRecord(value: unknown): value is Record<string, unknown> {
  return typeof value === 'object' && value !== null && !Array.isArray(value);
}

function isPoint(value: unknown): value is ZonePoint {
  return isRecord(value)
    && typeof value.x === 'number' && Number.isFinite(value.x) && value.x >= 0 && value.x <= 1
    && typeof value.y === 'number' && Number.isFinite(value.y) && value.y >= 0 && value.y <= 1;
}

function isZone(value: unknown): value is ExclusionZone {
  return isRecord(value)
    && typeof value.id === 'string' && value.id.length > 0
    && typeof value.stream_name === 'string'
    && typeof value.name === 'string' && value.name.length > 0
    && Array.isArray(value.polygon) && value.polygon.length >= 3 && value.polygon.every(isPoint);
}

function isZonesResponse(value: unknown): value is ExclusionZonesResponse {
  return isRecord(value)
    && Array.isArray(value.exclusion_zones)
    && (value.exclusion_zones as unknown[]).every(isZone);
}

async function request<T>(url: string, operation: string, init: RequestInit,
  guard: (value: unknown) => T, options: EnhancedFetchOptions = {}): Promise<T> {
  const headers = new Headers(options.headers);
  if (init.body !== undefined) headers.set('Content-Type', 'application/json');
  const response = await enhancedFetch(url, {
    ...options,
    ...init,
    method: init.method,
    headers,
    credentials: 'same-origin',
    redirect: 'error',
    sensitive: true,
    retries: 0,
  });
  let value: unknown;
  try {
    value = await response.json();
  } catch {
    throw new Error(`${operation}: response was not valid JSON`);
  }
  return guard(value);
}

function guardSaved(value: unknown): ExclusionZoneSaved {
  if (isRecord(value) && value.success === true && typeof value.id === 'string'
      && typeof value.created === 'boolean' && typeof value.message === 'string') {
    return value as unknown as ExclusionZoneSaved;
  }
  throw new Error('createExclusionZone: unexpected response shape');
}

function guardUpdated(value: unknown): ExclusionZoneUpdated {
  if (isRecord(value) && value.success === true && typeof value.id === 'string'
      && typeof value.message === 'string') {
    return value as unknown as ExclusionZoneUpdated;
  }
  throw new Error('updateExclusionZone: unexpected response shape');
}

function guardDeleted(value: unknown): ExclusionZoneDeleted {
  if (isRecord(value) && value.success === true && typeof value.message === 'string') {
    return value as unknown as ExclusionZoneDeleted;
  }
  throw new Error('deleteExclusionZone: unexpected response shape');
}

/** List exclusion zones for a stream. */
export async function listExclusionZones(streamName: string,
  options: EnhancedFetchOptions = {}): Promise<ExclusionZone[]> {
  const url = `/api/streams/${encodeSegment(streamName)}/exclusion-zones`;
  const body = await request(url, 'listExclusionZones', { method: 'GET' }, (value) => {
    if (!isZonesResponse(value)) throw new Error('listExclusionZones: unexpected response shape');
    return value;
  }, options);
  return body.exclusion_zones;
}

/**
 * Create an exclusion zone. Saving with the name of an existing zone for the
 * same stream replaces that zone in place (save-by-name semantics, 200).
 */
export async function createExclusionZone(streamName: string, zone: ExclusionZoneInput,
  options: EnhancedFetchOptions = {}): Promise<ExclusionZoneSaved> {
  const url = `/api/streams/${encodeSegment(streamName)}/exclusion-zones`;
  return request(url, 'createExclusionZone', {
    method: 'POST',
    body: JSON.stringify({ name: zone.name, polygon: zone.polygon, ...(zone.id ? { id: zone.id } : {}) }),
  }, guardSaved, options);
}

/** Replace name and polygon of an existing exclusion zone. */
export async function updateExclusionZone(streamName: string, zoneId: string, zone: ExclusionZoneInput,
  options: EnhancedFetchOptions = {}): Promise<ExclusionZoneUpdated> {
  if (!zoneId) throw new Error('updateExclusionZone: zone id is required');
  const url = `/api/streams/${encodeSegment(streamName)}/exclusion-zones/${encodeURIComponent(zoneId)}`;
  return request(url, 'updateExclusionZone', {
    method: 'PUT',
    body: JSON.stringify({ name: zone.name, polygon: zone.polygon }),
  }, guardUpdated, options);
}

/** Delete an exclusion zone. */
export async function deleteExclusionZone(streamName: string, zoneId: string,
  options: EnhancedFetchOptions = {}): Promise<ExclusionZoneDeleted> {
  if (!zoneId) throw new Error('deleteExclusionZone: zone id is required');
  const url = `/api/streams/${encodeSegment(streamName)}/exclusion-zones/${encodeURIComponent(zoneId)}`;
  return request(url, 'deleteExclusionZone', { method: 'DELETE' }, guardDeleted, options);
}
