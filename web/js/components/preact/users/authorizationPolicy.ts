import type {
  AccessScopeType,
  AuthorizationAction,
  AuthorizationActionGroup,
  CameraSelector,
  DraftGrant,
  DraftScheduleWindow,
  PolicyDraft,
  UserPolicyResponse,
} from '../../../types/users.ts';

export const ALL_CAMERAS_SELECTOR: CameraSelector = {
  version: 1,
  expression: { op: 'all' },
};

let nextDraftGrantId = 1;

export const EMPTY_SCHEDULE_WINDOW: DraftScheduleWindow = { days: [1, 2, 3, 4, 5], start: '09:00', end: '17:00' };

export function createDraftGrant(roleUuid = '', scopeType: AccessScopeType = 'all'): DraftGrant {
  return {
    draftId: `grant-${nextDraftGrantId++}`,
    roleUuid,
    scopeType,
    selector: scopeType === 'selector' ? ALL_CAMERAS_SELECTOR : null,
    collectionUuid: '',
    selectorError: '',
    notBefore: '',
    notAfter: '',
    scheduleEnabled: false,
    scheduleTimezone: 'UTC',
    scheduleWindows: [{ ...EMPTY_SCHEDULE_WINDOW, days: [1, 2, 3, 4, 5] }],
  };
}

export function policyResponseToDraft(response: UserPolicyResponse | null | undefined): PolicyDraft {
  return {
    // Legacy principals are migrated server-side at startup. Treat an old or
    // incomplete response as policy so the editor cannot recreate legacy mode.
    mode: 'policy',
    policyVersion: Number(response?.policy_version || 0),
    grants: (response?.grants || []).map((grant) => {
      const base = createDraftGrant(grant.role_uuid, grant.scope?.type || 'all');
      const schedule = grant.schedule_json;
      return {
        ...base,
        persistedUuid: grant.uuid,
        selector: grant.scope?.type === 'selector'
          ? grant.scope.selector
          : null,
        collectionUuid: grant.scope?.type === 'collection'
          ? (grant.scope.collection_uuid || '')
          : '',
        notBefore: grant.not_before || '',
        notAfter: grant.not_after || '',
        scheduleEnabled: !!schedule,
        scheduleTimezone: schedule?.timezone || 'UTC',
        scheduleWindows: schedule?.windows?.length
          ? schedule.windows.map((window) => ({
            days: [...window.days],
            start: window.start,
            end: window.end,
          }))
          : [{ ...EMPTY_SCHEDULE_WINDOW, days: [1, 2, 3, 4, 5] }],
      };
    }),
  };
}

export function validatePolicyDraft(
  mode: string,
  grants: DraftGrant[] | null | undefined,
  roleUuids: Set<string> | null = null,
  collectionUuids: Set<string> | null = null
) {
  if (mode !== 'policy') return 'invalid_mode';
  const seen = new Set<string>();
  for (const grant of grants || []) {
    if (!grant.roleUuid || (roleUuids && !roleUuids.has(grant.roleUuid))) {
      return 'missing_role';
    }
    if (grant.scopeType !== 'all' && grant.scopeType !== 'selector' && grant.scopeType !== 'collection') {
      return 'invalid_scope';
    }
    if (grant.scopeType === 'selector' && (!grant.selector || grant.selectorError)) {
      return 'invalid_selector';
    }
    if (grant.scopeType === 'collection' &&
        (!grant.collectionUuid || (collectionUuids && !collectionUuids.has(grant.collectionUuid)))) {
      return 'missing_collection';
    }
    const scopeKey = grant.scopeType === 'selector'
      ? JSON.stringify(grant.selector)
      : (grant.scopeType === 'collection' ? grant.collectionUuid : '');
    const key = `${grant.roleUuid}\n${grant.scopeType}\n${scopeKey}`;
    if (seen.has(key)) return 'duplicate_grant';
    if (!windowAreConsistent(grant)) return 'invalid_window';
    if (grant.scheduleEnabled && !scheduleIsValid(grant)) return 'invalid_schedule';
    seen.add(key);
  }
  return '';
}

const ISO_UTC = /^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z$/;

function windowAreConsistent(grant: DraftGrant): boolean {
  if (grant.notBefore && !ISO_UTC.test(grant.notBefore)) return false;
  if (grant.notAfter && !ISO_UTC.test(grant.notAfter)) return false;
  if (grant.notBefore && grant.notAfter && grant.notBefore >= grant.notAfter) return false;
  return true;
}

function scheduleIsValid(grant: DraftGrant): boolean {
  if (!grant.scheduleTimezone.trim() || grant.scheduleWindows.length === 0) {
    return false;
  }
  const time = /^([01][0-9]|2[0-3]):[0-5][0-9]$/;
  for (const window of grant.scheduleWindows) {
    if (!Array.isArray(window.days) || window.days.length === 0) return false;
    if (!time.test(window.start) || !time.test(window.end)) return false;
    if (window.start === window.end) return false;
  }
  return true;
}

export function buildPolicyPayload(mode: string, grants: DraftGrant[] | null | undefined, policyVersion: number) {
  return {
    expected_policy_version: policyVersion,
    mode,
    grants: (grants || []).map((grant) => ({
      role_uuid: grant.roleUuid,
      scope: grant.scopeType === 'selector'
        ? { type: 'selector', selector: grant.selector }
        : (grant.scopeType === 'collection'
          ? { type: 'collection', collection_uuid: grant.collectionUuid }
          : { type: 'all' }),
      ...(grant.notBefore ? { not_before: grant.notBefore } : {}),
      ...(grant.notAfter ? { not_after: grant.notAfter } : {}),
      ...(grant.scheduleEnabled
        ? {
            schedule_json: {
              version: 1 as const,
              timezone: grant.scheduleTimezone.trim() || 'UTC',
              windows: grant.scheduleWindows.map((window) => ({
                days: window.days,
                start: window.start,
                end: window.end,
              })),
            },
          }
        : {}),
    })),
  };
}

export function groupActionsByCategory(actions: AuthorizationAction[] = []): AuthorizationActionGroup[] {
  const grouped = new Map<string, AuthorizationAction[]>();
  for (const action of actions) {
    const category = action.category || 'Other';
    if (!grouped.has(category)) grouped.set(category, []);
    grouped.get(category)!.push(action);
  }
  return [...grouped.entries()].map(([category, items]) => ({ category, actions: items }));
}

export function roleHasDestructiveActions(roleActions: string[] = [], actionCatalog: AuthorizationAction[] = []) {
  const destructive = new Set<string>(
    actionCatalog.filter((action) => action.destructive).map((action) => action.key)
  );
  return roleActions.some((key) => destructive.has(key));
}

export function actionRequiresCamera(actionKey: string, actionCatalog: AuthorizationAction[] = []) {
  return actionCatalog.find((action) => action.key === actionKey)?.camera_scoped === true;
}

// The action catalog is authored ahead of endpoint coverage: a role may include
// an action that no handler consults yet. The server reports that per action so
// the UI can say so instead of implying a boundary that is not applied. Treat a
// missing flag as enforced so an older server does not paint every action as a
// gap.
export function actionIsEnforced(action: Pick<AuthorizationAction, 'enforced'> | null | undefined) {
  return action?.enforced !== false;
}

export function unenforcedActionKeys(roleActions: string[] | null | undefined = [], actionCatalog: AuthorizationAction[] = []) {
  const unenforced = new Set<string>(
    actionCatalog.filter((action) => !actionIsEnforced(action)).map((action) => action.key)
  );
  return (roleActions || []).filter((key) => unenforced.has(key));
}
