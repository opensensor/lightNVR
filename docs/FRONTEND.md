# LightNVR Frontend Architecture

This document describes the frontend architecture of the LightNVR web interface.

## Overview

The LightNVR frontend is a multi-page application built with modern web technologies:

- **Preact** for lightweight component-based UI (React-compatible)
- **Tailwind CSS** for utility-first styling with dark mode and theme customization
- **Vite** for build tooling, bundling, and development server
- **@preact-signals/query** (Preact adapter over TanStack Query) for data fetching and caching
- **HLS.js** for HLS video playback
- **WebRTC/MSE** for low-latency live viewing via the authenticated go2rtc proxy
- **TypeScript** for page modules, API helpers, types, and component code

There are 12 HTML entry points at `web/*.html`, each loading a matching page module
from `web/js/pages/`:

| HTML entry | Page module | Feature |
| --- | --- | --- |
| `index.html` | `index-page.tsx` | Live view |
| `recordings.html` | `recordings-page.tsx` | Recording browser |
| `streams.html` | `streams-page.tsx` | Stream management |
| `settings.html` | `settings-page.tsx` | System settings |
| `system.html` | `system-page.tsx` | System info and logs |
| `users.html` | `users-page.tsx` | User management |
| `timeline.html` | `timeline-page.tsx` | Timeline playback |
| `investigation.html` | `investigation-page.tsx` | Multi-camera investigation workspace |
| `plates.html` | `plates-page.tsx` | License-plate search |
| `hls.html` | `hls-page.tsx` | Direct HLS viewer |
| `login.html` | `login-page.tsx` | Authentication |
| `api-docs.html` | `api-docs-page.ts` | OpenAPI explorer |

## Directory Structure

```
web/
├── *.html                            # HTML entry points (12 pages)
├── css/                              # Stylesheets
├── public/locales/                   # 19 UI locale JSON files + manifest.json
├── js/
│   ├── api/                          # Typed API helpers and contract error utilities
│   ├── components/
│   │   └── preact/                   # Preact components
│   │       ├── LiveView.tsx          # Live camera grid
│   │       ├── WebRTCVideoCell.tsx   # WebRTC video player
│   │       ├── HLSVideoCell.tsx      # HLS video player
│   │       ├── MSEVideoCell.tsx      # MSE video player
│   │       ├── PlaybackTransportCell.tsx
│   │       ├── RecordingsView.tsx    # Recording browser
│   │       ├── StreamsView.tsx       # Stream list
│   │       ├── StreamConfigModal.tsx # Stream config with zones and detection engines
│   │       ├── SettingsView.tsx      # System settings
│   │       ├── SystemView.tsx        # System dashboard
│   │       ├── UsersView.tsx         # User management
│   │       ├── LoginView.tsx         # Login form
│   │       ├── AuthGate.tsx          # Authentication/forced-password gate
│   │       ├── SetupWizard.tsx       # First-run setup
│   │       ├── HealthView.tsx        # Host/container/hardware health
│   │       ├── FleetView.tsx         # Fleet explorer and saved views
│   │       ├── EventRoutingView.tsx  # Event destinations/routes
│   │       ├── ZoneEditor.tsx        # Detection zone editor
│   │       ├── DetectionOverlay.tsx  # Detection overlay
│   │       ├── DetectionClassifications.tsx
│   │       ├── PTZControls.tsx       # Pan-Tilt-Zoom controls
│   │       ├── FisheyeEptzCanvas.tsx # WebGL2 fisheye dewarping
│   │       ├── DayNightControl.tsx
│   │       ├── ThemeCustomizer.tsx   # Theme/dark mode
│   │       ├── SnapshotManager.tsx   # Camera snapshots
│   │       ├── FullscreenManager.tsx # Fullscreen video
│   │       ├── BatchDeleteModal.tsx  # Batch recording delete
│   │       ├── BatchDownloadModal.tsx
│   │       ├── Toast.tsx, ToastContainer.tsx
│   │       ├── Header.tsx, Footer.tsx
│   │       ├── UI.tsx                # Shared UI primitives
│   │       ├── recordings/           # Recording table, filters, pagination, playback notice, tags overlay
│   │       ├── investigation/        # Investigation view, bookmarks, actions, playback scrub
│   │       ├── lpr/                  # License-plate search components
│   │       ├── settings/             # Settings tabs (general, storage, auth, detection, go2rtc, health, MQTT, workspaces, advanced)
│   │       ├── system/               # Logs, memory/storage, network, health, controls
│   │       ├── timeline/             # Timeline page, player, segments, ruler, cursor, controls
│   │       ├── fleet/                # Fleet explorer, saved views, layouts, collections
│   │       ├── events/               # Event destinations/routes
│   │       ├── health/               # Health dashboard components
│   │       └── users/                # User/role/access-policy, TOTP, API key, audit modals
│   ├── hooks/                        # Shared hooks such as useAsyncAction, useEscapeKey
│   ├── pages/                        # Page entry modules (one per HTML entry point)
│   ├── types/                        # Core, fleet, recordings, settings, streams, system, etc.
│   ├── utils/                        # Auth, DOM, URL, settings, live-view, playback, theme, zone geometry helpers
│   ├── i18n.ts                       # Locale selection and translation loader
│   ├── fetch-utils.ts                # HTTP fetch helpers
│   ├── query-client.ts               # @preact-signals/query integration and hooks
│   ├── request-queue.ts              # Client-side request queue
│   ├── sentry.ts                     # Optional Sentry initialization
│   ├── url-param-handler.ts          # URL parameter management
│   └── version.js                    # Version info
└── generated/api/                    # Generated OpenAPI TypeScript types and runtime validators
```

## Tailwind CSS Integration

Tailwind CSS is a utility-first CSS framework that allows for rapid UI development with predefined utility classes. In LightNVR, Tailwind is used for all styling needs.

### Key Features

- **Utility Classes**: Using classes like `flex`, `p-4`, `text-lg` directly in HTML
- **Responsive Design**: Built-in responsive utilities like `md:flex-row`
- **Dark Mode Support**: Using `dark:` variant for dark mode styles
- **Custom Components**: Consistent styling for buttons, cards, and other UI elements

### Example

```html
<div class="p-4 bg-white dark:bg-gray-800 rounded-lg shadow">
  <h2 class="text-xl font-bold mb-4">Recordings</h2>
  <div class="flex flex-col md:flex-row gap-4">
    <!-- Content here -->
  </div>
</div>
```

## Preact Components

Preact is a lightweight alternative to React with the same modern API. It is used to create reusable UI components throughout the application.

### Key Components

- **LiveView**: Live camera grid with WebRTC, MSE, and HLS video cells
- **RecordingsView**: Recording browser with filtering, pagination, batch operations, tags, downloads, and protection
- **StreamsView**: Stream list with CRUD, ONVIF discovery, detection engines, retention, and connection testing
- **StreamConfigModal**: Stream configuration with detection zone editor and PTZ settings
- **SettingsView**: Tabbed system configuration including go2rtc, MQTT, ONVIF, health, storage targets/policies, authentication, and workspaces
- **SystemView**: System dashboard with logs, memory/storage info, health, observation pipeline, and restart controls
- **UsersView**: User management with access policies, roles, API keys, TOTP/MFA setup, audit history, and password controls
- **TimelinePage**: Timeline-based recording playback with segments, ruler, cursor, and speed controls
- **InvestigationView**: Multi-camera investigation workspace with bookmarks and metadata/timeline search
- **PlateSearch components**: License-plate filtering and export workflows
- **FleetView**: Fleet querying, saved views, layouts, collections, and bulk actions
- **EventRoutingView**: Event destinations, routes, and delivery state
- **HealthView**: Host, container, and hardware health overview
- **PTZControls**: Pan-Tilt-Zoom camera controls with presets
- **DayNightControl**: Camera day/night IR mode control
- **ZoneEditor**: Detection zone polygon editor
- **DetectionOverlay**, **DetectionClassifications**: Detection result overlays and classification review
- **ThemeCustomizer**: Theme selection and dark mode toggle
- **UI**: Shared UI primitives (modals, buttons, form elements)

### Component Example

```typescript
import { h } from 'preact';
import { useState } from 'preact/hooks';

export function StreamCard({ stream, onToggle, onEdit, onDelete }) {
  const [isExpanded, setIsExpanded] = useState(false);

  return (
    <div class="bg-white dark:bg-gray-800 rounded-lg shadow p-4 mb-4">
      <div class="flex justify-between items-center">
        <h3 class="text-lg font-medium">{stream.name}</h3>
        <div class="flex space-x-2">
          <button
            onClick={() => onToggle(stream.name)}
            class={`px-3 py-1 rounded ${stream.enabled
              ? 'bg-green-600 text-white'
              : 'bg-gray-300 dark:bg-gray-600'}`}
          >
            {stream.enabled ? 'Enabled' : 'Disabled'}
          </button>
          <button
            onClick={() => setIsExpanded(!isExpanded)}
            class="p-1 rounded-full hover:bg-gray-200 dark:hover:bg-gray-700"
          >
            <svg class="w-5 h-5" fill="currentColor" viewBox="0 0 20 20">
              {/* SVG path */}
            </svg>
          </button>
        </div>
      </div>

      {isExpanded && (
        <div class="mt-4 border-t pt-4 dark:border-gray-700">
          <p>URL: {stream.url}</p>
          <p>Resolution: {stream.width}x{stream.height} @ {stream.fps}fps</p>
          <div class="mt-4 flex space-x-2">
            <button
              onClick={() => onEdit(stream)}
              class="px-3 py-1 bg-blue-600 text-white rounded"
            >
              Edit
            </button>
            <button
              onClick={() => onDelete(stream.name)}
              class="px-3 py-1 bg-red-600 text-white rounded"
            >
              Delete
            </button>
          </div>
        </div>
      )}
    </div>
  );
}
```

## State Management

State management uses Preact hooks and the `@preact-signals/query` adapter over TanStack Query:

- **@preact-signals/query**: Primary data-fetching and server-state caching layer. Handles loading states, error handling, retries, cache invalidation, and stale-while-revalidate patterns.
- **useState / useEffect**: For component-local UI state (modals, forms, toggles)
- **useCallback / useMemo**: For memoized callbacks and computed values
- **useRef**: For DOM element references and persistent values across renders

### Data Fetching Hooks

The `query-client.ts` module wraps TanStack Query's hooks and `enhancedFetch` (automatic timeout, retries, auth redirect on 401). It exports:

- `useQuery(options)` or `useQuery(queryKey, url, fetchOptions?, queryOptions?)` — declarative data fetching with caching
- `useMutation(options)` — for POST/PUT/DELETE operations
- `usePostMutation(url, fetchOptions?, mutationOptions?)`
- `usePutMutation(url, fetchOptions?, mutationOptions?)`
- `useDeleteMutation(url, fetchOptions?, mutationOptions?)`
- `useQueryClient()` — access the query client for cache invalidation
- `prefetchQuery(queryKey, url, fetchOptions?, queryOptions?)`
- `invalidateQueries(queryKey)`, `setQueryData(queryKey, updater)`, `getQueryData(queryKey)`
- `queryClient` — shared `QueryClient` instance

### Example: Fetching Streams

```typescript
import { useQuery } from '../../query-client.ts';

const { data, isLoading, error } = useQuery(
  ['streams'],
  '/api/streams',
  { timeout: 10000, retries: 2, retryDelay: 1000 }
);
```

### Example: Mutation with Cache Invalidation

```typescript
import { useMutation, useQueryClient } from '../../query-client.ts';

const queryClient = useQueryClient();
const saveMutation = useMutation({
  mutationFn: async (streamData) => {
    const response = await fetch(`/api/streams/${encodeURIComponent(streamData.name)}`, {
      method: 'PUT',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(streamData)
    });
    return response.json();
  },
  onSuccess: () => {
    queryClient.invalidateQueries({ queryKey: ['streams'] });
  }
});
```

## API Integration

The frontend communicates with the backend through a layered fetch architecture:

1. **`fetch-utils.ts`** — `enhancedFetch()` wraps the native Fetch API with timeouts, retries, abort controller support, and automatic 401 → login redirect. `fetchJSON()` adds JSON parsing.
2. **`query-client.ts`** — Wraps `enhancedFetch` in `@preact-signals/query` hooks for declarative data fetching with caching and automatic background refetching.
3. **`api/` and `types/`** — Typed API helpers and interfaces; generated OpenAPI types/validators from `web/generated/api/` back the typed contracts and API explorer.
4. **Components** — Use `useQuery` / mutation hooks for server communication. Direct `fetch()` calls are avoided where typed query/API helpers exist.

Session cookies (`credentials: 'same-origin'`) are automatically included in all requests.

## Responsive Design

The LightNVR frontend is designed to be responsive and work well on devices of all sizes, from mobile phones to desktop monitors. This is achieved through:

- Tailwind's responsive utilities (`sm:`, `md:`, `lg:` prefixes)
- Flexible layouts using CSS Grid and Flexbox
- Mobile-first design approach
- Media queries for specific breakpoints

### Example: Responsive Layout

```html
<div class="recordings-layout flex flex-col md:flex-row gap-4">
  <!-- Sidebar for filters -->
  <aside class="w-full md:w-64 bg-white dark:bg-gray-800 rounded-lg shadow p-4">
    <!-- Filters content -->
  </aside>

  <!-- Main content area -->
  <div class="flex-1">
    <!-- Recordings content -->
  </div>
</div>
```

## Dark Mode Support

The LightNVR frontend supports both light and dark modes, using Tailwind's dark mode utilities. The mode can be toggled by the user and is persisted across sessions; `utils/theme-init.js` applies the selected theme before paint.

### Example: Dark Mode Toggle

```typescript
function DarkModeToggle() {
  const [isDarkMode, setIsDarkMode] = useState(
    document.documentElement.classList.contains('dark')
  );

  const toggleDarkMode = () => {
    if (isDarkMode) {
      document.documentElement.classList.remove('dark');
      localStorage.theme = 'light';
    } else {
      document.documentElement.classList.add('dark');
      localStorage.theme = 'dark';
    }
    setIsDarkMode(!isDarkMode);
  };

  return (
    <button
      onClick={toggleDarkMode}
      class="p-2 rounded-full bg-gray-200 dark:bg-gray-700"
      title="Toggle dark mode"
    >
      {isDarkMode ? (
        <svg class="w-5 h-5" fill="currentColor" viewBox="0 0 20 20">
          {/* Sun icon */}
        </svg>
      ) : (
        <svg class="w-5 h-5" fill="currentColor" viewBox="0 0 20 20">
          {/* Moon icon */}
        </svg>
      )}
    </button>
  );
}
```

## Localization

The web UI ships 19 locales (`en`, `es`, `de`, `fr`, `fil`, `it`, `ja`, `ko`, `zh`, `zh-TW`, `pt-BR`, `pt-PT`, `nl`, `pl`, `tr`, `uk`, `ru`, `ar`, `sv`) under `web/public/locales/`. `i18n.ts` loads `manifest.json`, falls back to English, remembers the user's locale preference, and fetches the selected locale table. The `api-docs` page also loads localized OpenAPI explorer UI strings.

## Performance Optimizations

Several performance optimizations are implemented in the frontend:

- **Preact over React**: ~3KB virtual DOM library with identical API, significantly smaller than React
- **@preact-signals/query Caching**: Server data cached with configurable stale times, reducing redundant API calls
- **Vite Build**: Multi-entry tree-shaking, code splitting, and minification for optimized production bundles
- **Memoization**: Using `useCallback` and `useMemo` to prevent unnecessary re-renders
- **Request Deduplication**: TanStack Query's adapter deduplicates concurrent requests for the same data
- **Abort Controllers**: Fetch requests are cancellable via AbortController to prevent stale responses
- **Low-memory HLS settings**: `HLSVideoCell` keeps a small forward buffer and zero back-buffer for concurrent tiles
- **Efficient Rendering**: Using keys for list items and optimizing render cycles

## Accessibility

The LightNVR frontend is designed with accessibility in mind:

- Proper semantic HTML elements
- ARIA attributes where appropriate
- Keyboard navigation support
- Sufficient color contrast
- Focus management for modals and dialogs
- Shared `utils/a11y.ts`, `utils/reduceMotion.ts`, and touch-target considerations for mobile layouts

## Browser Compatibility

The frontend is compatible with modern browsers:

- Chrome/Edge (latest 2 versions)
- Firefox (latest 2 versions)
- Safari (latest 2 versions)

Internet Explorer is not supported. WebRTC features require browser support for RTCPeerConnection.

## Future Enhancements

Planned enhancements for the frontend:

1. **Progressive Web App (PWA)** capabilities for offline access

Application state polling uses HTTP refresh via query hooks; live playback signaling and media use go2rtc's authenticated WebSocket/WebRTC routes through LightNVR's proxy.
