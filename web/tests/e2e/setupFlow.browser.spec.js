/** Actual setup and login components in Chromium; only HTTP and translations are fixtures. */
async function openPage(pathname, component, status) {
  const {chromium} = require('../../../node_modules/playwright');
  const {build} = require('esbuild');
  const path = require('node:path');
  const compiled = await build({
    stdin: {resolveDir: path.resolve(__dirname, '../..'), loader: 'jsx', contents: `
      import {h,render} from 'preact';
      import {SetupWizard} from './js/components/preact/SetupWizard.tsx';
      import {LoginView} from './js/components/preact/LoginView.tsx';
      import {AuthGate} from './js/components/preact/AuthGate.tsx';
      import {showStatusMessage} from './js/components/preact/ToastContainer.tsx';
      import {setupSessionValidation} from './js/utils/auth-utils.ts';
      window.showToast=showStatusMessage;
      if (${JSON.stringify(component)}==='AuthGate') setupSessionValidation(1000);
      const components={SetupWizard,LoginView,AuthGate};
      render(h(components[${JSON.stringify(component)}],{onClose(){}}),document.getElementById('root'));
    `}, bundle: true, write: false, format: 'iife', jsx: 'automatic', jsxImportSource: 'preact',
    plugins: [{name: 'translations', setup(builder) {
      builder.onResolve({filter: /i18n\.ts$/}, args => ({path: args.path, namespace: 'translations'}));
      builder.onLoad({filter: /.*/, namespace: 'translations'}, () => ({contents: `
        const t=key=>key; export const useI18n=()=>({t,locale:'en',setLocalePreference(){},availableLocales:[{code:'en',nativeName:'English'}]}); export {t};
        export const getLocalesUrl=()=>'/locales/manifest.json';`}));
    }}],
  });
  const browser = await chromium.launch({headless: true});
  const page = await browser.newPage();
  page.setDefaultTimeout(4000);
  const posts = [];
  let releaseStatus;
  const statusHeld = new Promise(resolve => {releaseStatus = resolve;});
  await page.route('http://fixture.invalid/**', async route => {
    const url = new URL(route.request().url());
    if (url.pathname === '/api/setup/status') {await statusHeld; return route.fulfill({json: status});}
    if (url.pathname === '/api/setup/complete') {
      posts.push(route.request().postDataJSON());
      return route.fulfill({status: 400, json: {error: 'Administrator password is too common'}});
    }
    if (url.pathname.startsWith('/api/')) return route.fulfill({status: 403, json: {error: 'Setup required'}});
    return route.fulfill({contentType: 'text/html', body: '<button id="behind">Behind</button><div id="root"></div>'});
  });
  await page.goto(`http://fixture.invalid${pathname}`);
  await page.locator('#behind').focus();
  await page.addScriptTag({content: compiled.outputFiles[0].text});
  return {browser, page, posts, releaseStatus};
}
const focusInDialog = page => page.evaluate(() => !!document.activeElement?.closest('[role="dialog"]'));

it('keeps keyboard focus inside the wizard from loading through the token step', async () => {
  const {browser, page, releaseStatus} = await openPage('/index.html', 'SetupWizard', {complete: false, setup_completed_at: 0, setup_token_required: true});
  try {
    await page.getByRole('dialog').waitFor();
    await page.waitForFunction(() => !!document.activeElement?.closest('[role="dialog"]'));
    releaseStatus();
    await page.getByLabel('setupWizard.setupTokenLabel').waitFor();
    for (const key of [...Array(8).fill('Tab'), ...Array(8).fill('Shift+Tab')]) {
      await page.keyboard.press(key);
      expect(await focusInDialog(page)).toBe(true);
    }
  } finally {await browser.close();}
});

it('normalizes a wrapped token and explains a refused common password', async () => {
  const {browser, page, posts, releaseStatus} = await openPage('/index.html', 'SetupWizard', {complete: false, setup_completed_at: 0, setup_token_required: true});
  try {
    releaseStatus();
    await page.getByLabel('setupWizard.setupTokenLabel').fill(` ${'AB'.repeat(16)} ${'cd'.repeat(16)} `);
    await page.getByLabel('setupWizard.adminPasswordLabel').fill('password123');
    await page.getByLabel('setupWizard.adminPasswordConfirmLabel').fill('password123');
    await page.getByRole('button', {name: 'setupWizard.setupTokenSubmit'}).click();
    expect(await page.getByRole('alert').textContent()).toContain('setupWizard.adminPasswordCommon');
    expect(posts).toEqual([{token: 'ab'.repeat(16) + 'cd'.repeat(16), password: 'password123'}]);
  } finally {await browser.close();}
});

it('sends a fresh install from the login page to the setup wizard', async () => {
  const {browser, page, releaseStatus} = await openPage('/login.html', 'LoginView', {complete: false, setup_completed_at: 0, setup_token_required: true});
  try {
    releaseStatus();
    await page.waitForURL('http://fixture.invalid/index.html');
  } finally {await browser.close();}
});

it.each([[true, 1], [false, 0]])('offers administrator recovery only when a token is pending (%s)', async (required, count) => {
  const {browser, page, releaseStatus} = await openPage('/login.html', 'LoginView', {complete: true, setup_completed_at: 1, setup_token_required: required});
  try {
    const settled = page.waitForResponse('**/api/setup/status');
    releaseStatus();
    await settled;
    await page.waitForTimeout(100);
    const recover = page.getByRole('button', {name: 'login.recoverAdmin'});
    expect(await recover.count()).toBe(count);
    expect(await page.locator('#login-form').count()).toBe(1);
    if (!count) return;
    await recover.click();
    await page.getByRole('heading', {name: 'setupWizard.recoveryTitle'}).waitFor();
    await page.getByText('setupWizard.recoveryIntro').waitFor();
    await page.getByRole('button', {name: 'login.backToLogin'}).click();
    await page.locator('#login-form').waitFor();
  } finally {await browser.close();}
});

it('keeps a fresh install in the wizard across session checks and shows its errors', async () => {
  const {browser, page, releaseStatus} = await openPage('/index.html', 'AuthGate', {complete: false, setup_completed_at: 0, setup_token_required: true});
  try {
    let checks = 0;
    page.on('request', request => {if (request.url().endsWith('/api/auth/verify')) checks++;});
    releaseStatus();
    await page.getByLabel('setupWizard.setupTokenLabel').waitFor();
    await page.waitForTimeout(2500);
    expect(checks).toBeGreaterThan(0);
    expect(page.url()).toBe('http://fixture.invalid/index.html');
    expect(await page.getByLabel('setupWizard.setupTokenLabel').count()).toBe(1);
    await page.evaluate(() => window.showToast('Fixture save failed', 'error'));
    await page.getByText('Fixture save failed').waitFor();
  } finally {await browser.close();}
});

it('checks UTF-8 bytes and offers sign-in after account creation if automatic login fails', async () => {
  const {browser, page, posts, releaseStatus} = await openPage('/index.html', 'SetupWizard', {complete: false, setup_completed_at: 0, setup_token_required: true});
  try {
    releaseStatus();
    await page.getByLabel('setupWizard.setupTokenLabel').fill('a'.repeat(64));
    const submit = page.getByRole('button', {name: 'setupWizard.setupTokenSubmit'});
    const enterPassword = async value => {
      await page.getByLabel('setupWizard.adminPasswordLabel').fill(value);
      await page.getByLabel('setupWizard.adminPasswordConfirmLabel').fill(value);
      await submit.click();
    };
    await enterPassword('é'.repeat(32));
    await page.getByText('setupWizard.adminPasswordLength', {exact: true}).first().waitFor();
    await page.waitForFunction(() => document.activeElement?.getAttribute('role') === 'alert');
    expect(posts).toHaveLength(0);
    await page.keyboard.press('Shift+Tab');
    expect(await focusInDialog(page)).toBe(true);
    await page.route('**/api/setup/complete', route => route.fulfill({json: {success: true}}));
    await enterPassword('é'.repeat(31) + 'x');
    await page.getByText('setupWizard.signInAfterSetup').waitFor();
    expect(await submit.count()).toBe(0);
    await page.getByRole('link', {name: 'login.signIn'}).click();
    await page.waitForURL('http://fixture.invalid/login.html');
  } finally {await browser.close();}
});

it('retries a failed status check before showing any settings', async () => {
  const {browser, page, releaseStatus} = await openPage('/index.html', 'SetupWizard', {});
  try {
    releaseStatus();
    await page.getByText('setupWizard.statusFailed').waitFor();
    await page.keyboard.press('Escape');
    await page.route('**/api/setup/status', route => route.fulfill({json: {complete: false, setup_completed_at: 0, setup_token_required: true}}));
    await page.getByRole('button', {name: 'common.retry'}).click();
    await page.getByLabel('setupWizard.setupTokenLabel').waitFor();
  } finally {await browser.close();}
});
