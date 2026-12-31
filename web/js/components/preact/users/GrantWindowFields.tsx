import { DAY_KEYS, datetimeLocalToIso, isoToDatetimeLocal } from './grantWindow.ts';
import type { DraftGrant, DraftScheduleWindow } from '../../../types/users.ts';
import type { Translate } from '../../../types/users.ts';

const fieldClasses = 'w-full rounded-md border border-input bg-background px-3 py-2 text-sm text-foreground focus:outline-none focus:ring-2 focus:ring-[hsl(var(--primary))]';

const DEFAULT_WINDOW: DraftScheduleWindow = { days: [1, 2, 3, 4, 5], start: '09:00', end: '17:00' };

interface GrantWindowFieldsProps {
  grant: DraftGrant;
  onChange: (changes: Partial<DraftGrant>) => void;
  t: Translate;
  idPrefix: string;
}

/**
 * Shared editor for a grant's optional validity window: an expiry/activation
 * timestamp and an optional weekly schedule ("only on schedule").
 */
export function GrantWindowFields({ grant, onChange, t, idPrefix }: GrantWindowFieldsProps) {
  const toggleDay = (index: number, day: number) => {
    const current = grant.scheduleWindows[index];
    if (!current) return;
    const has = current.days.includes(day);
    const days = has ? current.days.filter((d) => d !== day) : [...current.days, day].sort((a, b) => a - b);
    const windows = grant.scheduleWindows.slice();
    windows[index] = { ...current, days };
    onChange({ scheduleWindows: windows });
  };
  const changeWindow = (index: number, changes: Partial<DraftScheduleWindow>) => {
    const windows = grant.scheduleWindows.slice();
    const current = windows[index];
    if (!current) return;
    windows[index] = { ...current, ...changes };
    onChange({ scheduleWindows: windows });
  };
  const addWindow = () => {
    onChange({ scheduleWindows: [...grant.scheduleWindows, { days: [1, 2, 3, 4, 5], start: '09:00', end: '17:00' }] });
  };
  const removeWindow = (index: number) => {
    onChange({ scheduleWindows: grant.scheduleWindows.filter((_, i) => i !== index) });
  };

  return (
    <div className="mt-4 grid gap-3 sm:grid-cols-2">
      <label className="text-sm font-medium" htmlFor={`${idPrefix}-not-before`}>
        {t('access.grant.notBefore')}
        <input
          id={`${idPrefix}-not-before`}
          type="datetime-local"
          className={`${fieldClasses} mt-1`}
          value={isoToDatetimeLocal(grant.notBefore)}
          onInput={(event) => onChange({ notBefore: datetimeLocalToIso((event.currentTarget as HTMLInputElement).value) })}
        />
      </label>
      <label className="text-sm font-medium" htmlFor={`${idPrefix}-not-after`}>
        {t('access.grant.expires')}
        <input
          id={`${idPrefix}-not-after`}
          type="datetime-local"
          className={`${fieldClasses} mt-1`}
          value={isoToDatetimeLocal(grant.notAfter)}
          onInput={(event) => onChange({ notAfter: datetimeLocalToIso((event.currentTarget as HTMLInputElement).value) })}
        />
      </label>
      <div className="sm:col-span-2">
        <label className="flex items-center gap-2 text-sm font-medium">
          <input
            type="checkbox"
            checked={grant.scheduleEnabled}
            onChange={(event) => onChange({ scheduleEnabled: (event.currentTarget as HTMLInputElement).checked })}
          />
          {t('access.grant.scheduleOnly')}
        </label>
        {grant.scheduleEnabled && (
          <div className="mt-2 rounded-md border border-border p-3">
            <label className="block text-xs font-medium text-muted-foreground" htmlFor={`${idPrefix}-timezone`}>
              {t('events.schedule.timezone')}
              <input
                id={`${idPrefix}-timezone`}
                type="text"
                className={`${fieldClasses} mt-1`}
                value={grant.scheduleTimezone}
                onInput={(event) => onChange({ scheduleTimezone: (event.currentTarget as HTMLInputElement).value })}
              />
            </label>
            <div className="mt-2 space-y-3">
              {grant.scheduleWindows.map((window, index) => (
                <div key={index} className="rounded border border-border p-2">
                  <div className="flex items-center justify-between gap-2">
                    <span className="text-xs font-semibold text-muted-foreground">
                      {t('events.schedule.windowNumber', { number: index + 1 })}
                    </span>
                    {grant.scheduleWindows.length > 1 && (
                      <button type="button" className="text-xs text-[hsl(var(--danger))] hover:underline" onClick={() => removeWindow(index)}>
                        {t('access.grant.removeWindow')}
                      </button>
                    )}
                  </div>
                  <div className="mt-1 flex flex-wrap gap-1">
                    {DAY_KEYS.map((dayKey, day) => (
                      <button
                        key={day}
                        type="button"
                        aria-pressed={window.days.includes(day)}
                        className={`rounded border px-2 py-1 text-xs ${window.days.includes(day) ? 'border-[hsl(var(--primary))] bg-[hsl(var(--primary))] text-primary-foreground' : 'border-border text-muted-foreground'}`}
                        onClick={() => toggleDay(index, day)}
                      >
                        {t(dayKey)}
                      </button>
                    ))}
                  </div>
                  <div className="mt-2 grid grid-cols-2 gap-2">
                    <label className="text-xs font-medium text-muted-foreground">
                      {t('events.schedule.start')}
                      <input type="time" className={`${fieldClasses} mt-1`} value={window.start} onInput={(event) => changeWindow(index, { start: (event.currentTarget as HTMLInputElement).value })} />
                    </label>
                    <label className="text-xs font-medium text-muted-foreground">
                      {t('events.schedule.end')}
                      <input type="time" className={`${fieldClasses} mt-1`} value={window.end} onInput={(event) => changeWindow(index, { end: (event.currentTarget as HTMLInputElement).value })} />
                    </label>
                  </div>
                </div>
              ))}
              <button type="button" className="btn-secondary text-sm" onClick={addWindow}>{t('access.grant.addWindow')}</button>
            </div>
          </div>
        )}
      </div>
    </div>
  );
}

/** Expiry/schedule badges shown on grant rows. */
export function GrantWindowBadges({ grant, t }: { grant: DraftGrant; t: Translate }) {
  return (
    <>
      {grant.notAfter && (
        <span className="inline-flex items-center rounded-full border border-amber-500/40 bg-amber-500/10 px-2 py-0.5 text-xs text-amber-700 dark:text-amber-300">
          {t('access.grant.expiresBadge', { date: grant.notAfter.replace('T', ' ').replace(/:\d{2}Z$/, ' UTC') })}
        </span>
      )}
      {grant.scheduleEnabled && (
        <span className="inline-flex items-center rounded-full border border-sky-500/40 bg-sky-500/10 px-2 py-0.5 text-xs text-sky-700 dark:text-sky-300">
          {t('access.grant.scheduleBadge')}
        </span>
      )}
    </>
  );
}
