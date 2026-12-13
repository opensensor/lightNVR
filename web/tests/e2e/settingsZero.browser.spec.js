/** Exercise SettingsView's load/save/refetch boundary with a server-supported zero. */
const path = require('node:path');
// Captured from the owned native /api/settings fixture; paths normalized.
const nativeSettings = require('./systemSettingsFixture.json');
const frenchSettingsLabels = require('../../public/locales/fr.json');

async function openSettings(overrides = {}, {expectInvalid = false} = {}) {
  const { chromium } = require('../../../node_modules/playwright');
  const { build } = require('esbuild');
  const initialSettings = {
    ...nativeSettings,
    log_level: 2,
    storage_path: '/fixture',
    web_port: 8080,
    web_auth_enabled: true,
    models_path: '/fixture/models-0',
    ...overrides,
  };
  const compiled = await build({
    stdin: {
      resolveDir: path.resolve(__dirname, '../..'), loader: 'jsx',
      contents: `
        import {h,render} from 'preact';
        import {QueryClient,QueryClientProvider} from './js/query-client.ts';
        import {SettingsView} from './js/components/preact/SettingsView.tsx';
        window.saved=[];window.messages=[];
        window.serverSettings=${JSON.stringify(initialSettings)};
        window.fetch=async(input,options={})=>{
          const url=String(input);
          let body={};
          if(url.includes('/api/settings')) {
            if(options.method==='POST') {
              const sent=JSON.parse(options.body);window.saved.push(sent);
              Object.assign(window.serverSettings,sent);
              // A changed response field provides an observable refetch barrier.
              window.serverSettings.models_path='/fixture/models-'+window.saved.length;
              body={success:true,restart_required:false};
            } else {
              if(window.pauseSettingsReload) await new Promise(resolve=>{window.resumeSettingsReload=resolve;});
              if(window.failSettingsReload) return new Response(JSON.stringify({error:'Fixture refresh failed'}),{
                status:400,headers:{'Content-Type':'application/json'},
              });
              body=window.serverSettings;
            }
          } else if(url.includes('trusted-devices')) body={devices:[]};
          else if(url.includes('/sessions')) body={sessions:[]};
          return new Response(JSON.stringify(body),{status:200,headers:{'Content-Type':'application/json'}});
        };
        const client=new QueryClient({defaultOptions:{queries:{retry:false}}});
        render(h(QueryClientProvider,{client},h(SettingsView)),document.getElementById('root'));
      `,
    },
    bundle: true, write: false, format: 'iife', jsx: 'automatic', jsxImportSource: 'preact',
    alias: {react: 'preact/compat', 'react-dom': 'preact/compat'},
    plugins: [{name: 'fixture', setup(builder) {
      builder.onResolve({filter: /(?:i18n\.ts|auth-utils\.ts|ToastContainer\.tsx)$/}, args => ({path: args.path, namespace: 'fixture'}));
      builder.onLoad({filter: /.*/, namespace: 'fixture'}, args => ({loader: 'js', resolveDir: path.resolve(__dirname, '../..'), contents:
        args.path.endsWith('auth-utils.ts')
          ? 'export const validateSession=async()=>({valid:true,role:"admin"});'
          : args.path.endsWith('ToastContainer.tsx')
          ? 'export const showStatusMessage=(...args)=>window.messages.push(args);'
          : `
            import {useEffect,useState} from 'preact/hooks';
            export const t=key=>window.settingsLabels?.[key]??key;
            export function useI18n() {
              const [locale,setLocale]=useState('en');
              useEffect(()=>{
                const update=event=>setLocale(event.detail);
                window.addEventListener('fixture-locale-change',update);
                return ()=>window.removeEventListener('fixture-locale-change',update);
              },[]);
              return {t,locale};
            }
          `,
      }));
    }}],
  });
  const browser = await chromium.launch({headless: true});
  try {
    const page = await browser.newPage();
    page.setDefaultTimeout(5000);
    await page.route('http://fixture.invalid/**', route => route.fulfill({
      contentType: 'text/html', body: '<style>svg{width:20px;height:20px}</style><div id="root"></div>',
    }));
    await page.goto('http://fixture.invalid/#detection');
    await page.addScriptTag({content: compiled.outputFiles[0].text});
    if (expectInvalid) {
      await page.getByRole('alert').getByText('Invalid getSystemSettings response: SystemSettings (shape).').waitFor();
    } else {
      await page.locator('#setting-default-detection-threshold').waitFor();
      await page.waitForFunction(() => document.querySelector('[name="detectionModelsPath"]').value === '/fixture/models-0');
    }
    return {browser, page};
  } catch (error) {
    try {
      await browser.close();
    } catch (_) {
      // Ignore close failures; rethrow original initialization error.
    }
    throw error;
  }
}

it('retains zero through save, server refetch and a second save', async () => {
  const {browser, page} = await openSettings({default_detection_threshold:12});
  try {
    const threshold = page.locator('#setting-default-detection-threshold');
    await page.waitForFunction(() => document.querySelector('#setting-default-detection-threshold').value === '12');
    await threshold.press('Home');
    await page.locator('#save-settings-btn').click();
    await page.waitForFunction(() => window.saved.length === 1 &&
      document.querySelector('[name="detectionModelsPath"]').value === '/fixture/models-1');
    expect(await page.evaluate(() => window.saved[0].default_detection_threshold)).toBe(0);
    expect(await threshold.inputValue()).toBe('0');
    await page.locator('[name="detectionGracePeriod"]').fill('3');
    await page.locator('[name="detectionGracePeriod"]').dispatchEvent('change');
    await page.locator('#save-settings-btn').click();
    await page.waitForFunction(() => window.saved.length === 2);
    expect(await page.evaluate(() => window.saved[1].default_detection_threshold)).toBe(0);
  } finally {await browser.close();}
});

it.each([0, 50])(
  'loads a server threshold of %s', async (threshold) => {
    const {browser, page} = await openSettings({default_detection_threshold:threshold});
    try {
      await page.waitForFunction(() => document.querySelector('#save-settings-btn').disabled);
      expect(await page.locator('#setting-default-detection-threshold').inputValue()).toBe(String(threshold));
    } finally {await browser.close();}
  },
);

it.each([['missing', undefined], ['null', null]])('rejects a %s threshold from the server', async (_description, threshold) => {
  const {browser, page} = await openSettings({default_detection_threshold:threshold}, {expectInvalid:true});
  try {
    expect(await page.locator('#setting-default-detection-threshold').count()).toBe(0);
    expect(await page.getByRole('button', {name:'common.retry', exact:true}).isVisible()).toBe(true);
  } finally {await browser.close();}
});

it('keeps edits made during the post-save refetch', async () => {
  const {browser, page} = await openSettings({default_detection_threshold:12});
  try {
    await page.evaluate(() => { window.pauseSettingsReload = true; });
    await page.locator('#setting-default-detection-threshold').press('Home');
    await page.locator('#save-settings-btn').click();
    await page.waitForFunction(() => typeof window.resumeSettingsReload === 'function');
    const gracePeriod = page.locator('[name="detectionGracePeriod"]');
    await gracePeriod.fill('3');
    await gracePeriod.dispatchEvent('change');
    await page.evaluate(() => {
      window.pauseSettingsReload = false;
      window.resumeSettingsReload();
    });
    await page.waitForFunction(() => document.querySelector('[name="detectionModelsPath"]').value === '/fixture/models-1');
    expect(await gracePeriod.inputValue()).toBe('3');
    await page.locator('#save-settings-btn').click();
    await page.waitForFunction(() => window.saved.length === 2);
    expect(await page.evaluate(() => window.saved[1].detection_grace_period)).toBe(3);
  } finally {await browser.close();}
});

it('reports a failed refresh separately from a successful save and keeps the form available', async () => {
  const {browser, page} = await openSettings({default_detection_threshold:12});
  try {
    await page.evaluate(() => { window.failSettingsReload = true; });
    const threshold = page.locator('#setting-default-detection-threshold');
    await threshold.press('Home');
    await page.locator('#save-settings-btn').click();
    await page.waitForFunction(() => window.messages.some(([key]) => key === 'settings.savedReloadError'));
    expect(await page.evaluate(() => window.saved.length)).toBe(1);
    expect(await threshold.inputValue()).toBe('0');
    await page.waitForFunction(() => document.querySelector('#save-settings-btn').disabled);

    const gracePeriod = page.locator('[name="detectionGracePeriod"]');
    await gracePeriod.fill('3');
    await gracePeriod.dispatchEvent('change');
    await page.evaluate(() => {
      window.failSettingsReload = false;
      window.serverSettings.models_path = '/fixture/models-retried';
    });
    await page.getByRole('button', {name:'common.retry', exact:true}).click();
    await page.waitForFunction(() => document.querySelector('[name="detectionModelsPath"]').value === '/fixture/models-retried');
    expect(await gracePeriod.inputValue()).toBe('3');
    expect(await page.locator('#save-settings-btn').isEnabled()).toBe(true);
  } finally {await browser.close();}
});

it('moves keyboard focus on the settings tab axis and updates it on resize', async () => {
  const {browser, page} = await openSettings();
  try {
    const tabList = page.getByRole('tablist', {name:'Settings sections'});
    const tabs = tabList.getByRole('tab');
    const first = tabs.first();
    const last = tabs.last();
    const active = page.locator('#settings-tab-detection');
    expect(await tabList.getAttribute('aria-orientation')).toBe('vertical');
    expect(await active.getAttribute('tabindex')).toBe('0');
    expect(await first.getAttribute('tabindex')).toBe('-1');

    await active.press('End');
    await page.waitForFunction(() => document.activeElement?.getAttribute('aria-selected') === 'true');
    expect(await last.evaluate(tab => tab === document.activeElement)).toBe(true);
    await last.press('ArrowDown');
    await page.waitForFunction(() => document.activeElement?.getAttribute('aria-selected') === 'true');
    expect(await first.evaluate(tab => tab === document.activeElement)).toBe(true);
    expect(await last.getAttribute('tabindex')).toBe('-1');

    await page.setViewportSize({width:390,height:844});
    await page.waitForFunction(() => document.querySelector('[role="tablist"]')?.getAttribute('aria-orientation') === 'horizontal');
    await first.press('ArrowDown');
    expect(await first.evaluate(tab => tab === document.activeElement)).toBe(true);
    await first.press('ArrowLeft');
    await page.waitForFunction(() => document.activeElement?.getAttribute('aria-selected') === 'true');
    expect(await last.evaluate(tab => tab === document.activeElement)).toBe(true);
  } finally {await browser.close();}
});

it.each([['no-preference','smooth'],['reduce','instant']])('settings search uses %s motion preference', async (reducedMotion, behavior) => {
  const {browser, page} = await openSettings();
  try {
    await page.emulateMedia({reducedMotion});
    await page.evaluate(() => {
      window.searchScrolls = [];
      Element.prototype.scrollIntoView = function(options) {
        if (options?.block === 'center' && this.hasAttribute('data-setting-label')) {
          window.searchScrolls.push(options.behavior);
        }
      };
    });
    await page.getByPlaceholder('settings.searchPlaceholder').fill('defaultDetectionThreshold');
    await page.waitForFunction(() => window.searchScrolls.length > 0);
    expect(await page.evaluate(() => window.searchScrolls[0])).toBe(behavior);
  } finally {await browser.close();}
});

it('scrolls to the new settings result when the search term changes', async () => {
  const {browser, page} = await openSettings('');
  try {
    await page.evaluate(() => {
      window.searchMatches = [];
      Element.prototype.scrollIntoView = function(options) {
        if (options?.block === 'center' && this.hasAttribute('data-setting-label')) {
          window.searchMatches.push(this.getAttribute('data-setting-label'));
        }
      };
    });
    const search = page.getByPlaceholder('settings.searchPlaceholder');
    await search.fill('defaultDetectionThreshold');
    await page.waitForFunction(() => window.searchMatches.includes('settings.defaultDetectionThreshold'));
    await search.fill('enableGo2rtc');
    await page.waitForFunction(() => window.searchMatches.includes('settings.enableGo2rtc'));
    expect(await page.locator('#settings-tab-go2rtc').getAttribute('aria-selected')).toBe('true');
  } finally {await browser.close();}
});

it('recomputes matches when the language changes under an active settings search', async () => {
  const {browser, page} = await openSettings();
  try {
    const key = 'settings.enableGo2rtc';
    const translatedLabel = frenchSettingsLabels[key];
    await page.getByPlaceholder('settings.searchPlaceholder').fill(translatedLabel);
    await page.waitForFunction(key => document.querySelector(`[data-setting-label="${key}"]`)?.classList.contains('opacity-40'), key);
    await page.evaluate(({key, translatedLabel}) => {
      window.settingsLabels = {[key]: translatedLabel};
      window.dispatchEvent(new CustomEvent('fixture-locale-change', {detail:'fr'}));
    }, {key, translatedLabel});
    await page.waitForFunction(label => document.querySelector(`[data-setting-label="${label}"]`)?.classList.contains('ring-2'), translatedLabel);
    expect(await page.locator('#settings-tab-go2rtc').getAttribute('aria-selected')).toBe('true');
  } finally {await browser.close();}
});

it('keeps time fields editable and submits zero as a number', async () => {
  const {browser, page} = await openSettings({detection_grace_period:2, pre_detection_buffer:5, post_detection_buffer:10});
  try {
    const save = page.locator('#save-settings-btn');
    const gracePeriod = page.locator('[name="detectionGracePeriod"]');
    await gracePeriod.fill('');
    await gracePeriod.dispatchEvent('change');
    await page.waitForFunction(() => !document.querySelector('#save-settings-btn').disabled);
    expect(await gracePeriod.inputValue()).toBe('');
    await gracePeriod.fill('2');
    await gracePeriod.dispatchEvent('change');
    await page.waitForFunction(() => document.querySelector('#save-settings-btn').disabled);

    await gracePeriod.fill('0');
    await gracePeriod.dispatchEvent('change');
    await page.locator('#settings-tab-streams').click();
    for (const name of ['defaultPreBuffer', 'defaultPostBuffer']) {
      const field = page.locator(`[name="${name}"]`);
      await field.fill('0');
      await field.dispatchEvent('change');
    }
    await save.click();
    await page.waitForFunction(() => window.saved.length === 1);
    expect(await page.evaluate(() => window.saved[0])).toEqual(expect.objectContaining({
      detection_grace_period: 0, pre_detection_buffer: 0, post_detection_buffer: 0,
    }));
  } finally {await browser.close();}
});

it('keeps saved time settings when blank fields are submitted with another edit', async () => {
  const {browser, page} = await openSettings({
    default_detection_threshold:12, detection_grace_period:2, pre_detection_buffer:5, post_detection_buffer:10,
  });
  try {
    await page.locator('#setting-default-detection-threshold').press('Home');
    const gracePeriod = page.locator('[name="detectionGracePeriod"]');
    await gracePeriod.fill('');
    await gracePeriod.dispatchEvent('change');
    await page.locator('#settings-tab-streams').click();
    const preBuffer = page.locator('[name="defaultPreBuffer"]');
    const postBuffer = page.locator('[name="defaultPostBuffer"]');
    for (const field of [preBuffer, postBuffer]) {
      await field.fill('');
      await field.dispatchEvent('change');
    }

    await page.locator('#save-settings-btn').click();
    await page.waitForFunction(() => window.saved.length === 1 &&
      document.querySelector('[name="detectionModelsPath"]').value === '/fixture/models-1');
    const sent = await page.evaluate(() => window.saved[0]);
    expect(sent.default_detection_threshold).toBe(0);
    expect(sent).not.toHaveProperty('detection_grace_period');
    expect(sent).not.toHaveProperty('pre_detection_buffer');
    expect(sent).not.toHaveProperty('post_detection_buffer');
    expect(await preBuffer.inputValue()).toBe('5');
    expect(await postBuffer.inputValue()).toBe('10');
    await page.locator('#settings-tab-detection').click();
    expect(await gracePeriod.inputValue()).toBe('2');
  } finally {await browser.close();}
});

it('saves whole timing values in exponent notation and omits fractions', async () => {
  const {browser, page} = await openSettings({pre_detection_buffer:5, post_detection_buffer:10});
  try {
    await page.locator('#settings-tab-streams').click();
    const preBuffer = page.locator('[name="defaultPreBuffer"]');
    const postBuffer = page.locator('[name="defaultPostBuffer"]');
    await preBuffer.fill('2e1');
    await preBuffer.dispatchEvent('change');
    await postBuffer.fill('12.5');
    await postBuffer.dispatchEvent('change');
    await page.locator('#save-settings-btn').click();
    await page.waitForFunction(() => window.saved.length === 1 &&
      document.querySelector('[name="detectionModelsPath"]').value === '/fixture/models-1');
    const sent = await page.evaluate(() => window.saved[0]);
    expect(sent.pre_detection_buffer).toBe(20);
    expect(sent).not.toHaveProperty('post_detection_buffer');
    expect(await postBuffer.inputValue()).toBe('10');
  } finally {await browser.close();}
});
