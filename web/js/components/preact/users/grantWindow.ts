/** ISO-8601 (UTC) helpers for the grant validity window. */

/** "2026-12-31T18:27:44Z" -> "2026-12-31T18:27" (value for <input type="datetime-local">) */
export function isoToDatetimeLocal(iso: string): string {
  const match = /^(\d{4}-\d{2}-\d{2}T\d{2}:\d{2})(:\d{2})?Z$/.exec(iso || '');
  return match?.[1] ?? '';
}

/** "2026-12-31T18:27" -> "2026-12-31T18:27:00Z" (what the API stores) */
export function datetimeLocalToIso(value: string): string {
  if (!/^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}$/.test(value)) return '';
  return `${value}:00Z`;
}

/** "2026-12-31T18:27:44Z" -> "2026-12-31 18:27 UTC" */
export function formatIsoUtc(iso: string): string {
  const match = /^(\d{4})-(\d{2})-(\d{2})T(\d{2}):(\d{2})/.exec(iso || '');
  if (!match) return iso;
  return `${match[1]}-${match[2]}-${match[3]} ${match[4]}:${match[5]} UTC`;
}

/** Weekday keys, index 0 = Sunday (matches the server's days array). */
export const DAY_KEYS = [
  'events.schedule.sunday',
  'events.schedule.monday',
  'events.schedule.tuesday',
  'events.schedule.wednesday',
  'events.schedule.thursday',
  'events.schedule.friday',
  'events.schedule.saturday',
];
