import { sentryVitePlugin } from '@sentry/vite-plugin';
// Vite Configuration File
// Migrated from Snowpack configuration

import { defineConfig } from 'vite';
import { resolve, basename, dirname } from 'path';
import { fileURLToPath } from 'url';
import legacy, { cspHashes } from '@vitejs/plugin-legacy';
import prefresh from '@prefresh/vite';
import viteCompression from 'vite-plugin-compression';
import themeInjectPlugin from './vite-plugin-theme-inject.js';
import * as fsPromises from 'fs/promises';

const __dirname = dirname(fileURLToPath(import.meta.url));

const MISSING_APP_JS_IMPORTERS = ['streams.html'];
const MIN_COMPRESSION_SIZE_BYTES = 1024;
let resolveSourcemapCleanupGlob;
const sourcemapCleanupGlob = new Promise((resolve) => {
  resolveSourcemapCleanupGlob = resolve;
});
const legacyBrowserSupport = process.env.LIGHTNVR_WEB_LEGACY !== 'false';
const swaggerVendorFiles = new Map([
  ['swagger-ui-bundle-5.36.0.js', 'swagger-ui-bundle.js'],
  ['swagger-ui-5.36.0.css', 'swagger-ui.css'],
  ['LICENSE', 'LICENSE'],
  ['swagger-ui-bundle.js.LICENSE.txt', 'swagger-ui-bundle.js.LICENSE.txt'],
]);

// Copy the pinned, self-contained distribution as bytes. It never enters the
// React-to-Preact alias pipeline or a normal application's module graph.
const apiDocsVendorPlugin = () => ({
  name: 'api-docs-standalone-vendor',
  async buildStart() {
    const metadata = JSON.parse(await fsPromises.readFile(resolve(__dirname, 'node_modules/swagger-ui-dist/package.json'), 'utf8'));
    if (metadata.version !== '5.36.0') throw new Error('Review the API explorer before changing Swagger UI 5.36.0');
  },
  transformIndexHtml(html, context) {
    if (basename(context.filename) !== 'api-docs.html') return html;
    return html.replace('__API_DOCS_LEGACY_HASHES__', cspHashes.map(hash => `'sha256-${hash}'`).join(' '));
  },
  async generateBundle() {
    for (const [output, input] of swaggerVendorFiles) {
      this.emitFile({ type: 'asset', fileName: `api-docs-vendor/${output}`,
        source: await fsPromises.readFile(resolve(__dirname, 'node_modules/swagger-ui-dist', input)) });
    }
  },
  configureServer(server) {
    server.middlewares.use(async (request, response, next) => {
      const prefix = '/api-docs-vendor/';
      const pathname = request.url?.split('?')[0] || '';
      if (!pathname.startsWith(prefix)) return next();
      const source = swaggerVendorFiles.get(pathname.slice(prefix.length));
      if (!source) { response.statusCode = 404; response.end(); return; }
      try {
        response.setHeader('Content-Type', source.endsWith('.js') ? 'text/javascript' : source.endsWith('.css') ? 'text/css' : 'text/plain');
        response.end(await fsPromises.readFile(resolve(__dirname, 'node_modules/swagger-ui-dist', source)));
      } catch (error) { next(error); }
    });
  },
});
const configuredLocales = new Set(
  (process.env.LIGHTNVR_WEB_LOCALES || '')
    .split(',')
    .map((locale) => locale.trim())
    .filter(Boolean)
);

if (configuredLocales.size > 0) {
  // English is the runtime fallback and must always be present.
  configuredLocales.add('en');
}

/**
 * Check whether the given filesystem path exists.
 * Returns true if it exists, false if it does not (ENOENT),
 * and rethrows any other error.
 *
 * This centralizes the access/ENOENT handling pattern used
 * across multiple plugins.
 *
 * @param {string} path
 * @returns {Promise<boolean>}
 */
async function pathExists(path) {
  try {
    await fsPromises.access(path);
    return true;
  } catch (err) {
    // ENOENT means the path does not exist; return false.
    if (err && err.code === 'ENOENT') {
      return false;
    }
    // For any other error, rethrow so callers can handle/log appropriately.
    throw err;
  }
}

// Custom plugin to remove "use client" directives
const removeUseClientDirective = () => {
  return {
    name: 'remove-use-client-directive',
    transform(code, id) {
      // Only target files from @preact-signals/query package
      if (id.includes('@preact-signals/query')) {
        // Regex components for matching a single "use client" directive line:
        // - leadingWhitespace: optional spaces/tabs at the start of the line
        // - quoteGroup: opening quote (single or double), captured for reuse
        // - directiveText: the directive text itself, allowing multiple spaces
        // - backreference \\1: matches the same quote used to open the string
        // - optionalSemicolon: optional trailing semicolon
        // - trailingComment: optional inline // comment or /* block comment */
        // - optionalTrailingWhitespace: optional whitespace up to the end of the line
        const leadingWhitespace = '^\\s*';
        const quoteGroup = "(['\"])";
        const directiveText = 'use\\s+client';
        const optionalSemicolon = ';?';
        const trailingComment = '(?:\\s*(?:\\/\\/[^\\n]*|\\/\\*[\\s\\S]*?\\*\\/))?';
        const optionalTrailingWhitespace = '\\s*$';
        const useClientRegex = new RegExp(
          leadingWhitespace +
            quoteGroup +
            directiveText +
            '\\1' +
            optionalSemicolon +
            trailingComment +
            optionalTrailingWhitespace,
          'gm'
        );
        // Remove the "use client" directive (if present) and return the modified code
        const transformedCode = code.replace(useClientRegex, '');
        if (transformedCode !== code) {
          return {
            code: transformedCode,
            // Do not emit a custom sourcemap; allow Vite/Rollup to handle sourcemaps if enabled
            map: null
          };
        }
      }
      return null; // Return null to indicate no transformation needed
    }
  };
};

let resolvedOutDir = resolve(__dirname, 'dist');
const outputDirPlugin = () => ({
  name: 'resolve-output-dir',
  configResolved(config) {
    resolvedOutDir = resolve(config.root || __dirname, config.build.outDir || 'dist');
    resolveSourcemapCleanupGlob(`${resolvedOutDir.replace(/\\/g, '/')}/**/*.map`);
  },
});

const filterLocalesPlugin = () => ({
    name: 'filter-locales',
    async writeBundle() {
      const localesDir = resolve(resolvedOutDir, 'locales');
      if (!(await pathExists(localesDir))) {
        throw new Error(`Locale output directory not found: ${localesDir}`);
      }

      const manifestPath = resolve(localesDir, 'manifest.json');
      const manifest = JSON.parse(await fsPromises.readFile(manifestPath, 'utf8'));
      const availableCodes = new Set(
        (manifest.locales || []).map((locale) => locale.code)
      );
      const unknownLocales = [...configuredLocales].filter(
        (locale) => !availableCodes.has(locale)
      );
      if (unknownLocales.length > 0) {
        throw new Error(`Unknown LIGHTNVR_WEB_LOCALES: ${unknownLocales.join(', ')}`);
      }

      manifest.locales = manifest.locales.filter(
        (locale) => configuredLocales.has(locale.code)
      );
      await fsPromises.writeFile(manifestPath, `${JSON.stringify(manifest, null, 2)}\n`);

      const entries = await fsPromises.readdir(localesDir, { withFileTypes: true });
      await Promise.all(entries.map(async (entry) => {
        if (!entry.isFile() || entry.name === 'manifest.json') {
          return;
        }
        const localeCode = entry.name.replace(/\.(json|png)(\.gz)?$/, '');
        if (localeCode !== entry.name && !configuredLocales.has(localeCode)) {
          await fsPromises.unlink(resolve(localesDir, entry.name));
        }
      }));
    },
});

export default defineConfig({
  // Vite 8 uses Oxc for JSX transforms. Target Preact directly so the build
  // no longer depends on the Babel 7-only @preact/preset-vite package.
  oxc: {
    jsx: {
      runtime: 'automatic',
      importSource: 'preact',
    },
  },

  // Base public path when served in production
  base: './',

  // Configure the build
  build: {
    // Output directory for the build (equivalent to Snowpack's out)
    outDir: 'dist',

    // Enable source maps only if BUILD_SOURCEMAPS env var is set to 'true'
    sourcemap: process.env.SENTRY_AUTH_TOKEN ? 'hidden' : process.env.BUILD_SOURCEMAPS === 'true',

    // Ensure assets are correctly referenced
    assetsDir: 'assets',

    // Clean the output directory before building
    emptyOutDir: true,

    // Ensure CSS is properly extracted and included
    cssCodeSplit: true,

    // Configure esbuild to handle "use client" directives
    commonjsOptions: {
      transformMixedEsModules: true
    },

    // Configure esbuild to ignore specific warnings
    minify: 'esbuild',
    // Removed target: 'es2015' as it's handled by the legacy plugin

    // Rollup options
    rollupOptions: {
      input: {
        // Add all HTML files as entry points
        index: resolve(__dirname, 'index.html'),
        login: resolve(__dirname, 'login.html'),
        recordings: resolve(__dirname, 'recordings.html'),
        settings: resolve(__dirname, 'settings.html'),
        streams: resolve(__dirname, 'streams.html'),
        system: resolve(__dirname, 'system.html'),
        timeline: resolve(__dirname, 'timeline.html'),
        investigation: resolve(__dirname, 'investigation.html'),
        plates: resolve(__dirname, 'plates.html'),
        users: resolve(__dirname, 'users.html'),
        hls: resolve(__dirname, 'hls.html'),
        'api-docs': resolve(__dirname, 'api-docs.html'),
      },
      output: {
        // Ensure CSS files are properly named and placed, with hashes for cache busting
        assetFileNames: (assetInfo) => {
          if (/\.css$/i.test(assetInfo.name)) {
            return `css/[name]-[hash][extname]`;
          }
          return `assets/[name]-[hash][extname]`;
        },
      },
    },
  },

  // Configure the dev server
  server: {
    // Set the port for the dev server (same as Snowpack)
    port: 8080,

    // Don't open the browser on start
    open: false,
  },

  // Configure plugins
  plugins: [
    outputDirPlugin(),
    apiDocsVendorPlugin(),
    ...(process.env.SENTRY_AUTH_TOKEN ? [sentryVitePlugin({
      org: 'opensensor-engineering', project: 'lightnvr-web',
      authToken: process.env.SENTRY_AUTH_TOKEN,
      release: { name: process.env.SENTRY_RELEASE },
      sourcemaps: { filesToDeleteAfterUpload: [sourcemapCleanupGlob] },
    })] : []),
    // Preserve Preact Fast Refresh while Vite/Oxc handles JSX compilation.
    prefresh(),
    // Custom plugin to remove "use client" directives
    removeUseClientDirective(),
    // Theme injection plugin - reads COLOR_THEMES from theme-init.js and injects into HTML
    themeInjectPlugin(),
    // Add legacy browser support with explicit targets unless a constrained
    // package requests a modern-only bundle.
    ...(legacyBrowserSupport ? [legacy({
      targets: ['defaults', 'not IE 11'],
      modernPolyfills: true
    })] : []),
    // Custom plugin to handle non-module scripts
    {
      name: 'handle-non-module-scripts',
      transformIndexHtml(html) {
        // Replace dist/* references with ./* for Vite to process them in a single pass.
        // Alternations: src="dist/js/ | href="dist/css/ | src="dist/img/ | href="dist/img/ |
        //               src="dist/fonts/ | href="dist/fonts/ | href="css/ (no dist/ prefix)
        const pathMap = {
          'src="dist/js/': 'src="./js/',
          'href="dist/css/': 'href="./css/',
          'src="dist/img/': 'src="./img/',
          'href="dist/img/': 'href="./img/',
          'src="dist/fonts/': 'src="./fonts/',
          'href="dist/fonts/': 'href="./fonts/',
          // Also handle direct CSS references without dist/ prefix
          'href="css/': 'href="./css/',
        };

        const transformed = html.replace(
          /src="dist\/js\/|href="dist\/css\/|src="dist\/img\/|href="dist\/img\/|src="dist\/fonts\/|href="dist\/fonts\/|href="css\//g,
          (match) => pathMap[match] || match
        );

        return transformed;
      }
    },
    {
      name: 'handle-missing-app-js',
      // List of HTML files that import a missing ./js/app.js and should be replaced with a no-op module
      resolveId(id, importer) {
        if (
          id === './js/app.js' &&
          importer &&
          MISSING_APP_JS_IMPORTERS.includes(basename(importer))
        ) {
          // Resolve to a virtual empty module to avoid runtime 404/module load failure.
          return '\0virtual:missing-app-js';
        }
      },
      load(id) {
        if (id === '\0virtual:missing-app-js') {
          return 'export {};';
        }
      }
    },
    // Custom plugin to copy CSS files
    {
      name: 'copy-css-files',
      async writeBundle() {
        try {
          // Create dist/css directory if it doesn't exist
          const distCssDir = resolve(resolvedOutDir, 'css');
          await fsPromises.mkdir(distCssDir, { recursive: true });

          // Ensure source css directory exists before reading
          const srcCssDir = resolve(__dirname, 'css');
          const cssDirExists = await pathExists(srcCssDir);
          if (!cssDirExists) {
            console.warn(
              `Source CSS directory "css" (resolved to "${srcCssDir}") does not exist; skipping CSS copy.`
            );
            return;
          }

          const copyFailures = [];

          // Recursively copy all *.css files under web/css/ to dist/css/,
          // preserving subdirectory structure. Needed so native @import paths
          // like './theme/scrollbar.css' (UXD T4) resolve at runtime from the
          // dist/ output without inlining the CSS into main.css.
          async function copyCssTree(srcDir, destDir) {
            await fsPromises.mkdir(destDir, { recursive: true });
            const entries = await fsPromises.readdir(srcDir, { withFileTypes: true });
            for (const entry of entries) {
              const srcPath = resolve(srcDir, entry.name);
              const destPath = resolve(destDir, entry.name);
              if (entry.isDirectory()) {
                await copyCssTree(srcPath, destPath);
                continue;
              }
              if (!entry.isFile() || !entry.name.endsWith('.css')) {
                continue;
              }
              try {
                await fsPromises.copyFile(srcPath, destPath);
                const rel = destPath.slice(resolvedOutDir.length + 1);
                console.log(`Copied ${entry.name} to ${rel}`);
              } catch (copyError) {
                console.error(`Error copying CSS file ${srcPath} to ${destPath}:`, copyError);
                copyFailures.push({ srcPath, destPath });
              }
            }
          }

          await copyCssTree(srcCssDir, distCssDir);

          if (copyFailures.length > 0) {
            const failedFiles = copyFailures
              .slice(0, 5)
              .map(({ srcPath, destPath }) => `"${srcPath}" -> "${destPath}"`)
              .join(', ');
            throw new Error(
              `Failed to copy ${copyFailures.length} CSS file(s). Build output is incomplete. Examples: ${failedFiles}`
            );
          }
        } catch (error) {
          console.error('Error copying CSS files:', error);
          throw error;
        }
      }
    },
    // Custom plugin to copy img files
    {
      name: 'copy-img-files',
      async writeBundle() {
        try {
          // Create dist/img directory if it doesn't exist
          const distImgDir = resolve(resolvedOutDir, 'img');
          await fsPromises.mkdir(distImgDir, { recursive: true });

          // Check if img directory exists using shared helper
          const imgDirExists = await pathExists(resolve(__dirname, 'img'));
          if (!imgDirExists) {
            console.log('No img directory found, skipping');
            return;
          }

          // Read all entries from img (files and possibly subdirectories)
          const imgEntries = await fsPromises.readdir(resolve(__dirname, 'img'), { withFileTypes: true });
          const copyFailures = [];

          // Copy each image file to dist/img, skipping subdirectories and non-file entries
          for (const entry of imgEntries) {
            if (!entry.isFile()) {
              continue;
            }
            const file = entry.name;
            try {
              await fsPromises.copyFile(
                  resolve(__dirname, 'img', file),
                  resolve(distImgDir, file)
              );
              console.log(`Copied ${file} to ${distImgDir}/`);
            } catch (err) {
              console.error(`Failed to copy ${file} to ${distImgDir}/:`, err);
              copyFailures.push(file);
            }
          }
          if (copyFailures.length > 0) {
            throw new Error(`Failed to copy ${copyFailures.length} image file(s): ${copyFailures.slice(0, 5).join(', ')}`);
          }
        } catch (error) {
          console.error('Error copying img files:', error);
          throw error;
        }
      }
    },
    ...(configuredLocales.size > 0 ? [filterLocalesPlugin()] : []),
    // Gzip compression for static assets - generates .gz files alongside originals
    viteCompression({
      verbose: true,
      disable: false,
      // Only compress files larger than 1 KiB to avoid wasting gzip overhead on tiny assets
      threshold: MIN_COMPRESSION_SIZE_BYTES,
      algorithm: 'gzip',
      ext: '.gz',
      // Compress JS, CSS, HTML, JSON, and SVG files
      filter: /\.(js|css|html|json|svg)$/i,
    }),
  ],

  // Configure CSS
  css: {
    // PostCSS configuration is loaded from postcss.config.js
    postcss: true,
  },
  dev: {
    sourcemap: { css: process.env.BUILD_SOURCEMAPS === 'true' },
  },

  // Preserve the directory structure
  publicDir: 'public',

  // Resolve configuration
  resolve: {
    alias: {
      // Add aliases for source asset paths (JS, CSS, images, fonts)
      '@js': resolve(__dirname, 'js'),
      '@css': resolve(__dirname, 'css'),
      '@img': resolve(__dirname, 'img'),
      '@fonts': resolve(__dirname, 'fonts'),

      // Add React to Preact aliases
      'react-dom/test-utils': 'preact/test-utils',
      'react/jsx-runtime': 'preact/jsx-runtime',
      'react-dom': 'preact/compat',
      'react': 'preact/compat'
    },
  },
});
