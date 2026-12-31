/**
 * Webhook destination outage parity with the broker-outage A5 scenario from
 * observationsReliability.api.spec.ts: detection events routed to a webhook
 * destination whose receiver is down are held in the durable outbox, retried
 * while the receiver answers 5xx, and delivered — with the SAME event IDs —
 * once the receiver recovers.
 *
 * The webhook destination is seeded directly into the fixture database
 * because the public API does not yet expose webhook destinations (G3D).
 * The worker reloads managed destinations on process start, so the server is
 * SIGKILLed and relaunched after seeding (same pattern as the A5 relaunch).
 * The webhook secret column is left empty, which the delivery path treats as
 * "no secret"; the HMAC signature is still emitted (with an empty key).
 */
import {createHmac, randomUUID} from 'node:crypto';
import {createServer, type Server as HttpServer} from 'node:http';
import type {AddressInfo} from 'node:net';
import {reservePort} from './fixture-server.mjs';
import {test, expect, ok, admin, cameraScope, type Server} from './permissionCases';
import {sql} from './fixtures/observations/seed';

test.skip(process.env.LIGHTNVR_CONTRACT_MQTT !== '1', 'Requires the explicitly MQTT-enabled contract build (enabled in CI).');

const EVENT_TYPE = 'io.lightnvr.detection.object.v1';

interface ReceivedRequest {
  headers: Record<string, string | string[] | undefined>;
  body: Buffer;
}

function startReceiver(port: number) {
  const received: ReceivedRequest[] = [];
  let status = 503;
  const server = createServer((req, response) => {
    const chunks: Buffer[] = [];
    req.on('data', (chunk) => chunks.push(chunk));
    req.on('end', () => {
      received.push({headers: req.headers, body: Buffer.concat(chunks)});
      response.writeHead(status, {'Content-Type': 'application/json', 'Content-Length': '2'});
      response.end(status === 200 ? 'ok' : 'no');
    });
  });
  return new Promise<{port: number; received: ReceivedRequest[]; setStatus: (s: number) => void; close: () => Promise<void>}>((resolve, reject) => {
    server.once('error', reject);
    server.listen(port, '127.0.0.1', () => {
      resolve({
        port,
        received,
        setStatus: (s: number) => { status = s; },
        close: () => new Promise<void>((done) => server.close(() => done())),
      });
    });
  });
}

const outboxRows = (server: Server, destination: string) =>
  sql(server,
      'SELECT event_id, state, attempt_count FROM event_outbox WHERE destination = ? ORDER BY id',
      [destination]);

test('A5-parity: webhook receiver outage holds events, then delivers them with stable IDs after recovery', async ({server}) => {
  test.setTimeout(180000);
  const reservation = await reservePort();
  const port = reservation.port;
  await reservation.release(); // nothing listens: the receiver is down

  const uuid = randomUUID();
  const destination = `webhook:${uuid}`;
  sql(server,
      'INSERT INTO event_destinations (uuid, name, description, enabled, destination_type, \
       webhook_url, webhook_secret, webhook_timeout_ms, webhook_allow_private, webhook_allow_insecure_http) \
       VALUES (?, ?, ?, 1, ?, ?, \'\', ?, 1, 1)',
      [uuid, 'contract webhook outage', 'webhook outage fixture', 'webhook', `http://127.0.0.1:${port}/hook`, 5000]);

  // The delivery worker reloads managed destinations at process start.
  await server.kill('SIGKILL');
  await server.relaunch();

  await ok(server, '/api/event-routes', admin, 'POST', {
    name: 'contract webhook outage route',
    destination,
    event_types: [EVENT_TYPE],
    camera_scope: cameraScope(server.cameras.A.camera_uuid),
  });
  await ok(server, '/api/motion/trigger', admin, 'POST', {stream: 'A', action: 'start', objects: [{label: 'contract-person', confidence: 0.9}]});

  // The receiver is down: events are enqueued but must not be delivered.
  await expect.poll(() => outboxRows(server, destination).length, {timeout: 30000}).toBeGreaterThan(0);
  const held = outboxRows(server, destination);
  const eventIds = held.map(row => String(row.event_id));
  expect(eventIds.length).toBeGreaterThan(0);
  for (const row of held) expect(row.state).toBe('pending');
  // Retries while the receiver is down must not dead-letter or duplicate rows.
  await expect.poll(() => outboxRows(server, destination).every(row => row.state === 'pending'), {timeout: 15000, intervals: [500]}).toBe(true);
  expect(outboxRows(server, destination).map(row => String(row.event_id))).toEqual(eventIds);

  // Receiver comes up answering 503: delivery is attempted but refused;
  // rows stay pending with growing attempt_count and the same IDs.
  const receiver = await startReceiver(port);
  try {
    await expect.poll(() => receiver.received.length, {timeout: 45000, intervals: [1000]}).toBeGreaterThan(0);
    await expect.poll(() => outboxRows(server, destination).some(row => Number(row.attempt_count) >= 1),
                      {timeout: 45000, intervals: [1000]}).toBe(true);
    expect(outboxRows(server, destination).every(row => row.state === 'pending')).toBe(true);
    expect(outboxRows(server, destination).map(row => String(row.event_id))).toEqual(eventIds);

    // Receiver recovers: every held event is delivered under its original id.
    receiver.setStatus(200);
    await expect.poll(() => outboxRows(server, destination).every(row => row.state === 'delivered'),
                      {timeout: 60000, intervals: [1000]}).toBe(true);
    expect(outboxRows(server, destination).map(row => String(row.event_id))).toEqual(eventIds);

    // Signature: HMAC-SHA256("", "<t>.<body>") over the exact received bytes.
    expect(receiver.received.length).toBeGreaterThan(0);
    for (const request of receiver.received) {
      const signature = String(request.headers['x-lightnvr-signature'] ?? '');
      const match = /^t=(\d+),v1=([0-9a-f]{64})$/.exec(signature);
      expect(match, `signature header shape: ${signature}`).not.toBeNull();
      const expected = createHmac('sha256', '').update(`${match![1]}.${request.body.toString('utf8')}`).digest('hex');
      expect(match![2]).toBe(expected);
      expect(String(request.headers['x-lightnvr-event-id'])).toBeTruthy();
      expect(eventIds).toContain(String(request.headers['x-lightnvr-event-id']));
    }
  } finally {
    await receiver.close();
  }
});
