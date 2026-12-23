// Bound queued media per tile if a decoder stalls. Normal unblocked frames
// go straight to SourceBuffer without allocating a staging buffer.
const MAX_PENDING_BYTES = 8 * 1024 * 1024;

export function createMseQueue(source: Pick<SourceBuffer, 'updating' | 'appendBuffer'>) {
  let pending = new Uint8Array(0);
  let length = 0;

  function flush() {
    if (!length || source.updating) return;
    source.appendBuffer(pending.subarray(0, length));
    length = 0;
  }

  function append(data: ArrayBuffer) {
    if (!source.updating && !length) {
      source.appendBuffer(data);
      return;
    }
    const required = length + data.byteLength;
    if (required > MAX_PENDING_BYTES) throw new RangeError('MSE queue limit exceeded');
    if (required > pending.length) {
      const capacity = Math.min(MAX_PENDING_BYTES, Math.max(required, pending.length * 2));
      const next = new Uint8Array(capacity);
      next.set(pending.subarray(0, length));
      pending = next;
    }
    pending.set(new Uint8Array(data), length);
    length = required;
  }

  return { append, flush };
}
