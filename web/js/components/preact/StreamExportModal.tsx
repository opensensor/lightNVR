/**
 * LightNVR Web Interface Stream Export Dialog
 * Confirms a CSV download of the camera list, optionally including
 * ONVIF credentials. Credentials require the admin role (enforced again
 * server-side) and are always audited (stream.export).
 */

import { useState } from 'preact/hooks';
import { useI18n } from '../../i18n.ts';
import { useEscapeKey } from '../../hooks/useEscapeKey.ts';
import { exportCameras } from '../../api/streams.ts';

export interface StreamExportModalProps {
  /** Number of cameras covered by the current selection (0 = export all). */
  selectedCount: number;
  /** Names of the selected cameras; empty exports everything. */
  selectedNames: string[];
  /** True when the current user holds the admin role (required for credentials). */
  isAdmin: boolean;
  onClose: () => void;
}

export function StreamExportModal({ selectedCount, selectedNames, isAdmin, onClose }: StreamExportModalProps) {
  const { t } = useI18n();
  const [includeCredentials, setIncludeCredentials] = useState(false);
  useEscapeKey(onClose);

  const exportUrl = exportCameras(includeCredentials && isAdmin, selectedCount > 0 ? selectedNames : undefined);

  return (
    <div className="app-modal-overlay fixed inset-0 bg-black bg-opacity-50 flex items-center justify-center transition-opacity duration-300" role="presentation">
      <div
        className="bg-card text-card-foreground rounded-lg shadow-xl max-w-md w-full"
        role="dialog"
        aria-modal="true"
        aria-labelledby="stream-export-title"
      >
        <div className="flex justify-between items-center p-4 border-b border-border">
          <h3 id="stream-export-title" className="text-lg font-medium">{t('streams.exportTitle')}</h3>
          <button type="button" className="text-2xl cursor-pointer border-none bg-transparent" aria-label={t('common.close')} onClick={onClose}>×</button>
        </div>

        <div className="p-4 space-y-4">
          <p className="text-sm text-muted-foreground">{t('streams.exportDescription')}</p>
          <p className="text-sm font-medium">
            {selectedCount > 0
              ? t('streams.exportScopeSelected', { count: selectedCount })
              : t('streams.exportScopeAll')}
          </p>

          <fieldset className="rounded-md border border-border p-3">
            <label className={`flex items-start gap-2 ${isAdmin ? 'cursor-pointer' : 'opacity-60 cursor-not-allowed'}`}>
              <input
                type="checkbox"
                className="mt-0.5 h-4 w-4"
                checked={includeCredentials && isAdmin}
                disabled={!isAdmin}
                onChange={(event) => setIncludeCredentials((event.target as HTMLInputElement).checked)}
              />
              <span className="text-sm">
                <span className="font-medium">{t('streams.includeCredentials')}</span>
                <span className="block text-muted-foreground mt-1">
                  {isAdmin ? t('streams.includeCredentialsHelp') : t('streams.includeCredentialsAdminOnly')}
                </span>
              </span>
            </label>
          </fieldset>

          <p className="text-xs text-muted-foreground">{t('streams.exportAuditNote')}</p>

          <div className="flex justify-end gap-2">
            <button type="button" className="btn-secondary" onClick={onClose}>{t('common.cancel')}</button>
            <a className="btn-primary" href={exportUrl} download="lightnvr-cameras.csv" onClick={() => onClose()}>
              {t('streams.exportAction')}
            </a>
          </div>
        </div>
      </div>
    </div>
  );
}
