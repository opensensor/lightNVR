import { useCallback, useEffect, useMemo, useState } from 'preact/hooks';
import { administrationJSON } from '../../../api/administration.ts';
import { listCameraCollections, listFleetLocations, listFleetTags } from '../../../api/fleet.ts';
import { useI18n } from '../../../i18n.ts';
import { showStatusMessage } from '../ToastContainer.tsx';
import { ConfirmDialog } from '../common/ModalDialog.tsx';
import { CollectionSelectorBuilder } from '../fleet/CollectionSelectorBuilder.tsx';
import { GrantWindowFields } from './GrantWindowFields.tsx';
import { ALL_CAMERAS_SELECTOR, createDraftGrant } from './authorizationPolicy.ts';
import { formatIsoUtc } from './grantWindow.ts';
import type {
  AccessCollection,
  AccessLocation,
  AccessScopeType,
  AccessTag,
  ApiRequestError,
  AuthorizationGroup,
  AuthorizationGroupListResponse,
  AdminGroupGrantWriteResponse,
  AdminGroupWriteResponse,
  AuthorizationRole,
  AuthorizationRolesResponse,
  AdminGroupGrant,
  AdminGroupMembersResponse,
  AdminGroupGrantsResponse,
  CameraSelector,
  DraftGrant,
} from '../../../types/users.ts';
import type { User } from '../../../types/core.ts';

const fieldClasses = 'w-full rounded-md border border-input bg-background px-3 py-2 text-sm text-foreground focus:outline-none focus:ring-2 focus:ring-[hsl(var(--primary))]';

interface GroupManagerModalProps {
  onClose: () => void;
  getAuthHeaders: () => Record<string, string>;
}

export function GroupManagerModal({ onClose, getAuthHeaders }: GroupManagerModalProps) {
  const { t } = useI18n();
  const [loading, setLoading] = useState(true);
  const [saving, setSaving] = useState(false);
  const [error, setError] = useState('');
  const [groups, setGroups] = useState<AuthorizationGroup[]>([]);
  const [selectedUuid, setSelectedUuid] = useState<string | null>(null);
  const [members, setMembers] = useState<AdminGroupMembersResponse['members']>([]);
  const [grants, setGrants] = useState<AdminGroupGrant[]>([]);
  const [roles, setRoles] = useState<AuthorizationRole[]>([]);
  const [users, setUsers] = useState<User[]>([]);
  const [collections, setCollections] = useState<AccessCollection[]>([]);
  const [locations, setLocations] = useState<AccessLocation[]>([]);
  const [tags, setTags] = useState<AccessTag[]>([]);
  const [name, setName] = useState('');
  const [description, setDescription] = useState('');
  const [isNew, setIsNew] = useState(false);
  const [pendingDelete, setPendingDelete] = useState<AuthorizationGroup | null>(null);
  const [grantDraft, setGrantDraft] = useState<DraftGrant | null>(null);

  const selected = useMemo(() => groups.find((group) => group.uuid === selectedUuid) || null, [groups, selectedUuid]);

  const load = useCallback(async (selectUuid?: string | null) => {
    setLoading(true);
    setError('');
    try {
      const [groupResponse, roleResponse, usersResponse, collectionResponse, locationResponse, tagResponse] = await Promise.all([
        administrationJSON<AuthorizationGroupListResponse>('/api/authorization/groups', { headers: getAuthHeaders(), cache: 'no-store' }),
        administrationJSON<AuthorizationRolesResponse>('/api/authorization/roles', { headers: getAuthHeaders(), cache: 'no-store' }),
        administrationJSON<{ users: User[] }>('/api/auth/users', { headers: getAuthHeaders(), cache: 'no-store' }),
        listCameraCollections({ headers: getAuthHeaders(), cache: 'no-store' }),
        listFleetLocations({ headers: getAuthHeaders(), cache: 'no-store' }),
        listFleetTags({ headers: getAuthHeaders(), cache: 'no-store' }),
      ]);
      const loaded = groupResponse.groups || [];
      setGroups(loaded);
      setRoles(roleResponse.roles || []);
      setUsers(usersResponse.users || []);
      setCollections((collectionResponse.collections || []).filter((collection: AccessCollection) => collection.shared));
      setLocations(locationResponse.locations || []);
      setTags(tagResponse.tags || []);
      const next = selectUuid !== undefined ? selectUuid : selectedUuid;
      const target = loaded.find((group) => group.uuid === next) || loaded[0] || null;
      setSelectedUuid(target?.uuid || null);
      if (target) {
        setName(target.name);
        setDescription(target.description || '');
        setIsNew(false);
        const [membersResponse, grantsResponse] = await Promise.all([
          administrationJSON<AdminGroupMembersResponse>(`/api/authorization/groups/${encodeURIComponent(target.uuid)}/members`, { headers: getAuthHeaders(), cache: 'no-store' }),
          administrationJSON<AdminGroupGrantsResponse>(`/api/authorization/groups/${encodeURIComponent(target.uuid)}/grants`, { headers: getAuthHeaders(), cache: 'no-store' }),
        ]);
        setMembers(membersResponse.members || []);
        setGrants(grantsResponse.grants || []);
      } else {
        setMembers([]);
        setGrants([]);
      }
    } catch (requestError) {
      setError((requestError as ApiRequestError).message);
    } finally {
      setLoading(false);
    }
  }, [getAuthHeaders, selectedUuid]);

  useEffect(() => { load(); /* eslint-disable-line react-hooks/exhaustive-deps */ }, []);

  const selectGroup = useCallback(async (uuid: string) => {
    setSelectedUuid(uuid);
    setIsNew(false);
    const group = groups.find((item) => item.uuid === uuid);
    setName(group?.name || '');
    setDescription(group?.description || '');
    setGrantDraft(null);
    try {
      const [membersResponse, grantsResponse] = await Promise.all([
        administrationJSON<AdminGroupMembersResponse>(`/api/authorization/groups/${encodeURIComponent(uuid)}/members`, { headers: getAuthHeaders(), cache: 'no-store' }),
        administrationJSON<AdminGroupGrantsResponse>(`/api/authorization/groups/${encodeURIComponent(uuid)}/grants`, { headers: getAuthHeaders(), cache: 'no-store' }),
      ]);
      setMembers(membersResponse.members || []);
      setGrants(grantsResponse.grants || []);
    } catch (requestError) {
      showStatusMessage((requestError as ApiRequestError).message, 'error', 8000);
    }
  }, [getAuthHeaders, groups]);

  const startNewGroup = useCallback(() => {
    setIsNew(true);
    setSelectedUuid(null);
    setName('');
    setDescription('');
    setMembers([]);
    setGrants([]);
    setGrantDraft(null);
  }, []);

  const saveGroup = async () => {
    const trimmed = name.trim();
    if (!trimmed) return;
    setSaving(true);
    try {
      if (isNew) {
        const response = await administrationJSON<AdminGroupWriteResponse>('/api/authorization/groups', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json', ...getAuthHeaders() },
          body: JSON.stringify({ name: trimmed, description: description.trim() }),
          timeout: 15000,
          retries: 0,
        });
        showStatusMessage(t('access.groups.created'), 'success');
        setSelectedUuid(response.group.uuid);
        setIsNew(false);
        await load(response.group.uuid);
      } else if (selected) {
        await administrationJSON<AdminGroupWriteResponse>(`/api/authorization/groups/${encodeURIComponent(selected.uuid)}`, {
          method: 'PUT',
          headers: { 'Content-Type': 'application/json', ...getAuthHeaders() },
          body: JSON.stringify({ name: trimmed, description: description.trim() }),
          timeout: 15000,
          retries: 0,
        });
        showStatusMessage(t('access.groups.updated'), 'success');
        await load(selected.uuid);
      }
    } catch (requestError) {
      showStatusMessage((requestError as ApiRequestError).message, 'error', 8000);
    } finally {
      setSaving(false);
    }
  };

  const deleteGroup = async () => {
    if (!selected) return;
    setSaving(true);
    try {
      await administrationJSON(`/api/authorization/groups/${encodeURIComponent(selected.uuid)}`, {
        method: 'DELETE',
        headers: { 'Content-Type': 'application/json', ...getAuthHeaders() },
        timeout: 15000,
        retries: 0,
      });
      showStatusMessage(t('access.groups.deleted'), 'success');
      setPendingDelete(null);
      setSelectedUuid(null);
      await load(null);
    } catch (requestError) {
      showStatusMessage((requestError as ApiRequestError).message, 'error', 8000);
    } finally {
      setSaving(false);
    }
  };

  const memberIds = useMemo(() => new Set(members.map((member) => member.user_id)), [members]);
  const addableUsers = useMemo(() => users.filter((user) => !memberIds.has(user.id)), [users, memberIds]);
  const [memberSelect, setMemberSelect] = useState<string>('');

  const addMember = async () => {
    const userId = Number(memberSelect);
    if (!selected || !Number.isFinite(userId) || userId < 1) return;
    setSaving(true);
    try {
      await administrationJSON(`/api/authorization/groups/${encodeURIComponent(selected.uuid)}/members`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json', ...getAuthHeaders() },
        body: JSON.stringify({ user_id: userId }),
        timeout: 15000,
        retries: 0,
      });
      setMemberSelect('');
      await load(selected.uuid);
    } catch (requestError) {
      showStatusMessage((requestError as ApiRequestError).message, 'error', 8000);
    } finally {
      setSaving(false);
    }
  };

  const removeMember = async (userId: number) => {
    if (!selected) return;
    setSaving(true);
    try {
      await administrationJSON(`/api/authorization/groups/${encodeURIComponent(selected.uuid)}/members/${userId}`, {
        method: 'DELETE',
        headers: { 'Content-Type': 'application/json', ...getAuthHeaders() },
        timeout: 15000,
        retries: 0,
      });
      await load(selected.uuid);
    } catch (requestError) {
      showStatusMessage((requestError as ApiRequestError).message, 'error', 8000);
    } finally {
      setSaving(false);
    }
  };

  const revokeGrant = async (grantUuid: string) => {
    if (!selected) return;
    setSaving(true);
    try {
      await administrationJSON(`/api/authorization/groups/${encodeURIComponent(selected.uuid)}/grants/${encodeURIComponent(grantUuid)}`, {
        method: 'DELETE',
        headers: { 'Content-Type': 'application/json', ...getAuthHeaders() },
        timeout: 15000,
        retries: 0,
      });
      await load(selected.uuid);
    } catch (requestError) {
      showStatusMessage((requestError as ApiRequestError).message, 'error', 8000);
    } finally {
      setSaving(false);
    }
  };

  const submitGrant = async () => {
    if (!selected || !grantDraft) return;
    if (!grantDraft.roleUuid) {
      showStatusMessage(t('access.policy.validation.missing_role'), 'error', 6000);
      return;
    }
    setSaving(true);
    try {
      const body: Record<string, unknown> = {
        role_uuid: grantDraft.roleUuid,
        scope_type: grantDraft.scopeType,
      };
      if (grantDraft.scopeType === 'selector') {
        body.selector = grantDraft.selector;
      } else if (grantDraft.scopeType === 'collection') {
        body.collection_uuid = grantDraft.collectionUuid;
      }
      if (grantDraft.notBefore) body.not_before = grantDraft.notBefore;
      if (grantDraft.notAfter) body.not_after = grantDraft.notAfter;
      if (grantDraft.scheduleEnabled) {
        body.schedule_json = {
          version: 1,
          timezone: grantDraft.scheduleTimezone.trim() || 'UTC',
          windows: grantDraft.scheduleWindows.map((window) => ({ days: window.days, start: window.start, end: window.end })),
        };
      }
      await administrationJSON<AdminGroupGrantWriteResponse>(`/api/authorization/groups/${encodeURIComponent(selected.uuid)}/grants`, {
        method: 'POST',
        headers: { 'Content-Type': 'application/json', ...getAuthHeaders() },
        body: JSON.stringify(body),
        timeout: 15000,
        retries: 0,
      });
      showStatusMessage(t('access.groups.grantAdded'), 'success');
      setGrantDraft(null);
      await load(selected.uuid);
    } catch (requestError) {
      showStatusMessage((requestError as ApiRequestError).message, 'error', 8000);
    } finally {
      setSaving(false);
    }
  };

  const updateGrantDraft = useCallback((changes: Partial<DraftGrant>) => {
    setGrantDraft((current) => (current ? { ...current, ...changes } : current));
  }, []);

  return (
    <div role="presentation" className="app-modal-overlay fixed inset-0 flex items-center justify-center bg-black/50 p-3" onClick={() => !saving && onClose()}>
      <section /* eslint-disable-line jsx-a11y/click-events-have-key-events, jsx-a11y/no-noninteractive-element-interactions -- only keeps clicks inside the dialog from reaching the backdrop */ role="dialog" aria-modal="true" aria-labelledby="group-manager-title" className="flex max-h-[94vh] w-full max-w-6xl flex-col overflow-hidden rounded-lg bg-card text-card-foreground shadow-xl" onClick={(event) => event.stopPropagation()}>
        <header className="flex items-start justify-between gap-4 border-b border-border p-5">
          <div>
            <h2 id="group-manager-title" className="text-xl font-bold">{t('access.groups.title')}</h2>
            <p className="mt-1 text-sm text-muted-foreground">{t('access.groups.description')}</p>
          </div>
          <button type="button" className="btn-secondary" onClick={onClose} disabled={saving}>{t('common.close')}</button>
        </header>

        {error && <div className="m-5 rounded-md badge-danger p-3">{error} <button type="button" className="ms-2 underline" onClick={() => load()}>{t('common.retry')}</button></div>}
        {loading && groups.length === 0 ? <div className="p-10 text-center">{t('common.loading')}</div> : (
          <div className="grid min-h-0 flex-1 md:grid-cols-[18rem_1fr]">
            <aside className="overflow-y-auto border-b border-border p-4 md:border-b-0 md:border-e">
              <button type="button" className="btn-primary mb-3 w-full" onClick={startNewGroup}>{t('access.groups.new')}</button>
              <div className="space-y-2">
                {groups.map((group) => (
                  <button
                    key={group.uuid}
                    type="button"
                    className={`w-full rounded-md border p-3 text-start ${selectedUuid === group.uuid && !isNew ? 'border-[hsl(var(--primary))] bg-[hsl(var(--primary)/0.1)]' : 'border-border hover:bg-muted'}`}
                    onClick={() => selectGroup(group.uuid)}
                  >
                    <span className="block font-medium">{group.name}</span>
                    <span className="mt-1 block text-xs text-muted-foreground">{t('access.groups.summary', { members: group.member_count, grants: group.grant_count })}</span>
                  </button>
                ))}
                {!groups.length && <p className="rounded-md border border-dashed border-border p-4 text-center text-sm text-muted-foreground">{t('access.groups.empty')}</p>}
              </div>
            </aside>

            <div className="min-h-0 overflow-y-auto p-5">
              {(isNew || selected) ? (
                <>
                  <div className="flex flex-wrap items-start justify-between gap-3">
                    <h3 className="text-lg font-semibold">{isNew ? t('access.groups.new') : selected?.name}</h3>
                    {!isNew && selected && (
                      <button type="button" className="btn-danger" onClick={() => setPendingDelete(selected)} disabled={saving}>{t('access.groups.delete')}</button>
                    )}
                  </div>
                  <div className="mt-3 grid gap-3 sm:grid-cols-2">
                    <label className="text-sm font-medium">{t('common.name')}
                      <input className={`${fieldClasses} mt-1`} value={name} maxLength={127} onInput={(event) => setName(event.currentTarget.value)} />
                    </label>
                    <label className="text-sm font-medium sm:col-span-2">{t('common.description')}
                      <textarea className={`${fieldClasses} mt-1`} rows={2} maxLength={255} value={description} onInput={(event) => setDescription(event.currentTarget.value)} />
                    </label>
                  </div>
                  <div className="mt-2 flex justify-end"><button type="button" className="btn-secondary" onClick={saveGroup} disabled={saving || !name.trim()}>{saving ? t('common.saving') : t('common.saveChanges')}</button></div>

                  {!isNew && selected && (
                    <>
                      <section className="mt-6">
                        <h4 className="font-semibold">{t('access.groups.members')}</h4>
                        <div className="mt-2 flex flex-wrap items-center gap-2">
                          <select className={`${fieldClasses} max-w-xs`} value={memberSelect} onChange={(event) => setMemberSelect(event.currentTarget.value)}>
                            <option value="">{t('access.groups.selectMember')}</option>
                            {addableUsers.map((user) => <option key={user.id} value={user.id}>{user.username}</option>)}
                          </select>
                          <button type="button" className="btn-secondary" onClick={addMember} disabled={!memberSelect || saving}>{t('access.groups.addMember')}</button>
                        </div>
                        <ul className="mt-2 divide-y divide-border rounded-md border border-border">
                          {members.map((member: AdminGroupMembersResponse['members'][number]) => (
                            <li key={member.user_id} className="flex items-center justify-between gap-3 p-2">
                              <span className="text-sm font-medium">{member.username}</span>
                              <button type="button" className="text-xs text-[hsl(var(--danger))] hover:underline" onClick={() => removeMember(member.user_id)}>{t('access.groups.removeMember')}</button>
                            </li>
                          ))}
                          {members.length === 0 && <li className="p-3 text-sm text-muted-foreground">{t('access.groups.membersEmpty')}</li>}
                        </ul>
                      </section>

                      <section className="mt-6">
                        <div className="flex items-center justify-between gap-3">
                          <h4 className="font-semibold">{t('access.groups.grants')}</h4>
                          {!grantDraft && (
                            <button type="button" className="btn-secondary" onClick={() => setGrantDraft(createDraftGrant(roles[0]?.uuid || '', 'all'))} disabled={roles.length === 0}>{t('access.groups.addGrant')}</button>
                          )}
                        </div>
                        <ul className="mt-2 divide-y divide-border rounded-md border border-border">
                          {grants.map((grant: AdminGroupGrant) => (
                            <li key={grant.uuid} className="flex flex-wrap items-center gap-2 p-2">
                              <span className="text-sm font-medium">{grant.role || grant.role_uuid}</span>
                              <span className="rounded-full border border-border px-2 py-0.5 text-xs text-muted-foreground">{grant.scope.type}</span>
                              {grant.not_after && (
                                <span className="inline-flex items-center rounded-full border border-amber-500/40 bg-amber-500/10 px-2 py-0.5 text-xs text-amber-700 dark:text-amber-300">
                                  {t('access.grant.expiresBadge', { date: formatIsoUtc(grant.not_after) })}
                                </span>
                              )}
                              {grant.schedule_json && (
                                <span className="inline-flex items-center rounded-full border border-sky-500/40 bg-sky-500/10 px-2 py-0.5 text-xs text-sky-700 dark:text-sky-300">
                                  {t('access.grant.scheduleBadge')}
                                </span>
                              )}
                              <button type="button" className="ms-auto text-xs text-[hsl(var(--danger))] hover:underline" onClick={() => revokeGrant(grant.uuid)} disabled={saving}>{t('access.groups.revokeGrant')}</button>
                            </li>
                          ))}
                          {grants.length === 0 && <li className="p-3 text-sm text-muted-foreground">{t('access.groups.grantsEmpty')}</li>}
                        </ul>

                        {grantDraft && (
                          <div className="mt-3 rounded-lg border border-border bg-muted/10 p-4">
                            <div className="grid gap-3 sm:grid-cols-2">
                              <label className="text-sm font-medium">{t('access.policy.role')}
                                <select className={`${fieldClasses} mt-1`} value={grantDraft.roleUuid} onChange={(event) => updateGrantDraft({ roleUuid: event.currentTarget.value })}>
                                  <option value="">{t('access.policy.chooseRole')}</option>
                                  {roles.map((role) => <option key={role.uuid} value={role.uuid}>{role.name}</option>)}
                                </select>
                              </label>
                              <label className="text-sm font-medium">{t('access.policy.scope')}
                                <select className={`${fieldClasses} mt-1`} value={grantDraft.scopeType} onChange={(event) => updateGrantDraft({
                                  scopeType: event.currentTarget.value as AccessScopeType,
                                  selector: event.currentTarget.value === 'selector' ? (grantDraft.selector || ALL_CAMERAS_SELECTOR) : null,
                                  collectionUuid: event.currentTarget.value === 'collection' ? grantDraft.collectionUuid : '',
                                })}>
                                  <option value="all">{t('access.policy.allCameras')}</option>
                                  <option value="collection">{t('access.policy.collectionScope')}</option>
                                  <option value="selector">{t('access.policy.dynamicScope')}</option>
                                </select>
                              </label>
                            </div>
                            {grantDraft.scopeType === 'collection' && (
                              <label className="mt-3 block text-sm font-medium">{t('access.policy.collection')}
                                <select className={`${fieldClasses} mt-1`} value={grantDraft.collectionUuid} onChange={(event) => updateGrantDraft({ collectionUuid: event.currentTarget.value })}>
                                  <option value="">{t('access.policy.chooseCollection')}</option>
                                  {collections.map((collection) => <option key={collection.uuid} value={collection.uuid}>{collection.name} ({collection.effective_count})</option>)}
                                </select>
                              </label>
                            )}
                            {grantDraft.scopeType === 'selector' && (
                              <div className="mt-3">
                                <CollectionSelectorBuilder
                                  key={grantDraft.draftId}
                                  idPrefix={`group-grant-${grantDraft.draftId}`}
                                  initialSelector={grantDraft.selector || ALL_CAMERAS_SELECTOR}
                                  locations={locations}
                                  tags={tags}
                                  allowCameraSelection
                                  requestHeaders={getAuthHeaders()}
                                  onChange={(selector: CameraSelector | null, error: string) => updateGrantDraft({ selector, selectorError: error })}
                                  t={t}
                                />
                              </div>
                            )}
                            <GrantWindowFields grant={grantDraft} onChange={updateGrantDraft} t={t} idPrefix={`group-grant-${grantDraft.draftId}-window`} />
                            <div className="mt-3 flex justify-end gap-2">
                              <button type="button" className="btn-secondary" onClick={() => setGrantDraft(null)} disabled={saving}>{t('common.cancel')}</button>
                              <button type="button" className="btn-primary" onClick={submitGrant} disabled={saving}>{t('access.groups.addGrant')}</button>
                            </div>
                          </div>
                        )}
                      </section>
                    </>
              )}
                </>
              ) : (
                <p className="p-10 text-center text-sm text-muted-foreground">{t('access.groups.empty')}</p>
              )}
            </div>
          </div>
        )}
      </section>
      <ConfirmDialog
        isOpen={Boolean(pendingDelete)}
        onClose={() => setPendingDelete(null)}
        onConfirm={deleteGroup}
        title={t('access.groups.title')}
        message={pendingDelete ? t('access.groups.deleteConfirm', { name: pendingDelete.name }) : ''}
        confirmLabel={t('common.delete')}
        cancelLabel={t('common.cancel')}
        variant="danger"
      />
    </div>
  );
}
