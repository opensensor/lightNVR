import {
  buildLiveLayoutPayload,
  buildLocationTree,
  buildPlanTree,
  buildRecentEventsRequests,
  cameraUuidsForLiveLayout,
  cameraUuidsForLocation,
  cameraUuidScopeKey,
  filterLiveNavigatorInventory,
  filterLiveOperatorStreams,
  flattenLocationTree,
  flattenPlanTree,
  clusterFloorPlanCameras,
  coverageWedgePath,
  floorPlanCanvasFromImage,
  floorPlanPayload,
  normalizeCoverage,
  planAncestors,
  planDescendantUuids,
  planUuidScopeKey,
} from '../js/components/preact/live/liveOperator.ts';

const locations = [
  { uuid: 'campus', parent_uuid: null, name: 'Campus', type: 'site', sort_order: 0 },
  { uuid: 'building', parent_uuid: 'campus', name: 'New Building', type: 'building', sort_order: 0 },
  { uuid: 'floor', parent_uuid: 'building', name: 'Floor 2', type: 'floor', sort_order: 0 },
];
const streams = [
  { camera_uuid: 'camera-a', name: 'Lobby', location_uuid: 'building', availability: 'live' },
  { camera_uuid: 'camera-b', name: 'Hall', location_uuid: 'floor', availability: 'offline' },
];

describe('Live operator navigator model', () => {
  test('uses camera membership rather than Set identity for effect dependencies', () => {
    expect(cameraUuidScopeKey(new Set(['camera-b', 'camera-a']))).toBe(
      cameraUuidScopeKey(new Set(['camera-a', 'camera-b'])));
    expect(cameraUuidScopeKey(new Set(['camera-a', 'camera-c']))).not.toBe(
      cameraUuidScopeKey(new Set(['camera-a', 'camera-b'])));
  });

  test('aggregates nested location counts and scopes descendant cameras', () => {
    const tree = buildLocationTree(locations, streams);
    expect(tree[0]).toMatchObject({ uuid: 'campus', total: 2, live: 1 });
    expect(flattenLocationTree(tree).map((row) => row.uuid)).toEqual([
      'campus', 'building', 'floor',
    ]);
    expect([...cameraUuidsForLocation(locations, streams, 'building')]).toEqual([
      'camera-a', 'camera-b',
    ]);
  });

  test('defaults layouts and stream filters to cameras live now', () => {
    const scoped = cameraUuidsForLocation(locations, streams, 'campus');
    expect(filterLiveOperatorStreams(streams, scoped, 'live')).toEqual([streams[0]]);
    expect(buildLiveLayoutPayload({
      name: ' Desk ', columns: 2, rows: 1, streams,
    })).toEqual({
      name: 'Desk',
      is_shared: false,
      location_uuid: null,
      availability: 'live',
      columns: 2,
      rows: 1,
      camera_slots: [
        { camera_uuid: 'camera-a' },
        { camera_uuid: 'camera-b' },
      ],
    });
  });

  test('keeps disabled cameras in Navigator inventory but removes deleted cameras', () => {
    const inventory = filterLiveNavigatorInventory([
      ...streams,
      { camera_uuid: 'camera-disabled', availability: 'disabled' },
      { camera_uuid: 'camera-deleted', availability: 'offline', is_deleted: true },
    ]);
    expect(inventory.map((stream) => stream.camera_uuid)).toEqual([
      'camera-a', 'camera-b', 'camera-disabled',
    ]);
    expect(filterLiveNavigatorInventory(inventory, new Set(['camera-b'])))
      .toEqual([streams[1]]);
  });

  test('uses the saved layout camera slots as an exact, stable scope', () => {
    expect(cameraUuidsForLiveLayout({ camera_slots: [
      { camera_uuid: 'camera-b' },
      { camera_uuid: 'camera-a' },
      { camera_uuid: 'camera-b' },
      {},
    ] })).toEqual(['camera-b', 'camera-a']);
  });

  test('chunks recent event requests at the server selector limit', () => {
    const requests = buildRecentEventsRequests(
      Array.from({ length: 65 }, (_, index) => `camera-${index}`), 10_000,
    );
    expect(requests).toHaveLength(2);
    expect(requests[0]).toMatchObject({
      selector: { version: 1, expression: { op: 'camera_uuid' } },
      start_time: 6_400,
      end_time: 10_000,
      limit: 20,
      include_summary: false,
    });
    expect(requests[0].selector.expression.values).toHaveLength(64);
    expect(requests[1].selector.expression.values).toHaveLength(1);
  });

  test('clusters dense floor-plan markers only at overview zoom', () => {
    const cameras = Array.from({ length: 30 }, (_, index) => ({
      camera_uuid: `camera-${index}`,
      x: 0.1 + (index % 3) * 0.005,
      y: 0.2 + (index % 2) * 0.005,
    }));
    const overview = clusterFloorPlanCameras(cameras, 1);
    expect(overview.some((marker) => marker.kind === 'cluster')).toBe(true);
    expect(overview.reduce((count, marker) =>
      count + (marker.kind === 'cluster' ? marker.count : 1), 0)).toBe(30);
    expect(clusterFloorPlanCameras(cameras, 2)).toHaveLength(30);
  });

  test('sizes the plan canvas from the uploaded background aspect ratio', () => {
    expect(floorPlanCanvasFromImage(4000, 1600))
      .toEqual({ canvas_width: 2000, canvas_height: 800 });
    expect(floorPlanCanvasFromImage(640, 480))
      .toEqual({ canvas_width: 2000, canvas_height: 1500 });
    const tiny = floorPlanCanvasFromImage(300, 150);
    expect(tiny.canvas_width).toBeGreaterThanOrEqual(400);
    expect(tiny.canvas_height).toBeGreaterThanOrEqual(300);
    const huge = floorPlanCanvasFromImage(900000, 900000);
    expect(huge.canvas_width).toBeLessThanOrEqual(4000);
    expect(huge.canvas_height).toBeLessThanOrEqual(4000);
    expect(floorPlanCanvasFromImage(1000, 50)).toBeNull();
    expect(floorPlanCanvasFromImage(0, 100)).toBeNull();
    expect(floorPlanCanvasFromImage(Infinity, 100)).toBeNull();
    expect(floorPlanCanvasFromImage(Number.MIN_VALUE, 100)).toBeNull();
  });

  test('normalizes coverage to the API ranges before rendering', () => {
    expect(normalizeCoverage({ fov: 0, rotation: 940 }))
      .toEqual({ fov: 1, rotation: 180 });
    expect(normalizeCoverage({ fov: 180.4, rotation: -181 }))
      .toEqual({ fov: 180, rotation: -180 });
    expect(normalizeCoverage({ fov: 65.5, rotation: -179.9 }))
      .toEqual({ fov: 65.5, rotation: -179.9 });
    expect(normalizeCoverage({ fov: NaN, rotation: undefined }))
      .toEqual({ fov: 65, rotation: 0 });
    expect(normalizeCoverage(null)).toEqual({ fov: 65, rotation: 0 });
  });

  test('builds valid wedge sectors for representative field-of-view angles', () => {
    const endpoints = (path) => [...path.matchAll(/(-?\d+\.\d{3}) (-?\d+\.\d{3})/g)]
      .map(([, x, y]) => ({ x: Number(x), y: Number(y) }));
    for (const degrees of [1, 10, 65, 90, 179, 180]) {
      const path = coverageWedgePath(degrees);
      expect(path).not.toMatch(/NaN|Infinity/);
      expect(path).toMatch(/^M 0 0 L /);
      expect(path).toMatch(/ A 55 55 0 0 1 /);
      const points = endpoints(path);
      expect(points).toHaveLength(2);
      for (const point of points) {
        expect(Math.hypot(point.x, point.y)).toBeCloseTo(55, 2);
      }
      const measured = 2 * Math.atan2(points[1].y, points[1].x) * 180 / Math.PI;
      expect(measured).toBeCloseTo(degrees, 1);
      expect(points[0].y).toBeCloseTo(-points[1].y, 3);
    }
  });

  test('clamps corrupt coverage before drawing wedges', () => {
    expect(coverageWedgePath(0)).toEqual(coverageWedgePath(1));
    expect(coverageWedgePath(1000)).toEqual(coverageWedgePath(180));
    expect(coverageWedgePath(NaN)).toEqual(coverageWedgePath(65));
    expect(coverageWedgePath(65, 0)).toEqual(coverageWedgePath(65));
    expect(coverageWedgePath(42, 10)).toContain('A 10 10 0 0 1');
  });

  test('normalizes floor-plan updates without losing camera identity', () => {
    expect(floorPlanPayload({
      name: 'Building', canvas_width: 1200, canvas_height: 800, revision: 3,
    }, [{ camera_uuid: 'camera-a', x: -1, y: 2, rotation: 220, fov: 0 }]))
      .toMatchObject({
        name: 'Building', revision: 3,
        cameras: [{ camera_uuid: 'camera-a', x: 0, y: 1, rotation: 180, fov: 1 }],
      });
  });

  test('builds a plan forest with depths and cycle-safe ancestors', () => {
    const plans = [
      { uuid: 'site', name: 'Site', parent_plan_uuid: null },
      { uuid: 'north', name: 'North wing', parent_plan_uuid: 'site' },
      { uuid: 'roof', name: 'Roof', parent_plan_uuid: 'north' },
      { uuid: 'annex', name: 'Annex', parent_plan_uuid: null },
    ];
    const tree = buildPlanTree(plans);
    expect(tree.map((node) => node.uuid)).toEqual(['annex', 'site']);
    expect(tree[1].children[0].depth).toBe(1);
    expect(tree[1].children[0].children[0].depth).toBe(2);
    expect(flattenPlanTree(tree).map((node) => node.uuid))
      .toEqual(['annex', 'site', 'north', 'roof']);
    expect(flattenPlanTree(tree, new Set(['site'])).map((node) => node.uuid))
      .toEqual(['annex', 'site', 'north']);
    expect([...planDescendantUuids(plans, 'site')]).toEqual(['site', 'north', 'roof']);
    expect(planAncestors(plans, 'roof')).toEqual(['site', 'north']);
    expect(planAncestors(plans, 'site')).toEqual([]);
    expect(planUuidScopeKey([{ uuid: 'b' }, { uuid: 'a' }])).toBe('a,b');
  });

  test('keeps orphaned or cyclic plans reachable from the root', () => {
    const orphans = buildPlanTree([
      { uuid: 'a', name: 'A', parent_plan_uuid: 'missing' },
      { uuid: 'b', name: 'B', parent_plan_uuid: null },
    ]);
    expect(orphans.map((node) => node.uuid)).toEqual(['a', 'b']);
    const cyclic = buildPlanTree([
      { uuid: 'x', name: 'X', parent_plan_uuid: 'y' },
      { uuid: 'y', name: 'Y', parent_plan_uuid: 'x' },
    ]);
    expect(cyclic.map((node) => node.uuid).sort()).toEqual(['x', 'y']);
    const mixed = buildPlanTree([
      { uuid: 'root', name: 'Root', parent_plan_uuid: null },
      { uuid: 'x', name: 'X', parent_plan_uuid: 'y' },
      { uuid: 'y', name: 'Y', parent_plan_uuid: 'x' },
      { uuid: 'z', name: 'Z', parent_plan_uuid: 'x' },
    ]);
    expect(flattenPlanTree(mixed).map((node) => node.uuid).sort())
      .toEqual(['root', 'x', 'y', 'z']);
    expect(planAncestors([
      { uuid: 'x', parent_plan_uuid: 'y' },
      { uuid: 'y', parent_plan_uuid: 'x' },
    ], 'x')).toEqual(['y']);
  });

  test('carries the parent link and marker defaults in plan payloads', () => {
    expect(floorPlanPayload({
      name: 'Floor', canvas_width: 1200, canvas_height: 800, revision: 1,
      parent_plan_uuid: 'site', parent_x: 0.2, parent_y: 0.3,
    }, []))
      .toMatchObject({ parent_plan_uuid: 'site', parent_x: 0.2, parent_y: 0.3 });
    expect(floorPlanPayload({
      name: 'Top', canvas_width: 1200, canvas_height: 800, revision: 1,
    }, [])).toMatchObject({ parent_plan_uuid: null, parent_x: 0.5, parent_y: 0.5 });
  });

  test('clamps payload coverage at the API bounds', () => {
    expect(floorPlanPayload({
      name: 'Building', canvas_width: 1200, canvas_height: 800, revision: 1,
    }, [{ camera_uuid: 'camera-a', x: 0.5, y: 0.5, rotation: -250, fov: 361 }]))
      .toMatchObject({
        cameras: [{ camera_uuid: 'camera-a', rotation: -180, fov: 180 }],
      });
    expect(floorPlanPayload({
      name: 'Building', canvas_width: 1200, canvas_height: 800, revision: 1,
    }, [{ camera_uuid: 'camera-b', x: 0.5, y: 0.5, rotation: NaN, fov: Infinity }]))
      .toMatchObject({
        cameras: [{ camera_uuid: 'camera-b', rotation: 0, fov: 65 }],
      });
  });
});
