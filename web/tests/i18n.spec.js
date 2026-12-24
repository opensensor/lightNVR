import fs from 'node:fs';
import path from 'node:path';
import {
  __resetI18nStateForTests,
  getBrowserPreferredLocale,
  getLocale,
  getTextDirection,
  getLocalePreference,
  initI18n,
  resolveSupportedLocale,
  setLocalePreference,
  t,
} from '../js/i18n.ts';

const ptBrCatalog = JSON.parse(fs.readFileSync(
  path.resolve(__dirname, '../public/locales/pt-BR.json'),
  'utf8',
));

const filCatalog = JSON.parse(fs.readFileSync(
  path.resolve(__dirname, '../public/locales/fil.json'),
  'utf8',
));

const svCatalog = JSON.parse(fs.readFileSync(
  path.resolve(__dirname, '../public/locales/sv.json'),
  'utf8',
));
const localeManifest = JSON.parse(fs.readFileSync(
  path.resolve(__dirname, '../public/locales/manifest.json'),
  'utf8',
));

test('Filipino is selectable and has a flag and valid translation placeholders', () => {
  expect(localeManifest.locales).toContainEqual({
    code: 'fil', name: 'Filipino', nativeName: 'Filipino',
  });
  const flag = fs.readFileSync(path.resolve(__dirname, '../public/locales/fil.png'));
  expect(flag.subarray(0, 8)).toEqual(Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]));

  const englishCatalog = JSON.parse(fs.readFileSync(
    path.resolve(__dirname, '../public/locales/en.json'), 'utf8',
  ));
  const placeholders = (value) => (value.match(/\{[^}]+\}/g) || []).sort();
  for (const [key, value] of Object.entries(filCatalog)) {
    expect(englishCatalog).toHaveProperty([key]);
    expect(typeof value).toBe('string');
    expect(value.trim()).not.toBe('');
    expect(placeholders(value)).toEqual(placeholders(englishCatalog[key]));
  }
});

test('Swedish is selectable and has a flag and valid translation placeholders', () => {
  expect(localeManifest.locales).toContainEqual({
    code: 'sv', name: 'Swedish', nativeName: 'Svenska',
  });
  const flag = fs.readFileSync(path.resolve(__dirname, '../public/locales/sv.png'));
  expect(flag.subarray(0, 8)).toEqual(Buffer.from([137, 80, 78, 71, 13, 10, 26, 10]));

  const englishCatalog = JSON.parse(fs.readFileSync(
    path.resolve(__dirname, '../public/locales/en.json'), 'utf8',
  ));
  const placeholders = (value) => (value.match(/\{[^}]+\}/g) || []).sort();
  expect(Object.keys(svCatalog).sort()).toEqual(Object.keys(englishCatalog).sort());
  for (const [key, value] of Object.entries(svCatalog)) {
    expect(typeof value).toBe('string');
    expect(value.trim()).not.toBe('');
    expect(placeholders(value)).toEqual(placeholders(englishCatalog[key]));
  }
});

const REPORTED_PT_BR_TRANSLATIONS = {
  'availability.live': 'Ao vivo agora',
  'availability.neverConnected': 'Nunca conectada',
  'live.navigator.title': 'Navegador',
  'live.navigator.subtitle': 'Locais, layouts e atividade',
  'live.navigator.search': 'Buscar uma câmera...',
  'live.plan.emptyTitle': 'Crie uma visualização espacial das câmeras',
  'investigation.experimental': 'Espaço de trabalho experimental',
  'investigation.title': 'Investigação',
  'investigation.query': 'Janela de investigação',
  'investigation.cameraSelection': 'Seleção de câmeras',
  'investigation.applyWindow': 'Aplicar intervalo de tempo',
  'investigation.minimumConfidence': 'Confiança mínima',
  'investigation.metadataRegionSearch': 'Pesquisa por região de metadados',
  'investigation.resultCount': '{count} eventos correspondentes',
  'investigation.noResults': 'Nenhum evento persistido corresponde à câmera, ao período e aos filtros selecionados.',
  'investigation.bookmarks.save': 'Salvar marcador',
  'investigation.actions.open': 'Proteger / baixar',
  'streams.configuration': 'Configuração',
  'streams.inventory': 'Inventário',
  'fleet.title': 'Inventário de Câmeras',
  'fleet.searchPlaceholder': 'Pesquisar nome, endereço, local, tag, fabricante ou modelo...',
  'fleet.paginationSummary': 'Exibindo {first}–{last} de {total}',
  'events.title': 'Eventos e Roteamento',
  'events.accessDenied': 'Acesso negado - privilégios insuficientes',
  'settings.reduceMotion': 'Reduzir movimento',
  'workspaces.title': 'Espaços de trabalho do operador',
  'workspaces.liveNavigator': 'Navegador ao vivo aprimorado',
  'workspaces.investigationDescription': 'Pesquise, correlacione, proteja e exporte evidências gravadas.',
};

test('pt-BR includes the reported operator workspace translations', () => {
  expect(ptBrCatalog).toMatchObject(REPORTED_PT_BR_TRANSLATIONS);
});

test('the footer keeps the LightNVR brand out of localization', () => {
  const footerSource = fs.readFileSync(
    path.resolve(__dirname, '../js/components/preact/Footer.tsx'),
    'utf8',
  );

  expect(footerSource).toMatch(/LightNVR\s*©\s*\{year\}/);
  expect(footerSource).not.toMatch(/\bt\s*\(\s*['"]footer\.tagline['"]\s*\)/);
});

function createJsonResponse(payload) {
  return {
    ok: true,
    json: async () => payload,
  };
}

describe('i18n locale selection', () => {
  const managedGlobalKeys = ['CustomEvent', 'window', 'document', 'navigator', 'localStorage', 'fetch'];
  let originalGlobalDescriptors;

  beforeEach(() => {
    originalGlobalDescriptors = {};
    managedGlobalKeys.forEach((key) => {
      originalGlobalDescriptors[key] = Object.getOwnPropertyDescriptor(global, key);
    });
    __resetI18nStateForTests();

    global.CustomEvent = class CustomEvent {
      constructor(type, init = {}) {
        this.type = type;
        this.detail = init.detail;
      }
    };

    global.window = {
      location: { origin: 'http://localhost' },
      addEventListener: jest.fn(),
      removeEventListener: jest.fn(),
    };

    global.document = {
      documentElement: { lang: '' },
      dispatchEvent: jest.fn(),
    };

    global.navigator = {
      languages: ['pt-BR', 'en-US'],
      language: 'pt-BR',
    };

    const storage = new Map();
    global.localStorage = {
      getItem: jest.fn((key) => storage.get(key) ?? null),
      setItem: jest.fn((key, value) => storage.set(key, value)),
      removeItem: jest.fn((key) => storage.delete(key)),
    };

    global.fetch = jest.fn((url) => {
      if (url.endsWith('/locales/manifest.json')) {
        return Promise.resolve(createJsonResponse({
          locales: [
            { code: 'en', nativeName: 'English' },
            { code: 'es', nativeName: 'Español' },
            { code: 'de', nativeName: 'Deutsch' },
            { code: 'fil', nativeName: 'Filipino' },
            { code: 'pt-BR', nativeName: 'Português (Brasil)' },
            { code: 'sv', nativeName: 'Svenska' },
          ],
        }));
      }

      if (url.endsWith('/locales/en.json')) {
        return Promise.resolve(createJsonResponse({
          'nav.settings': 'Settings',
          'login.rememberDevice': 'Remember this device for {days} days',
          'englishOnly': 'English fallback',
        }));
      }

      if (url.endsWith('/locales/pt-BR.json')) {
        return Promise.resolve(createJsonResponse({
          'nav.settings': 'Configurações',
          'login.rememberDevice': 'Lembrar este dispositivo por {days} dias',
        }));
      }

      if (url.endsWith('/locales/fil.json')) {
        return Promise.resolve(createJsonResponse(filCatalog));
      }

      if (url.endsWith('/locales/sv.json')) {
        return Promise.resolve(createJsonResponse(svCatalog));
      }

      if (url.endsWith('/locales/es.json')) {
        return Promise.resolve(createJsonResponse({
          'nav.settings': 'Configuración',
        }));
      }

      return Promise.resolve({ ok: false, json: async () => ({}) });
    });
  });

  afterEach(() => {
    __resetI18nStateForTests();
    managedGlobalKeys.forEach((key) => {
      const descriptor = originalGlobalDescriptors[key];
      if (descriptor) {
        Object.defineProperty(global, key, descriptor);
      } else {
        delete global[key];
      }
    });
  });

  test('matches supported locales exactly and by base language', () => {
    expect(resolveSupportedLocale('pt-BR')).toBe('pt-BR');
    expect(resolveSupportedLocale('pt-PT')).toBe('pt-PT');
    expect(resolveSupportedLocale('de-DE')).toBe('de');
    expect(resolveSupportedLocale('sv-SE')).toBe('sv');
  });

  test('preserves Chinese script preferences and handles malformed candidates', async () => {
    const originalFetch = global.fetch;
    global.fetch = jest.fn((url, options) => url.endsWith('/locales/manifest.json')
      ? Promise.resolve(createJsonResponse({
          locales: [
            { code: 'en', nativeName: 'English' },
            { code: 'zh-TW', nativeName: 'Traditional Chinese' },
            { code: 'zh', nativeName: 'Chinese' },
          ],
        }))
      : originalFetch(url, options));
    await initI18n();

    expect(resolveSupportedLocale('zh-Hant')).toBe('zh-TW');
    expect(resolveSupportedLocale('zh-Hant-TW')).toBe('zh-TW');
    expect(resolveSupportedLocale('zh-Hans')).toBe('zh');
    expect(resolveSupportedLocale('zh-HK')).toBe('zh-TW');
    expect(resolveSupportedLocale('zh-MO')).toBe('zh-TW');
    expect(resolveSupportedLocale('zh-SG')).toBe('zh');
    expect(resolveSupportedLocale('zh-CN')).toBe('zh');
    expect(resolveSupportedLocale('zh-Hans-HK')).toBe('zh');
    expect(resolveSupportedLocale('zh-Hant-CN')).toBe('zh-TW');
    expect(resolveSupportedLocale('zh-x-hans')).toBe('zh-TW');
    expect(resolveSupportedLocale('-')).toBe('en');
  });

  test('defaults to browser preference on initialization', async () => {
    await initI18n();

    expect(getBrowserPreferredLocale()).toBe('pt-BR');
    expect(getLocale()).toBe('pt-BR');
    expect(getLocalePreference()).toBeNull();
    expect(document.documentElement.lang).toBe('pt-BR');
    expect(t('nav.settings')).toBe('Configurações');
    expect(t('login.rememberDevice', { days: 30 })).toBe('Lembrar este dispositivo por 30 dias');
  });

  test.each(['fil', 'fil-PH', 'FIL_ph', 'tl', 'tl-PH', 'TL_ph'])(
    'recognizes Filipino or Tagalog browser preference %s', async (language) => {
      navigator.languages = [language, 'en-US'];
      await initI18n();

      expect(getBrowserPreferredLocale()).toBe('fil');
      expect(getLocale()).toBe('fil');
      expect(getLocalePreference()).toBeNull();
      expect(document.documentElement.lang).toBe('fil');
      expect(t('nav.settings')).toBe('Mga Setting');
      expect(t('login.rememberDevice', { days: 30 })).toBe('Tandaan ang device na ito sa loob ng 30 araw');
      expect(t('englishOnly')).toBe('English fallback');
      expect(fetch).toHaveBeenCalledWith('http://localhost/locales/fil.json', { cache: 'no-cache' });
    },
  );

  test('uses English fallback for missing Filipino catalog keys', async () => {
    const englishCatalog = JSON.parse(fs.readFileSync(
      path.resolve(__dirname, '../public/locales/en.json'), 'utf8',
    ));
    const missingKey = Object.keys(englishCatalog)[0];
    const incompleteFilCatalog = { ...filCatalog };
    delete incompleteFilCatalog[missingKey];

    const originalFetch = global.fetch;
    global.fetch = jest.fn((url, options) => url.endsWith('/locales/en.json')
      ? Promise.resolve(createJsonResponse(englishCatalog))
      : url.endsWith('/locales/fil.json')
        ? Promise.resolve(createJsonResponse(incompleteFilCatalog))
        : originalFetch(url, options));
    navigator.languages = ['fil'];
    await initI18n();

    expect(t(missingKey)).toBe(englishCatalog[missingKey]);
  });

  test('preserves browser preference order when resolving language aliases', () => {
    expect(resolveSupportedLocale(['tl-PH', 'en-US'])).toBe('fil');
    expect(resolveSupportedLocale(['en-US', 'tl-PH'])).toBe('en');
    expect(resolveSupportedLocale(['ceb-PH', 'fil-PH'])).toBe('fil');
    expect(resolveSupportedLocale('ceb-PH')).toBe('en');
  });

  test('persists Filipino selected via Tagalog and restores it on initialization', async () => {
    await setLocalePreference('tl-PH');
    expect(getLocalePreference()).toBe('fil');
    expect(localStorage.setItem).toHaveBeenCalledWith('lightnvr-locale-preference', 'fil');

    __resetI18nStateForTests();
    await initI18n();
    expect(getLocale()).toBe('fil');
    expect(getLocalePreference()).toBe('fil');
    expect(t('nav.settings')).toBe('Mga Setting');

    await setLocalePreference(null);
    expect(getLocale()).toBe('pt-BR');
    expect(getLocalePreference()).toBeNull();
  });

  test('recognizes Filipino when the manifest cannot be loaded', async () => {
    const originalFetch = global.fetch;
    global.fetch = jest.fn((url, options) => url.endsWith('/locales/manifest.json')
      ? Promise.reject(new Error('manifest unavailable'))
      : originalFetch(url, options));
    navigator.languages = ['tl-PH', 'en-US'];

    await initI18n();
    expect(getLocale()).toBe('fil');
    expect(t('nav.settings')).toBe('Mga Setting');
  });

  test.each(['sv', 'sv-SE', 'SV_se'])(
    'recognizes Swedish browser preference %s', async (language) => {
      navigator.languages = [language, 'en-US'];
      await initI18n();

      expect(getBrowserPreferredLocale()).toBe('sv');
      expect(getLocale()).toBe('sv');
      expect(getLocalePreference()).toBeNull();
      expect(document.documentElement.lang).toBe('sv');
      expect(document.documentElement.dir).toBe('ltr');
      expect(t('nav.settings')).toBe('Inställningar');
      expect(t('login.rememberDevice', { days: 30 })).toBe('Kom ihåg den här enheten i 30 dagar');
      expect(t('englishOnly')).toBe('English fallback');
      expect(fetch).toHaveBeenCalledWith('http://localhost/locales/sv.json', { cache: 'no-cache' });
    },
  );

  test('recognizes Swedish when the manifest cannot be loaded', async () => {
    const originalFetch = global.fetch;
    global.fetch = jest.fn((url, options) => url.endsWith('/locales/manifest.json')
      ? Promise.reject(new Error('manifest unavailable'))
      : originalFetch(url, options));
    navigator.languages = ['sv-SE', 'en-US'];

    await initI18n();
    expect(getLocale()).toBe('sv');
    expect(t('nav.settings')).toBe('Inställningar');
  });

  test.each([
    [' AR-EG ', 'rtl'], ['He', 'rtl'], ['fa-IR', 'rtl'], ['UR', 'rtl'],
    [' fr-AR ', 'ltr'], [null, 'ltr'],
  ])('normalizes the primary language of %p for direction', (locale, direction) => {
    expect(getTextDirection(locale)).toBe(direction);
  });

  test('an old manifest cannot restart initialization or persist a preference after reset', async () => {
    let finishManifest;
    const pending = new Promise(resolve => { finishManifest = resolve; });
    global.fetch.mockReturnValueOnce(pending);
    const oldInit = initI18n();
    const oldSelection = setLocalePreference('es');

    __resetI18nStateForTests();
    await initI18n();
    expect(getLocale()).toBe('pt-BR');
    document.dispatchEvent.mockClear();
    localStorage.setItem.mockClear();

    finishManifest(createJsonResponse({ locales: [{ code: 'es', nativeName: 'Español' }] }));
    await Promise.all([oldInit, oldSelection]);

    expect(resolveSupportedLocale('sv')).toBe('sv');
    expect(getLocale()).toBe('pt-BR');
    expect(getLocalePreference()).toBeNull();
    expect(t('nav.settings')).toBe('Configurações');
    expect(localStorage.setItem).not.toHaveBeenCalled();
    expect(document.dispatchEvent).not.toHaveBeenCalled();
  });

  test('reset detaches the language listener from the window that registered it', async () => {
    await initI18n();
    const original = window;
    const registration = original.addEventListener.mock.calls.find(([type]) => type === 'languagechange');
    expect(registration).toBeDefined();
    global.window = { ...original, addEventListener: jest.fn(), removeEventListener: jest.fn() };
    __resetI18nStateForTests();
    expect(original.removeEventListener).toHaveBeenCalledWith(...registration);
    expect(window.removeEventListener).not.toHaveBeenCalled();
    await initI18n();
    expect(window.addEventListener).toHaveBeenCalledWith(...registration);
  });

  test('reset invalidates an in-flight locale change', async () => {
    await initI18n();
    let finishSpanish;
    const response = new Promise(resolve => { finishSpanish = resolve; });
    const started = new Promise(resolve => {
      global.fetch.mockImplementationOnce(url => {
        resolve(url);
        return response;
      });
    });
    const pending = setLocalePreference('es');
    expect(await started).toMatch(/locales\/es\.json$/);
    document.dispatchEvent.mockClear();
    __resetI18nStateForTests();
    finishSpanish(createJsonResponse({ 'nav.settings': 'Configuración' }));
    await pending;
    expect(getLocale()).toBe('en');
    expect(t('nav.settings')).toBe('nav.settings');
    expect(document.dispatchEvent).not.toHaveBeenCalled();
  });

  test('a slow catalog cannot overwrite a newer selection or emit a stale change', async () => {
    await initI18n();
    let finishSpanish;
    const spanishResponse = new Promise(resolve => { finishSpanish = resolve; });
    const started = new Promise(resolve => {
      global.fetch.mockImplementationOnce(url => {
        resolve(url);
        return spanishResponse;
      });
    });
    document.dispatchEvent.mockClear();
    const slow = setLocalePreference('es');
    expect(await started).toMatch(/locales\/es\.json$/);
    expect(getLocale()).toBe('pt-BR');
    expect(t('nav.settings')).toBe('Configurações');

    await setLocalePreference('en');
    finishSpanish(createJsonResponse({ 'nav.settings': 'Configuración' }));
    await slow;
    expect(getLocale()).toBe('en');
    expect(getLocalePreference()).toBe('en');
    expect(t('nav.settings')).toBe('Settings');
    expect(document.documentElement.lang).toBe('en');
    expect(document.dispatchEvent).toHaveBeenCalledTimes(1);
  });

  test('stores manual overrides and can return to browser default', async () => {
    await initI18n();
    await setLocalePreference('en');

    expect(getLocale()).toBe('en');
    expect(getLocalePreference()).toBe('en');
    expect(localStorage.setItem).toHaveBeenCalledWith('lightnvr-locale-preference', 'en');
    expect(t('nav.settings')).toBe('Settings');

    await setLocalePreference(null);

    expect(getLocale()).toBe('pt-BR');
    expect(getLocalePreference()).toBeNull();
    expect(localStorage.removeItem).toHaveBeenCalledWith('lightnvr-locale-preference');
  });

  test('merges partial locale catalogs with English fallback strings', async () => {
    await initI18n();
    await setLocalePreference('es-MX');

    expect(getLocale()).toBe('es');
    expect(getLocalePreference()).toBe('es');
    expect(t('nav.settings')).toBe('Configuración');
    expect(t('login.rememberDevice', { days: 30 })).toBe('Remember this device for 30 days');
  });

  test('keeps the selected locale and displays keys when both catalogs fail', async () => {
    navigator.languages = ['es'];
    const originalFetch = global.fetch;
    global.fetch = jest.fn((url, options) => url.endsWith('/locales/manifest.json')
      ? originalFetch(url, options)
      : Promise.resolve({ ok: false }));

    await expect(initI18n()).resolves.toBe('es');
    expect(global.fetch).toHaveBeenCalledWith('http://localhost/locales/es.json', { cache: 'no-cache' });
    expect(global.fetch).toHaveBeenCalledWith('http://localhost/locales/en.json', { cache: 'no-cache' });
    expect(document.documentElement.lang).toBe('es');
    expect(t('nav.settings')).toBe('nav.settings');
  });

  test('retries a failed catalog instead of caching the failure', async () => {
    navigator.languages = ['es'];
    const originalFetch = global.fetch;
    let spanishAttempts = 0;
    global.fetch = jest.fn((url, options) => {
      if (url.endsWith('/locales/es.json')) {
        spanishAttempts += 1;
        return spanishAttempts === 1
          ? Promise.resolve({ ok: false })
          : Promise.resolve(createJsonResponse({ 'nav.settings': 'Configuración' }));
      }
      return originalFetch(url, options);
    });

    await initI18n();
    expect(t('nav.settings')).toBe('Settings');
    await setLocalePreference('es');
    expect(t('nav.settings')).toBe('Configuración');
    expect(spanishAttempts).toBe(2);
  });

  test.each(['auto', 'AUTO', ' auto '])('treats %s as browser default', async (preference) => {
    await initI18n();
    await setLocalePreference('en');
    expect(getLocalePreference()).toBe('en');
    expect(getLocale()).toBe('en');

    await setLocalePreference(preference);

    expect(getLocalePreference()).toBeNull();
    expect(getLocale()).toBe('pt-BR');
    expect(localStorage.removeItem).toHaveBeenCalledWith('lightnvr-locale-preference');
  });

  test('ignores a stored automatic locale preference', async () => {
    localStorage.setItem('lightnvr-locale-preference', 'auto');
    await initI18n();

    expect(getLocalePreference()).toBeNull();
    expect(getLocale()).toBe('pt-BR');
  });

  test('honors empty strings and ignores inherited translation properties', async () => {
    navigator.languages = ['en'];
    const originalFetch = global.fetch;
    global.fetch = jest.fn((url, options) => {
      if (url.endsWith('/locales/en.json')) {
        return Promise.resolve(createJsonResponse({
          'nav.settings': '',
          'not-a-string': 42,
        }));
      }
      return originalFetch(url, options);
    });

    await initI18n();
    expect(t('nav.settings')).toBe('');
    expect(t('not-a-string')).toBe('not-a-string');
    expect(t('toString')).toBe('toString');
  });
});
