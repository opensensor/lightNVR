import { createMseQueue } from '../js/components/preact/live/mseQueue.ts';

test('MSE appends immediately when idle and drains a burst over 2 MiB in order', () => {
  const written = [];
  const source = {
    updating: false,
    appendBuffer: data => written.push(new Uint8Array(data).slice()),
  };
  const queue = createMseQueue(source);
  queue.append(Uint8Array.of(1).buffer);
  source.updating = true;
  queue.append(Uint8Array.of(2).buffer);
  queue.append(new ArrayBuffer(2 * 1024 * 1024));
  queue.append(Uint8Array.of(3).buffer);
  queue.flush();
  expect(written).toHaveLength(1);
  source.updating = false;
  queue.flush();
  queue.flush();
  expect(written).toHaveLength(2);
  expect(written[1]).toHaveLength(2 * 1024 * 1024 + 2);
  expect(written[1][0]).toBe(2);
  expect(written[1].at(-1)).toBe(3);
});

test('a stalled MSE source limits the total queued bytes per tile', () => {
  const source = { updating: true, appendBuffer: jest.fn() };
  const queue = createMseQueue(source);
  queue.append(new ArrayBuffer(8 * 1024 * 1024));
  expect(() => queue.append(new ArrayBuffer(1))).toThrow(RangeError);
  expect(source.appendBuffer).not.toHaveBeenCalled();
});
