import { test, expect, Page } from '@playwright/test';
import { USERS } from './fixtures/test-fixtures';

/**
 * LightNVR UI Tests
 *
 * Adapted from scripts/capture-screenshots.js for robust page navigation.
 * Run with: npx playwright test --project=ui --headed
 */

const AUTH_USER = process.env.LIGHTNVR_USER || USERS.admin.username;
const AUTH_PASS = process.env.LIGHTNVR_PASS || USERS.admin.password;

function sleep(ms: number): Promise<void> {
  return new Promise(resolve => setTimeout(resolve, ms));
}

// Use longer timeouts in CI environments
const isCI = !!process.env.CI;
const NAVIGATION_TIMEOUT = isCI ? 30000 : 15000;

/**
 * Login through the web form (adapted from capture-screenshots.js)
 */
async function login(page: Page): Promise<void> {
  console.log('Logging in...');
  try {
    await page.goto('/login.html', { waitUntil: 'domcontentloaded', timeout: NAVIGATION_TIMEOUT });

    // Wait for login form
    await page.waitForSelector('input[name="username"], input[type="text"]', { timeout: 5000 });

    // Fill credentials
    const usernameInput = page.locator('input[name="username"], input[type="text"]').first();
    await usernameInput.fill(AUTH_USER);

    const passwordInput = page.locator('input[name="password"], input[type="password"]').first();
    await passwordInput.fill(AUTH_PASS);

    // Submit - use Promise.all to start waiting for navigation BEFORE clicking
    // This is critical because window.location.href redirects can happen very quickly
    const submitButton = page.locator('button[type="submit"], button').filter({ hasText: /login|sign in/i }).first();
    await Promise.all([
      page.waitForURL('**/index.html', { timeout: NAVIGATION_TIMEOUT, waitUntil: 'commit' }),
      submitButton.click(),
    ]);
    console.log('Login successful');
  } catch (error) {
    console.error('Login failed:', (error as Error).message);
    throw error;
  }
}

/**
 * Navigate to a page with authentication handling
 */
async function navigateTo(page: Page, path: string, options?: { waitForNetworkIdle?: boolean }): Promise<void> {
  const waitUntil = options?.waitForNetworkIdle ? 'networkidle' : 'domcontentloaded';
  const componentDelay = isCI ? 2500 : 1500;

  try {
    await page.goto(path, { waitUntil, timeout: NAVIGATION_TIMEOUT });
    await sleep(componentDelay); // Wait for Preact components to render

    // If we got redirected to login, perform login and retry
    if (page.url().includes('login')) {
      await login(page);
      await page.goto(path, { waitUntil, timeout: NAVIGATION_TIMEOUT });
      await sleep(componentDelay);
    }
  } catch (error) {
    console.error(`Navigation to ${path} failed:`, (error as Error).message);
    throw error;
  }
}

test.describe('LightNVR Login', () => {
  test('should display login page', async ({ page }) => {
    await page.goto('/login.html', { waitUntil: 'domcontentloaded', timeout: NAVIGATION_TIMEOUT });
    await expect(page).toHaveTitle(/LightNVR/i);

    // Should see login form elements
    await page.waitForSelector('input[name="username"], input[type="text"]', { timeout: 5000 });
    await page.screenshot({ path: 'test-results/login-page.png' });
  });

  test('should allow trusted-device force-MFA login without blocking blank code entry', async ({ page }) => {
    await page.route('**/api/auth/login/config', async route => {
      const response = await route.fetch();
      expect(response.ok()).toBe(true);
      // Preserve the complete native contract while selecting this UI scenario.
      await route.fulfill({
        response,
        json: {
          ...await response.json(),
          force_mfa_on_login: true,
          remember_device_enabled: true,
          trusted_device_days: 30,
        },
      });
    });

    await page.goto('/login.html', { waitUntil: 'domcontentloaded', timeout: NAVIGATION_TIMEOUT });

    const usernameInput = page.locator('#username');
    const passwordInput = page.locator('#password');
    const totpInput = page.locator('#totp-code-force');
    const submitButton = page.getByRole('button', { name: 'Sign In' });

    await expect(page.getByText('If this device is remembered, you may not be asked for this code on future logins.')).toBeVisible();

    await usernameInput.fill(AUTH_USER);
    await passwordInput.fill(AUTH_PASS);

    await expect(submitButton).toBeEnabled();

    await totpInput.fill('123');
    await expect(submitButton).toBeDisabled();

    await totpInput.fill('123456');
    await expect(submitButton).toBeEnabled();

    await totpInput.fill('');
    await expect(submitButton).toBeEnabled();
  });

  test('should login successfully', async ({ page }) => {
    await login(page);

    // After login, should be on index page
    expect(page.url()).toContain('index.html');
    await sleep(1000);
    await page.screenshot({ path: 'test-results/after-login.png' });
  });
});

test.describe('LightNVR Web Interface', () => {
  // Login once before all tests in this describe block
  test.beforeEach(async ({ page }) => {
    await login(page);
  });

  test('should load the main dashboard', async ({ page }) => {
    await navigateTo(page, '/index.html');
    const title = await page.title();
    expect(title.toLowerCase()).toContain('lightnvr');
    await page.screenshot({ path: 'test-results/dashboard.png' });
  });

  test('should load the streams page', async ({ page }) => {
    await navigateTo(page, '/streams.html', { waitForNetworkIdle: true });
    await sleep(1500);
    await expect(page.locator('body')).toBeVisible();
    await page.screenshot({ path: 'test-results/streams-page.png' });
  });

  test('should load the recordings page', async ({ page }) => {
    await navigateTo(page, '/recordings.html', { waitForNetworkIdle: true });
    await sleep(1500);
    await expect(page.locator('body')).toBeVisible();
    await page.screenshot({ path: 'test-results/recordings-page.png' });
  });

  test('should load the settings page', async ({ page }) => {
    await navigateTo(page, '/settings.html', { waitForNetworkIdle: true });
    await sleep(2000); // Settings has more Preact components
    await expect(page.locator('body')).toBeVisible();
    await page.screenshot({ path: 'test-results/settings-page.png' });
  });

  test('should load the system page', async ({ page }) => {
    // System page may have continuous updates, use domcontentloaded
    await navigateTo(page, '/system.html');
    await sleep(2000); // Wait for system stats to load
    await expect(page.locator('body')).toBeVisible();
    await page.screenshot({ path: 'test-results/system-page.png' });
  });
});

test.describe('Navigation', () => {
  test.beforeEach(async ({ page }) => {
    await login(page);
  });

  test('should have navigation links', async ({ page }) => {
    await navigateTo(page, '/index.html');

    const navLinks = page.locator('nav a, .nav a, .sidebar a, header a, .navigation a');
    const linkCount = await navLinks.count();
    console.log(`Found ${linkCount} navigation links`);

    // Log navigation links for debugging
    for (let i = 0; i < Math.min(linkCount, 10); i++) {
      const href = await navLinks.nth(i).getAttribute('href');
      const text = await navLinks.nth(i).textContent();
      console.log(`  Link ${i + 1}: ${text?.trim()} -> ${href}`);
    }

    expect(linkCount).toBeGreaterThan(0);
  });
});

test.describe('Live Streams', () => {
  test.beforeEach(async ({ page }) => {
    await login(page);
  });

  test('should load live streams page with video elements', async ({ page }) => {
    // Don't wait for networkidle - streams continuously load data
    await navigateTo(page, '/index.html');

    // Wait for streams to load and start playing
    console.log('  Waiting for video streams to load...');
    await sleep(5000);

    // Try to wait for video elements to be present
    try {
      await page.waitForSelector('video, canvas, img[alt*="stream"]', { timeout: 5000 });
      console.log('  Video elements detected');

      // Check if videos are playing
      const videoStatus = await page.evaluate(() => {
        const videos = document.querySelectorAll('video');
        let playingCount = 0;
        videos.forEach(v => {
          if (v.videoWidth > 0 && v.videoHeight > 0 && v.readyState >= 2) {
            playingCount++;
          }
        });
        return { total: videos.length, playing: playingCount };
      });

      console.log(`  Found ${videoStatus.playing}/${videoStatus.total} videos playing`);
    } catch (e) {
      console.log('  No video elements found (this may be normal with test streams)');
    }

    await page.screenshot({ path: 'test-results/live-streams.png' });
  });
});

