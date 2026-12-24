const { chromium } = require('../../../node_modules/playwright');
const { build } = require('esbuild');
const path = require('node:path');
const fs = require('node:fs');

test('fullscreen zoom crops live video at the pointer without growing the layer', async () => {
  const bundle = await build({
    stdin: {
      resolveDir: path.resolve(__dirname, '../..'),
      contents: `
        import { h, render } from 'preact';
        import { useEffect } from 'preact/hooks';
        import { useVideoZoom } from './js/components/preact/useVideoZoom.ts';
        function Tile() {
          const zoom = useVideoZoom();
          useEffect(() => { window.zoomReady = true; }, []);
          return h('div', {ref: zoom.containerRef, className:'video-cell', style: 'position:relative;width:640px;height:480px;overflow:hidden'},
            h('video', {className:'video-element', muted:true, autoplay:true, style:{
              width:'100%', height:'100%',
              transform:zoom.transform
            }}),
            zoom.canvasRef && h('canvas', {className:'fullscreen-zoom', ref:zoom.canvasRef}));
        }
        render(h('section', null, h(Tile)), document.getElementById('live-page'));
        const source = document.createElement('canvas');
        window.source = source;
        source.width = 640;
        source.height = 360;
        const ctx = source.getContext('2d');
        ctx.fillStyle = 'red';
        ctx.fillRect(0,0,640,360);
        ctx.fillStyle = 'lime';
        ctx.fillRect(120,80,80,80);
        document.querySelector('video').srcObject = source.captureStream(10);
      `
    },
    bundle: true,
    write: false
  });
  const browser = await chromium.launch();
  try {
    const page = await browser.newPage({ viewport: { width: 640, height: 480 } });
    page.setDefaultTimeout(5000);
    await page.setContent('<body style="margin:0"><main id="live-page"></main></body>');
    await page.addStyleTag({ content: fs.readFileSync(path.resolve(__dirname, '../../css/live.css'), 'utf8') });
    await page.addScriptTag({ content: bundle.outputFiles[0].text });
    await page.waitForFunction(() => window.zoomReady && document.querySelector('video').readyState >= 2);
    const captured = await page.evaluate(() => {
      const tile = document.querySelector('.video-cell');
      const ids = [];
      const capture = tile.setPointerCapture;
      tile.setPointerCapture = id => ids.push(id);
      const send = (type, pointerId) => tile.dispatchEvent(new PointerEvent(type, { pointerId }));
      send('pointerdown', 1);
      send('pointerleave', 1);
      send('pointerdown', 2);
      const single = ids.slice();
      send('pointerdown', 3);
      send('pointerup', 2);
      send('pointercancel', 3);
      tile.setPointerCapture = capture;
      return { single, pinch: ids };
    });
    expect(captured).toEqual({ single: [], pinch: [2, 3] });
    await page.evaluate(() => document.querySelector('div').requestFullscreen());
    await page.mouse.move(160, 180);
    await page.mouse.wheel(0, -2000);
    await page.waitForFunction(() => document.querySelector('.fullscreen-zoom')?.width === 640);
    expect(await page.locator('video').evaluate(el => getComputedStyle(el).transform)).toBe('none');
    const video = page.locator('video');
    expect(await video.boundingBox()).toEqual({ x: 0, y: 0, width: 640, height: 480 });
    // At 8x the green patch reaches the center despite the 60px letterbox.
    const screenshot = await page.screenshot();
    const pixel = await page.evaluate(async encoded => {
      const image = new Image();
      image.src = 'data:image/png;base64,' + encoded;
      await image.decode();
      const ctx = document.createElement('canvas').getContext('2d');
      ctx.drawImage(image, -320, -240);
      return Array.from(ctx.getImageData(0, 0, 1, 1).data);
    }, screenshot.toString('base64'));
    expect(pixel).toEqual([0, 255, 0, 255]);
    // A new frame must replace the zoomed image without another wheel event.
    await page.evaluate(() => {
      const ctx = window.source.getContext('2d');
      ctx.fillStyle = 'blue';
      ctx.fillRect(0, 0, 640, 360);
    });
    await page.waitForFunction(() =>
      document.querySelector('.fullscreen-zoom').getContext('2d').getImageData(320, 240, 1, 1).data[2] > 240);
    await page.evaluate(() => document.exitFullscreen());
    await page.waitForFunction(() => document.querySelector('video').style.transform.includes('scale(8)'));
    expect(await page.locator('.fullscreen-zoom').count()).toBe(0);
    // A class-only pseudo-fullscreen transition must also switch the active zoom.
    const tile = page.locator('.video-cell');
    await tile.evaluate(el => el.classList.add('pseudo-native-fullscreen'));
    await page.waitForSelector('.fullscreen-zoom');
    expect(await video.evaluate(el => el.style.transform)).toBe('');
    await tile.evaluate(el => el.classList.remove('pseudo-native-fullscreen'));
    await page.waitForFunction(() => document.querySelector('video').style.transform.includes('scale(8)'));
    expect(await page.locator('.fullscreen-zoom').count()).toBe(0);

    const ancestor = page.locator('#live-page section');
    await ancestor.evaluate(el => el.classList.add('pseudo-native-fullscreen'));
    await page.waitForSelector('.fullscreen-zoom');
    await ancestor.evaluate(el => el.classList.remove('pseudo-native-fullscreen'));
    await page.waitForSelector('.fullscreen-zoom', { state: 'detached' });

    // The grid toolbar toggles a page class without a native fullscreen event.
    await page.evaluate(() => document.querySelector('#live-page').classList.add('fullscreen-mode'));
    await page.waitForSelector('.fullscreen-zoom');
    expect(await video.evaluate(el => el.style.transform)).toBe('');
    // A paused frame has no video callback to redraw it after a Fit/Fill change.
    await video.evaluate(el => el.pause());
    const redraw = await page.evaluate(() => {
      const ctx = document.querySelector('.fullscreen-zoom').getContext('2d');
      const original = ctx.drawImage.bind(ctx);
      return new Promise(resolve => {
        ctx.drawImage = (...args) => {
          original(...args);
          ctx.drawImage = original;
          resolve(args[3]);
        };
        document.querySelector('#live-page').dataset.displayMode = 'fill';
        setTimeout(() => resolve(null), 1000);
      });
    });
    expect(redraw).toBeCloseTo(await video.evaluate(el => el.clientWidth * el.videoHeight / el.clientHeight / 8));
    await page.mouse.wheel(0, 2000);
    await page.waitForSelector('.fullscreen-zoom', { state: 'detached' });
    await page.waitForFunction(() => !document.querySelector('video').style.transform);
  } finally {
    await browser.close();
  }
});
