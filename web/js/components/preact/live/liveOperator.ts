import type { StreamAvailabilityFilter } from '../../../types/core.ts';
import type {
  FloorPlan,
  FloorPlanCamera,
  FloorPlanCanvasSize,
  LiveLayout,
  LiveLayoutPayload,
  LiveLocation,
  LiveStream,
  LocationTreeNode,
  PlanCoverageInput,
  PlanMarker,
} from '../../../types/live.ts';

interface LiveLayoutPayloadOptions {
  name: string;
  isShared?: boolean;
  locationUuid?: string | null;
  availability?: string;
  columns: number;
  rows: number;
  streams?: readonly LiveStream[];
}

type FloorPlanPayloadSource = Pick<FloorPlan, 'name' | 'location_uuid' | 'parent_plan_uuid' | 'parent_x' | 'parent_y' | 'canvas_width' | 'canvas_height' | 'revision'>;

export const LIVE_AVAILABILITY_OPTIONS = Object.freeze([
  'live', 'offline', 'never_connected', 'disabled', 'all',
] as const);

/**
 * Stable semantic identity for a camera scope. Set identity is not suitable
 * for hook dependencies because equivalent Sets can be reconstructed while
 * async Navigator data is loading.
 */
export function cameraUuidScopeKey(cameraUuids?: Iterable<string> | null): string {
  return [...new Set(cameraUuids || [])].sort().join(',');
}

export function locationDescendantUuids(locations: readonly LiveLocation[] | null | undefined, rootUuid?: string | null): Set<string> {
  if (!rootUuid) return new Set();
  const children = new Map<string, string[]>();
  for (const location of locations || []) {
    const parent = location.parent_uuid || '';
    if (!children.has(parent)) children.set(parent, []);
    children.get(parent)!.push(location.uuid);
  }
  const result = new Set<string>();
  const pending = [rootUuid];
  while (pending.length > 0) {
    const uuid = pending.pop();
    if (!uuid || result.has(uuid)) continue;
    result.add(uuid);
    pending.push(...(children.get(uuid) || []));
  }
  return result;
}

export function cameraUuidsForLocation(locations: readonly LiveLocation[] | null | undefined, streams: readonly LiveStream[] | null | undefined, rootUuid?: string | null): Set<string> {
  if (!rootUuid) return new Set((streams || []).map((stream) => stream.camera_uuid));
  const locationUuids = locationDescendantUuids(locations, rootUuid);
  return new Set((streams || [])
    .filter((stream) => locationUuids.has(stream.location_uuid as string))
    .map((stream) => stream.camera_uuid));
}

export function filterLiveOperatorStreams(streams: readonly LiveStream[] | null | undefined, cameraUuids: Set<string> | null | undefined, availability: string): LiveStream[] {
  return (streams || []).filter((stream) =>
    (!cameraUuids || cameraUuids.has(stream.camera_uuid)) &&
    (availability === 'all' || stream.availability === availability));
}

/**
 * Build the Navigator inventory before the playback surface removes cameras
 * that cannot currently create a video tile. Disabled cameras remain useful
 * for availability and location inspection; soft-deleted cameras do not.
 */
export function filterLiveNavigatorInventory(streams: readonly LiveStream[] | null | undefined, cameraUuids: Set<string> | null = null): LiveStream[] {
  return (streams || []).filter((stream) =>
    !stream.is_deleted &&
    (!cameraUuids || cameraUuids.has(stream.camera_uuid)));
}

export function cameraUuidsForLiveLayout(layout?: Pick<LiveLayout, 'camera_slots'> | null): string[] {
  return [...new Set((layout?.camera_slots || [])
    .map((slot) => slot?.camera_uuid)
    .filter(Boolean))];
}

export function buildLocationTree(locations: readonly LiveLocation[] | null | undefined, streams: readonly LiveStream[] | null | undefined): LocationTreeNode[] {
  const byUuid = new Map<string, LocationTreeNode>();
  const roots: LocationTreeNode[] = [];
  for (const location of locations || []) {
    // aggregate sets depth below, on every node reachable from a root.
    byUuid.set(location.uuid, { ...location, children: [] as LocationTreeNode[], directStreams: [] as LiveStream[], total: 0, live: 0 } as LocationTreeNode);
  }
  for (const node of byUuid.values()) {
    const parent = byUuid.get(node.parent_uuid as string);
    if (parent) parent.children.push(node);
    else roots.push(node);
  }
  for (const stream of streams || []) {
    byUuid.get(stream.location_uuid as string)?.directStreams.push(stream);
  }
  const aggregate = (node: LocationTreeNode, depth: number = 0): LocationTreeNode => {
    node.depth = depth;
    node.children.sort((a, b) =>
      (a.sort_order - b.sort_order) || a.name.localeCompare(b.name));
    node.total = node.directStreams.length;
    node.live = node.directStreams.filter((stream) => stream.availability === 'live').length;
    for (const child of node.children) {
      aggregate(child, depth + 1);
      node.total += child.total;
      node.live += child.live;
    }
    return node;
  };
  return roots
    .sort((a, b) => (a.sort_order - b.sort_order) || a.name.localeCompare(b.name))
    .map((root) => aggregate(root));
}

export function flattenLocationTree(roots: LocationTreeNode[] | null | undefined, expandedUuids: Set<string> | null = null): LocationTreeNode[] {
  const rows: LocationTreeNode[] = [];
  const visit = (node: LocationTreeNode) => {
    rows.push(node);
    if (!expandedUuids || expandedUuids.has(node.uuid)) node.children.forEach(visit);
  };
  (roots || []).forEach(visit);
  return rows;
}

export function buildLiveLayoutPayload({
  name,
  isShared = false,
  locationUuid = '',
  availability = 'live',
  columns,
  rows,
  streams = [],
}: LiveLayoutPayloadOptions): LiveLayoutPayload {
  return {
    name: name.trim(),
    is_shared: Boolean(isShared),
    location_uuid: locationUuid || null,
    availability: LIVE_AVAILABILITY_OPTIONS.includes(availability as StreamAvailabilityFilter) ? availability : 'live',
    columns,
    rows,
    camera_slots: streams.slice(0, columns * rows).map((stream) => ({
      camera_uuid: stream.camera_uuid,
    })),
  };
}

export function buildRecentEventsRequests(cameraUuids: Iterable<string> | null | undefined, nowSeconds: number = Math.floor(Date.now() / 1000)) {
  const uniqueUuids = [...new Set(cameraUuids || [])];
  const requests = [];
  for (let offset = 0; offset < uniqueUuids.length; offset += 64) {
    requests.push({
      selector: {
        version: 1,
        expression: { op: 'camera_uuid', values: uniqueUuids.slice(offset, offset + 64) },
      },
      start_time: nowSeconds - 3600,
      end_time: nowSeconds,
      filters: {},
      limit: 20,
      include_summary: false,
    });
  }
  return requests;
}

export function investigationHref(event: { start_time?: number } | null | undefined, cameraUuids: string[] = []): string {
  const params = new URLSearchParams();
  const scoped = cameraUuids.slice(0, 16);
  if (scoped.length > 0) params.set('cameras', scoped.join(','));
  if (event?.start_time) {
    params.set('start', String(Math.max(1, Math.floor(event.start_time - 60))));
    params.set('end', String(Math.floor(event.start_time + 300)));
  }
  return `/investigation.html?${params.toString()}`;
}

export function clusterFloorPlanCameras(cameras: readonly FloorPlanCamera[] | null | undefined, zoom: number = 1): PlanMarker[] {
  const placements = cameras || [];
  if (placements.length < 24 || zoom >= 1.75) {
    return placements.map((camera): PlanMarker => ({ kind: 'camera', ...camera }));
  }
  const cellSize = Math.max(0.025, 0.085 / Math.max(1, zoom));
  const buckets = new Map<string, FloorPlanCamera[]>();
  for (const camera of placements) {
    const key = `${Math.floor(camera.x / cellSize)}:${Math.floor(camera.y / cellSize)}`;
    if (!buckets.has(key)) buckets.set(key, []);
    buckets.get(key)!.push(camera);
  }
  return [...buckets.values()].map((bucket): PlanMarker => {
    if (bucket.length === 1) return { kind: 'camera', ...bucket[0]! };
    return {
      kind: 'cluster',
      camera_uuids: bucket.map((camera) => camera.camera_uuid),
      count: bucket.length,
      x: bucket.reduce((total, camera) => total + camera.x, 0) / bucket.length,
      y: bucket.reduce((total, camera) => total + camera.y, 0) / bucket.length,
    };
  });
}

/** A stored plan plus the ancestor/descendant links used by the plan tree. */
export interface PlanTreeNode extends FloorPlan {
  children: PlanTreeNode[];
  depth: number;
}

/** Stable helper for hook dependencies: plan identities cannot be Set-keyed. */
export function planUuidScopeKey(plans: readonly Pick<FloorPlan, 'uuid'>[] | null | undefined): string {
  return (plans || []).map((plan) => plan.uuid).sort().join(',');
}

/** Every plan below rootUuid in the parent chain, root included. */
export function planDescendantUuids(plans: readonly Pick<FloorPlan, 'uuid' | 'parent_plan_uuid'>[] | null | undefined, rootUuid?: string | null): Set<string> {
  if (!rootUuid) return new Set();
  const children = new Map<string, string[]>();
  for (const plan of plans || []) {
    const parent = plan.parent_plan_uuid || '';
    if (!children.has(parent)) children.set(parent, []);
    children.get(parent)!.push(plan.uuid);
  }
  const result = new Set<string>();
  const pending = [rootUuid];
  while (pending.length > 0) {
    const uuid = pending.pop();
    if (!uuid || result.has(uuid)) continue;
    result.add(uuid);
    pending.push(...(children.get(uuid) || []));
  }
  return result;
}

/** Root-first ancestors of uuid, excluding uuid itself. */
export function planAncestors(plans: readonly Pick<FloorPlan, 'uuid' | 'parent_plan_uuid'>[] | null | undefined, uuid?: string | null): string[] {
  if (!uuid) return [];
  const byUuid = new Map((plans || []).map((plan) => [plan.uuid, plan]));
  const chain: string[] = [];
  const seen = new Set([uuid]);
  let current = byUuid.get(uuid)?.parent_plan_uuid || '';
  while (current && !seen.has(current)) {
    seen.add(current);
    chain.unshift(current);
    current = byUuid.get(current)?.parent_plan_uuid || '';
  }
  return chain;
}

/** Parent links into a forest, including plans with corrupt cyclic links. */
export function buildPlanTree(plans: readonly FloorPlan[] | null | undefined): PlanTreeNode[] {
  const byUuid = new Map<string, PlanTreeNode>();
  for (const plan of plans || []) {
    byUuid.set(plan.uuid, { ...plan, children: [], depth: 0 });
  }
  const roots: PlanTreeNode[] = [];
  for (const node of byUuid.values()) {
    const parent = byUuid.get(node.parent_plan_uuid || '');
    // A cycle anywhere above this node has no root. Detach that link so the
    // whole component remains visible alongside unrelated valid trees.
    const seen = new Set([node.uuid]);
    let cursor = parent;
    while (cursor && !seen.has(cursor.uuid)) {
      seen.add(cursor.uuid);
      cursor = byUuid.get(cursor.parent_plan_uuid || '');
    }
    if (parent && !cursor) parent.children.push(node);
    else roots.push(node);
  }
  const depth = (node: PlanTreeNode, level: number, seen: Set<string>): void => {
    node.depth = level;
    node.children.sort((a, b) => a.name.localeCompare(b.name));
    for (const child of node.children) {
      if (seen.has(child.uuid)) continue;
      seen.add(child.uuid);
      depth(child, level + 1, seen);
    }
  };
  return roots
    .sort((a, b) => a.name.localeCompare(b.name))
    .map((root) => { depth(root, 0, new Set([root.uuid])); return root; });
}

export function flattenPlanTree(roots: PlanTreeNode[] | null | undefined, expandedUuids: Set<string> | null = null): PlanTreeNode[] {
  const rows: PlanTreeNode[] = [];
  const seen = new Set<string>();
  const visit = (node: PlanTreeNode) => {
    if (seen.has(node.uuid)) return;
    seen.add(node.uuid);
    rows.push(node);
    if (!expandedUuids || expandedUuids.has(node.uuid)) node.children.forEach(visit);
  };
  (roots || []).forEach(visit);
  return rows;
}

/**
 * Fit an uploaded background image into a valid plan canvas: the long side
 * targets 2000 px while aspect ratio is preserved and both sides respect the
 * backend CHECK bounds (width 400-4000, height 300-4000). Returns null for
 * aspect ratios that cannot satisfy both constraints.
 */
export function floorPlanCanvasFromImage(width: number, height: number): FloorPlanCanvasSize | null {
  if (!Number.isFinite(width) || !Number.isFinite(height) ||
    !(width > 0) || !(height > 0)) return null;
  const scale = 2000 / Math.max(width, height);
  const lower = Math.max(400 / width, 300 / height);
  const upper = Math.min(4000 / width, 4000 / height);
  if (!Number.isFinite(lower) || !Number.isFinite(upper) || lower > upper) return null;
  const fitted = Math.max(lower, Math.min(upper, scale));
  return {
    canvas_width: Math.round(Math.min(4000, Math.max(400, width * fitted))),
    canvas_height: Math.round(Math.min(4000, Math.max(300, height * fitted))),
  };
}

/**
 * Coverage wedges are illustrative cones derived from the stored placement:
 * FOV clamped to the API's 1-180° range, rotation to -180-180°. Missing or
 * corrupt values fall back to the schema defaults.
 */
export function normalizeCoverage(placement?: PlanCoverageInput | null): { fov: number; rotation: number } {
  return {
    fov: Number.isFinite(placement?.fov)
      ? Math.min(180, Math.max(1, placement!.fov!)) : 65,
    rotation: Number.isFinite(placement?.rotation)
      ? Math.min(180, Math.max(-180, placement!.rotation!)) : 0,
  };
}

/**
 * SVG path for a coverage sector centered on the origin, opening along +x so
 * a rotate(rotation) transform aims the centerline. Endpoints are rounded to
 * three decimals so 180° boundaries never emit degenerate float noise.
 */
export function coverageWedgePath(fov: number, radius: number = 55): string {
  const safeRadius = Number.isFinite(radius) && radius > 0 ? radius : 55;
  const { fov: degrees } = normalizeCoverage({ fov });
  const halfAngle = (degrees * Math.PI) / 360;
  const format = (value: number) => {
    const fixed = value.toFixed(3);
    return fixed === '-0.000' ? '0.000' : fixed;
  };
  const x = format(safeRadius * Math.cos(halfAngle));
  const y = format(safeRadius * Math.sin(halfAngle));
  return `M 0 0 L ${x} -${y} A ${safeRadius} ${safeRadius} 0 0 1 ${x} ${y} Z`;
}

export function floorPlanPayload(plan: FloorPlanPayloadSource, cameras: readonly FloorPlanCamera[] | null | undefined) {
  return {
    name: plan.name,
    location_uuid: plan.location_uuid || null,
    parent_plan_uuid: plan.parent_plan_uuid || null,
    parent_x: Number.isFinite(plan.parent_x) ? plan.parent_x : 0.5,
    parent_y: Number.isFinite(plan.parent_y) ? plan.parent_y : 0.5,
    canvas_width: plan.canvas_width,
    canvas_height: plan.canvas_height,
    revision: plan.revision,
    cameras: (cameras || []).map((camera) => {
      const coverage = normalizeCoverage(camera);
      return {
        camera_uuid: camera.camera_uuid,
        x: Math.max(0, Math.min(1, camera.x)),
        y: Math.max(0, Math.min(1, camera.y)),
        rotation: coverage.rotation,
        fov: coverage.fov,
      };
    }),
  };
}
