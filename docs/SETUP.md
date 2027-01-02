# First-Run Setup (Setup Token)

LightNVR never creates a default administrator account with a known password. On a
fresh install (no user accounts in the database **and** no `[web] password` set in the
configuration file), the server issues a **one-time setup token** at startup instead.

## How it works

1. On first start, LightNVR prints a banner to the log containing the token:

   ```
   ***  Fresh install detected - setup required            ***
   ***  One-time setup token (valid until restart):       ***
   ***    9f2c1e...                                       ***
   ***  Complete setup at / with this token           ***
   ```

   With Docker, read it with `docker logs <container>` (or the platform's log viewer).
   The token is printed whatever `log_level` is set to. It goes to every configured log
   output (console, log file, syslog) and nowhere else: not the database, the
   configuration file, or the setup API.

2. Open the web UI. Until setup is complete, the only API endpoints that answer are
   `/api/setup/*` and `/api/health*`; everything else returns `403`. The setup wizard
   asks for the **setup token** and the new **administrator password** (8 to 63 UTF-8 bytes;
   15 or more characters is recommended). Well-known passwords such as `password123` are
   refused. Opening `/login.html` first takes you to the wizard.

3. The wizard sends `POST /api/setup/complete` with `{"token": "...", "password": "..."}`.
   On success (`200`) the admin account is created with the password you chose, setup is
   marked complete, and the token is burned. On a wrong token you get `403`; nothing
   changes and you can retry.

4. Sign in with `admin` and the password you chose.

## Token properties

- **Single use** — it is burned when setup completes. Replaying it returns `403`.
- **Memory only** — only a SHA-256 hash of the token is kept; the raw token is never
  persisted. Restarting LightNVR invalidates the token, and a **new** token is printed
  on the next start.
- **Constant-time comparison** — token checks are not timing-oracles.
- **Bounded audit trail** — denied attempts are logged and audited, up to 10 per minute, so
  a network scanner cannot fill the disk. A correct token is always accepted.
- If the server cannot generate a token (RNG failure), setup fails closed: the setup
  endpoint returns `503` and no default credentials are created.

## Losing the token

If the token is lost or the log line scrolled away, restart LightNVR. A new one-time
token is printed on the next start. There is no way to recover the previous token.

## Recovering a lost administrator

If the database has accounts but no administrator (no active administrator and no account
named `admin`), LightNVR issues a setup token at startup in the same way. Existing users can
still sign in and the API stays available. The login page shows a **Recover access with the
setup token** link; the token from the log creates a new `admin` account with the password
you choose. See
[Authentication Issues](TROUBLESHOOTING.md#authentication-issues) for the full procedure.

## Authentication disabled and demo mode

With `auth_enabled = false` or `demo_mode = true` nothing is gated and the wizard does not ask
for the token. If you later turn authentication on without having created an account, the
token prompt appears then. Use the token already in the log, or restart for a new one.

## Unattended / automated installs

If you deploy unattended and cannot paste a token from the log, set `password` in the
`[web]` section **before the first start**:

```ini
[web]
password = <a strong password>
```

The `password` setting is only read when the admin account is created. When it is set,
no setup token is issued and the account is created with that password at first start.
Afterwards it is ignored; manage users in the web UI. The value `admin`, which older Docker
images wrote into the configuration, is treated as unset. Installs that already have user
accounts (upgrades, existing databases) are unaffected and never see a token.

## If setup appears to fail

- **`403` on `/api/setup/complete`** — the token is wrong or was already used. Re-read
  the log line, or restart to get a fresh token.
- **`503` on `/api/setup/complete`** — the server could not issue a token (RNG failure
  at bootstrap). Restart the service; if it persists, check the log for the
  `could not generate the one-time setup token` error.
- **The wizard is not shown** — the instance is not a fresh install (setup is already
  complete, or users already exist). `GET /api/setup/status` reports
  `setup_token_required` so you can confirm which.
- **`503` with "temporarily unavailable"** — LightNVR could not read its accounts from the
  database, so it cannot tell whether setup is needed. Nobody is signed out; retry, and check
  the log if it persists.
- **`400` on `/api/setup/complete`** — the password is too short, too long, or a well-known
  one. The token is still valid; choose another password.

## Home Assistant add-on

When LightNVR runs as a Home Assistant add-on (`lightnvr-hassio-addons`), the token is
printed to the add-on log. The add-on is expected to surface it (for example in the
add-on log/page) so you do not have to dig through raw logs; surfacing it from the
add-on side is tracked in the `lightnvr-hassio-addons` repository and is out of scope
for LightNVR itself. See [HOME_ASSISTANT.md](HOME_ASSISTANT.md).
