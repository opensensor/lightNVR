/** Exclusion zone editor: loads zones, creates on draw, deletes and renames rows. */
const path = require('node:path');
const fixtureZones = [{
  id: 'ez-1',
  stream_name: 'Entry',
  name: 'Driveway',
  polygon: [{ x: 0.1, y: 0.1 }, { x: 0.4, y: 0.1 }, { x: 0.2, y: 0.4 }],
  created_at: 1767000000,
  updated_at: 1767000000
}, {
  id: 'ez-2',
  stream_name: 'Entry',
  name: 'Porch',
  polygon: [{ x: 0.6, y: 0.1 }, { x: 0.9, y: 0.1 }, { x: 0.9, y: 0.4 }],
  created_at: 1767000100,
  updated_at: 1767000100
}];
const t = key => 'translated:' + key;
// Run with: npm --prefix web run test:e2e -- --testPathPatterns='\.browser\.spec\.js$'
const browserTest = it;

async function openExclusionEditor() {
  const {
    chromium
  } = require('../../../node_modules/playwright');
  const {
    build
  } = require('esbuild');
  const webRoot = path.resolve(__dirname, '../..');
  const output = await build({
    stdin: {
      resolveDir: webRoot,
      loader: 'jsx',
      contents: `
  import {h,render} from 'preact';
  import {ExclusionZoneEditor} from './js/components/preact/ExclusionZoneEditor.tsx';
  const zones=${JSON.stringify(fixtureZones)};
  window.zones=JSON.parse(JSON.stringify(zones));
  window.calls={requests:[],closed:0};
  window.jsonResponse=value=>new Response(JSON.stringify(value),{status:200,headers:{'Content-Type':'application/json'}});
  window.fetch=async(url,options={})=>{
    const method=(options.method||'GET').toUpperCase();
    const body=options.body?JSON.parse(options.body):undefined;
    window.calls.requests.push({url,method,body});
    if(url.endsWith('/exclusion-zones')&&method==='GET')return window.jsonResponse({exclusion_zones:window.zones});
    if(url.endsWith('/exclusion-zones')&&method==='POST'){const created={id:'ez-new',stream_name:'Entry',name:body.name,polygon:body.polygon,created_at:1767000200,updated_at:1767000200};window.zones=[...window.zones,created];return window.jsonResponse({success:true,id:'ez-new',created:true,message:'Exclusion zone created'});}
    const m=url.match(/\\/exclusion-zones\\/([^/]+)$/);
    if(m&&method==='PUT'){window.zones=window.zones.map(z=>z.id===m[1]?{...z,name:body.name,polygon:body.polygon}:z);return window.jsonResponse({success:true,id:m[1],message:'Exclusion zone updated'});}
    if(m&&method==='DELETE'){window.zones=window.zones.filter(z=>z.id!==m[1]);return window.jsonResponse({success:true,message:'Exclusion zone deleted'});}
    throw new Error('unexpected fetch: '+method+' '+url);
  };
  window.mount=()=>render(h(ExclusionZoneEditor,{streamName:'Entry',streamWidth:640,streamHeight:360,onClose:()=>window.calls.closed++}),document.getElementById('root'));
 `
    },
    bundle: true,
    write: false,
    format: 'iife',
    jsx: 'automatic',
    jsxImportSource: 'preact',
    plugins: [{
      name: 'fixture',
      setup(builder) {
        builder.onResolve({
          filter: /(?:i18n|settings-utils)\.ts$/
        }, args => ({
          path: args.path,
          namespace: 'fixture'
        }));
        builder.onLoad({
          filter: /.*/,
          namespace: 'fixture'
        }, () => ({
          contents: "export const t=key=>'translated:'+key;export const useI18n=()=>({t});export const getGo2rtcBaseUrl=()=>Promise.resolve('/go2rtc');",
          loader: 'js'
        }));
      }
    }]
  });
  const browser = await chromium.launch({
    headless: true
  });
  const page = await browser.newPage({
    viewport: {
      width: 1200,
      height: 1000
    }
  });
  page.setDefaultTimeout(5000);
  await page.route('http://fixture.invalid/**', route => route.fulfill({
    contentType: route.request().url() === 'http://fixture.invalid/' ? 'text/html' : 'image/svg+xml',
    body: route.request().url() === 'http://fixture.invalid/' ? '<div id="root"></div>' : '<svg xmlns="http://www.w3.org/2000/svg" width="640" height="360"><rect width="640" height="360" fill="gray"/></svg>'
  }));
  await page.goto('http://fixture.invalid/');
  await page.addStyleTag({
    content: 'canvas{max-width:640px;max-height:360px}button,input{margin:4px}'
  });
  await page.addScriptTag({
    content: output.outputFiles[0].text
  });
  await page.evaluate(() => window.mount());
  await page.waitForFunction(() => document.querySelectorAll('div.mb-3.p-3.rounded.border').length === 2, undefined, {
    timeout: 5000
  });
  return {
    browser,
    page
  };
}

browserTest('lists exclusion zones with the Exclusion badge', async () => {
  const {
    browser,
    page
  } = await openExclusionEditor();
  try {
    const inputValues = await page.locator('input[type=text]').evaluateAll(els => els.map(el => el.value));
    expect(inputValues).toContain('Driveway');
    expect(inputValues).toContain('Porch');
    expect(await page.locator('div.mb-3.p-3.rounded.border').getByText('translated:exclusionZones.badge').count()).toBe(2);
  } finally {
    await browser.close();
  }
}, 30000);

browserTest('drawing a triangle creates an exclusion zone via POST', async () => {
  const {
    browser,
    page
  } = await openExclusionEditor();
  try {
    await page.addStyleTag({
      content: 'canvas{width:640px;height:360px}'
    });
    await page.getByRole('button', {
      name: t('zoneEditor.drawZone')
    }).click();
    const canvas = page.locator('canvas');
    await canvas.click({ position: { x: 100, y: 100 } });
    await canvas.click({ position: { x: 300, y: 100 } });
    await canvas.click({ position: { x: 200, y: 250 } });
    await page.getByRole('button', {
      name: t('zoneEditor.completeZoneWithPoints')
    }).click();
    await page.waitForFunction(() => window.calls.requests.some(r => r.method === 'POST'));
    const post = await page.evaluate(() => window.calls.requests.find(r => r.method === 'POST'));
    expect(post.url).toBe('/api/streams/Entry/exclusion-zones');
    expect(post.body.polygon).toHaveLength(3);
    expect(typeof post.body.name).toBe('string');
    // A successful create triggers a refresh of the zone list.
    await page.waitForFunction(() => window.calls.requests.filter(r => r.method === 'GET').length >= 2);
  } finally {
    await browser.close();
  }
}, 30000);

browserTest('deleting a zone issues DELETE and removes the row', async () => {
  const {
    browser,
    page
  } = await openExclusionEditor();
  try {
    const row = page.locator('div.mb-3.p-3.rounded.border').first();
    await row.getByRole('button', {
      name: t('common.delete')
    }).click();
    await page.waitForFunction(() => window.calls.requests.some(r => r.method === 'DELETE'));
    const del = await page.evaluate(() => window.calls.requests.find(r => r.method === 'DELETE'));
    expect(del.url).toBe('/api/streams/Entry/exclusion-zones/ez-1');
    await page.waitForFunction(() => document.querySelectorAll('div.mb-3.p-3.rounded.border').length === 1);
  } finally {
    await browser.close();
  }
}, 30000);

browserTest('renaming a zone issues PUT on blur', async () => {
  const {
    browser,
    page
  } = await openExclusionEditor();
  try {
    const row = page.locator('div.mb-3.p-3.rounded.border').first();
    const input = row.locator('input[type=text]');
    await input.click();
    await input.fill('Driveway West');
    await input.blur();
    await page.waitForFunction(() => window.calls.requests.some(r => r.method === 'PUT'));
    const put = await page.evaluate(() => window.calls.requests.find(r => r.method === 'PUT'));
    expect(put.url).toBe('/api/streams/Entry/exclusion-zones/ez-1');
    expect(put.body.name).toBe('Driveway West');
    expect(put.body.polygon).toHaveLength(3);
  } finally {
    await browser.close();
  }
}, 30000);
