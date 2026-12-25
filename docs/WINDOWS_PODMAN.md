# Running LightNVR on Windows with Podman + WSL2

*Reviewed for LightNVR 0.51.1 (2026-12-23).*

LightNVR is Linux software. There is no native Windows build and none is planned — on
Windows you run the published Linux container. This guide uses **Podman** with the
**WSL2** backend, which is the lightest way to do that: no background desktop service,
no daemon running as SYSTEM, and no subscription requirement for commercial use.

If you already run Docker Desktop and are happy with it, [DOCKER.md](DOCKER.md) applies
unchanged — everything below is Podman-specific setup around the same image.

**Time to first camera: about 20 minutes**, most of it waiting on downloads.

---

## Before you start

| Requirement | Notes |
|---|---|
| Windows 11 | Podman's WSL backend requires Windows 11 or later. |
| Hardware virtualization enabled | Check Task Manager → Performance → CPU → "Virtualization: Enabled". Enable in UEFI/BIOS if not. |
| ~10 GB free on `C:` | For WSL, the image, and headroom. Recordings need much more — see [Storage](#storage-decide-this-before-you-start). |
| Cameras reachable by IP | RTSP/ONVIF over your LAN. USB webcams are **not** supported through WSL2. |

A note on expectations: this runs a 24/7 recorder on a desktop OS. Windows sleeping,
updating, or rebooting stops your recordings. [Keeping it running](#keeping-it-running)
covers what to change.

---

## 1. Install WSL2

Open PowerShell **as Administrator**:

```powershell
wsl --install --no-distribution
wsl --update
```

Reboot if prompted, then confirm you are on WSL 2:

```powershell
wsl --version
```

You do not need to install Ubuntu or any other distribution. Podman creates and manages
its own.

## 2. Install Podman

In a normal (non-admin) PowerShell:

```powershell
winget install RedHat.Podman
```

Close and reopen PowerShell so `podman` lands on your `PATH`, then:

```powershell
podman --version
```

If you prefer a GUI — and you probably do for the autostart setting later — install
Podman Desktop as well:

```powershell
winget install RedHat.Podman-Desktop
```

## 3. Size the WSL VM

Podman's WSL backend shares one VM with all your WSL distributions, so its CPU and memory
come from WSL's global config, **not** from `podman machine set`. By default WSL will take
up to 50% of your RAM, which is more than LightNVR needs and more than you probably want a
background recorder holding.

Create `%UserProfile%\.wslconfig`:

```ini
[wsl2]
memory=4GB
processors=4
```

4 GB is comfortable for a handful of cameras with detection enabled. Raise it if you run
many streams or see the container getting OOM-killed.

Apply it:

```powershell
wsl --shutdown
```

## 4. Create the Podman machine

```powershell
podman machine init
podman machine start
podman info
```

`podman machine init` creates a WSL distribution named `podman-machine-default`. The
machine runs **rootless** by default, which is what you want — LightNVR's ports are all
above 1023, so nothing here needs root.

---

## Storage: decide this before you start

This is the one decision that is painful to undo, so make it deliberately.

**Do not put LightNVR's database or recordings on a `C:\` path.** Windows drives are
exposed inside WSL through DrvFs (`/mnt/c`), which is slow for the small synchronous
writes SQLite makes and does not implement POSIX file locking the way SQLite expects.
That combination is how you get a corrupted database, and continuous video writes through
DrvFs will underperform badly on top of it.

Use **named volumes** instead. They live on the ext4 filesystem inside the WSL virtual
disk and behave exactly like they would on a Linux host:

```powershell
podman volume create lightnvr-config
podman volume create lightnvr-data
```

**Where does that actually live?** Inside the WSL virtual disk on `C:`, which grows on
demand up to 1 TB by default. You can browse it from Explorer at:

```
\\wsl.localhost\podman-machine-default\home\user\.local\share\containers\storage\volumes\
```

**If you want recordings on a different, bigger drive**, do not bind-mount `D:\` into the
container — move the whole WSL distribution to that drive instead, so everything stays on
ext4:

```powershell
podman machine stop
wsl --manage podman-machine-default --move D:\wsl\podman
podman machine start
```

---

## 5. Choose how you will reach the web UI

Podman on Windows publishes container ports **against localhost (127.0.0.1) only**. So
`http://localhost:8080` works on the Windows machine itself and nothing else on your
network can reach it. For an NVR you almost certainly want to view it from a phone or
another PC. Pick one of these two.

### Option A — Mirrored networking (recommended)

On Windows 11 22H2 or later, WSL's mirrored mode lets other devices on your LAN
reach published ports when the firewall allows it. Podman's isolated container
network can still block multicast discovery. Use the unicast sweep described in
[Adding cameras](#7-adding-cameras) in both networking modes.

Add to `%UserProfile%\.wslconfig`:

```ini
[wsl2]
memory=4GB
processors=4
networkingMode=mirrored
```

Keep Hyper-V's default inbound policy restrictive, and add only the inbound rules
LightNVR needs, in PowerShell **as Administrator**:

```powershell
# Restrict to trusted LAN sources and Private profile (adjust CIDR to your LAN)
# Example trusted subnet: 192.168.1.0/24

# Allow LightNVR Web UI/API
New-NetFirewallHyperVRule -Name 'LightNVR-HTTP' -DisplayName 'LightNVR HTTP' -Direction Inbound -VMCreatorId '{40E0AC32-46A5-438A-A0B2-2B479E8F2E90}' -Protocol TCP -LocalPorts 8080 -RemoteAddresses '192.168.1.0/24' -Profile Private

# If you expose RTSP from LightNVR, allow that too
New-NetFirewallHyperVRule -Name 'LightNVR-RTSP' -DisplayName 'LightNVR RTSP' -Direction Inbound -VMCreatorId '{40E0AC32-46A5-438A-A0B2-2B479E8F2E90}' -Protocol TCP -LocalPorts 8554 -RemoteAddresses '192.168.1.0/24' -Profile Private

# If you use WebRTC from LightNVR, allow signaling/media on 8555 (TCP + UDP)
New-NetFirewallHyperVRule -Name 'LightNVR-WebRTC-TCP' -DisplayName 'LightNVR WebRTC TCP' -Direction Inbound -VMCreatorId '{40E0AC32-46A5-438A-A0B2-2B479E8F2E90}' -Protocol TCP -LocalPorts 8555 -RemoteAddresses '192.168.1.0/24' -Profile Private
New-NetFirewallHyperVRule -Name 'LightNVR-WebRTC-UDP' -DisplayName 'LightNVR WebRTC UDP' -Direction Inbound -VMCreatorId '{40E0AC32-46A5-438A-A0B2-2B479E8F2E90}' -Protocol UDP -LocalPorts 8555 -RemoteAddresses '192.168.1.0/24' -Profile Private
```

Restart WSL for both to take effect:

```powershell
wsl --shutdown
podman machine start
```

### Option B — NAT with port forwarding

If mirrored mode causes trouble (it can interact badly with some VPN clients), stay on
the default NAT mode and forward the web port from the host:

Do **not** enable external forwarding yet. First complete [6. Run LightNVR](#6-run-lightnvr),
sign in on `http://127.0.0.1:8080`, and change the default `admin/admin` credentials.

After the password is changed, open **PowerShell as Administrator** and add a scoped
port proxy + firewall rule for your trusted LAN only:

```powershell
# Replace these with values for your environment
$ListenAddress = "192.168.1.10"      # Host interface IP to expose (not 0.0.0.0)
$TrustedSubnet = "192.168.1.0/24"    # Only clients from this subnet can connect

netsh interface portproxy add v4tov4 listenport=8080 listenaddress=$ListenAddress connectport=8080 connectaddress=127.0.0.1
New-NetFirewallRule -DisplayName "LightNVR Web UI (Private LAN)" -Direction Inbound -Protocol TCP -LocalPort 8080 -Profile Private -RemoteAddress $TrustedSubnet -Action Allow
```

For each additional TCP port, such as 8555, add a port proxy and a matching
firewall rule. Give the rule a unique display name, keep the Private profile,
and use `-RemoteAddress $TrustedSubnet`. The proxy forwards TCP only. For WebRTC
over UDP on 8555, use mirrored networking or another UDP-capable solution.

With NAT, **ONVIF auto-discovery by multicast will not work** — see
[Adding cameras](#7-adding-cameras).

---

## 6. Run LightNVR

Replace `192.168.1.0/24` with your actual camera network and set your timezone:

```powershell
podman run -d `
  --name lightnvr `
  --restart always `
  -p 127.0.0.1:8080:8080 `
  -p 8554:8554 `
  -p 8555:8555 `
  -p 8555:8555/udp `
  -v lightnvr-config:/etc/lightnvr `
  -v lightnvr-data:/var/lib/lightnvr/data `
  -e TZ=America/New_York `
  -e LIGHTNVR_ONVIF_NETWORK=192.168.1.0/24 `
  ghcr.io/opensensor/lightnvr:latest
```

(Those are PowerShell backticks for line continuation, not quotes. In CMD, use `^`, or
just put it all on one line.)

The `-p 127.0.0.1:8080:8080` mapping keeps the web UI local-only for first start. After
you change the default password, recreate the container with a non-loopback bind if you
want LAN access:

```powershell
podman rm -f lightnvr
podman run -d `
  --name lightnvr `
  --restart always `
  -p 8080:8080 `
  -p 8554:8554 `
  -p 8555:8555 `
  -p 8555:8555/udp `
  -v lightnvr-config:/etc/lightnvr `
  -v lightnvr-data:/var/lib/lightnvr/data `
  -e TZ=America/New_York `
  -e LIGHTNVR_ONVIF_NETWORK=192.168.1.0/24 `
  ghcr.io/opensensor/lightnvr:latest
```

Watch it come up:

```powershell
podman logs -f lightnvr
```

Then open **http://localhost:8080**.

> **Change the password immediately.** The container ships with `admin` / `admin` and the
> web server binds to `0.0.0.0`. Keep the initial mapping on `127.0.0.1` only, complete
> first login, and verify the password change before exposing port 8080 to your LAN.
> Those credentials are all that stands in front of your cameras until you replace them.

### Ports, and which ones you actually need

| Port | Purpose | Needed? |
|---|---|---|
| 8080 | Web UI and API | Always |
| 1984 | Internal go2rtc API | No — use authenticated same-origin proxy routes |
| 8554 | RTSP restream | No (managed go2rtc binds this to loopback inside the container) |
| 8555 TCP+UDP | WebRTC | Only for low-latency live view from other devices |

> Managed go2rtc binds `8554` to loopback inside the container. Publishing/mapping `8554`
> in Podman run or Quadlet does not create an externally usable RTSP restream endpoint.
> If you need external RTSP access, configure and use the direct-playback endpoint
> documented in `CONFIGURATION.md`.

---

## 7. Adding cameras

`LIGHTNVR_ONVIF_NETWORK` is what makes discovery work from inside a container. LightNVR
sweeps that CIDR range with unicast probes, which crosses NAT fine — this is why it is set
in the run command above, and why it should be set correctly in both NAT and mirrored mode.
LightNVR can also use multicast WS-Discovery, but mirrored WSL networking alone does not
make multicast discovery work through Podman's default isolated container network.
Multicast discovery requires an additional multicast-capable container networking setup.

So:

- **Mirrored mode** — keep `LIGHTNVR_ONVIF_NETWORK` set and use **Settings → ONVIF Discovery**.
  Unicast sweep remains the reliable path unless you also configure multicast-capable
  container networking.
- **NAT mode** — set `LIGHTNVR_ONVIF_NETWORK` to the right subnet and discovery still
  works via the unicast sweep. If a camera does not appear, add it manually by RTSP URL.

Outbound connections to cameras work in either mode. NAT only breaks *discovery*, never
recording.

---

## Keeping it running

Four separate things can stop your recorder. Handle all four.

**1. The container.** `--restart always` is already in the run command. Make sure the
service that acts on it is enabled inside the machine:

```powershell
podman machine ssh 'systemctl --user enable --now podman-restart.service'
podman machine ssh 'sudo loginctl enable-linger $USER'
```

**2. The Podman machine.** It does not start itself when you log in. The simplest fix is
Podman Desktop → **Settings → Preferences**, and enable the login/engine autostart
options. Without a GUI, create a logon task:

```powershell
$action  = New-ScheduledTaskAction -Execute "podman" -Argument "machine start"
$trigger = New-ScheduledTaskTrigger -AtLogOn
Register-ScheduledTask -TaskName "Start Podman Machine" -Action $action -Trigger $trigger
```

Note the consequence of rootless: the machine starts **at logon**, not at boot. If the PC
reboots and nobody logs in, nothing records. If that is unacceptable, this workload wants
a Linux host or a NAS, not a Windows desktop.

**3. Windows sleeping.** A sleeping PC records nothing.

```powershell
powercfg /change standby-timeout-ac 0
powercfg /change hibernate-timeout-ac 0
powercfg /change disk-timeout-ac 0
```

**4. Windows Update reboots.** Set active hours, or accept the gaps.

---

## Running it as a service instead (Quadlet)

If you would rather manage LightNVR as a systemd unit inside the machine than as a
`podman run` invocation you have to remember, Podman's Quadlet does that. Remove the
container from step 6 first, or the two will fight over the same ports:

```powershell
podman rm -f lightnvr
```

Open a shell in the machine:

```powershell
podman machine ssh
```

and from that Linux shell, write the unit:

```bash
mkdir -p ~/.config/containers/systemd
cat > ~/.config/containers/systemd/lightnvr.container <<'EOF'
[Unit]
Description=LightNVR

[Container]
Image=ghcr.io/opensensor/lightnvr:latest
ContainerName=lightnvr
AutoUpdate=registry
PublishPort=8080:8080
PublishPort=8554:8554
PublishPort=8555:8555
PublishPort=8555:8555/udp
Volume=lightnvr-config:/etc/lightnvr
Volume=lightnvr-data:/var/lib/lightnvr/data
Environment=TZ=America/New_York
Environment=LIGHTNVR_ONVIF_NETWORK=192.168.1.0/24

[Service]
Restart=always

[Install]
WantedBy=default.target
EOF

systemctl --user daemon-reload
systemctl --user start lightnvr
exit
```

`AutoUpdate=registry` lets `podman auto-update` pull new releases in place.

---

## Updating

**Quadlet.** Run these commands from PowerShell to update only LightNVR. Use the
same image tag as the unit.

```powershell
podman pull ghcr.io/opensensor/lightnvr:latest
if ($LASTEXITCODE -eq 0) {
    podman machine ssh podman-machine-default systemctl --user restart lightnvr.service
}
```

Alternatively, run `podman machine ssh podman-machine-default podman auto-update`
to update all eligible units for the machine user, including LightNVR.

**Standalone container.** If you used [step 6](#6-run-lightnvr) without Quadlet,
pull the new image, stop and remove the old container, then repeat your original
`podman run` command with the same volumes and port bindings.

```powershell
podman pull ghcr.io/opensensor/lightnvr:latest
if ($LASTEXITCODE -eq 0) { podman stop lightnvr }
if ($LASTEXITCODE -eq 0) { podman rm lightnvr }
```

Your config and recordings are in the named volumes, so they survive. Pin a version tag
instead of `latest` (for example `ghcr.io/opensensor/lightnvr:0.51.1`) if you would rather
choose when to move.

## Backing up

The database and recordings both live in `lightnvr-data`. To back up SQLite,
keep LightNVR stopped while copying the entire database directory. This backup
does not include recordings.

**Quadlet.** Stopping the unit can remove the container. Open `podman machine ssh`
and archive the database directly from the named volume in the Linux shell.

```bash
(
    set -eu
    umask 077
    data=$(podman volume inspect --format '{{.Mountpoint}}' lightnvr-data)
    systemctl --user stop lightnvr.service
    trap 'systemctl --user start lightnvr.service' EXIT
    archive=$(mktemp "$HOME/lightnvr-database.XXXXXXXX")
    podman unshare tar -C "$data" -cf "$archive" database
    mv "$archive" "$HOME/lightnvr-database.tar"
)
exit
```

After a successful backup, copy the archive to Windows from PowerShell.

```powershell
podman machine cp podman-machine-default:~/lightnvr-database.tar "lightnvr-database-$(Get-Date -Format yyyyMMdd-HHmmss).tar"
```

**Standalone container.** Use PowerShell with a fresh backup directory.

```powershell
$Backup = New-Item -ErrorAction Stop -ItemType Directory -Path (Join-Path $HOME "lightnvr-backup-$(Get-Date -Format yyyyMMdd-HHmmss)")
podman stop lightnvr
if ($LASTEXITCODE -eq 0) {
    try {
        podman cp lightnvr:/var/lib/lightnvr/data/database $Backup.FullName
        if ($LASTEXITCODE -ne 0) { throw "Database copy failed" }
    } finally {
        podman start lightnvr
    }
}
```

Or browse the volume directly in Explorer through `\\wsl.localhost\podman-machine-default\`.
Copying *out* through DrvFs is fine — it is only running the live database on it that
causes problems.

---

## Troubleshooting

| Symptom | Cause | Fix |
|---|---|---|
| `podman machine start` fails with a WSL error | WSL not updated | `wsl --update`, then retry |
| Web UI works on the PC but not from a phone | Ports bind to 127.0.0.1 only | Mirrored mode, or `netsh portproxy` — [step 5](#5-choose-how-you-will-reach-the-web-ui) |
| ONVIF discovery finds nothing | Multicast does not cross NAT | Set `LIGHTNVR_ONVIF_NETWORK` to your camera subnet in either mode |
| Recording timestamps are wrong | Timezone not set | Pass `-e TZ=Your/Zone` |
| "database is locked", corruption | Database on a `C:\` bind mount | Move to a named volume — [Storage](#storage-decide-this-before-you-start) |
| Container killed unexpectedly | WSL VM memory too low | Raise `memory=` in `.wslconfig`, `wsl --shutdown`, restart |
| Everything stops after a reboot | Machine only starts at logon | [Keeping it running](#keeping-it-running) |

Container logs are the first place to look:

```powershell
podman logs --tail 100 lightnvr
```

For problems that are not Windows-specific, [TROUBLESHOOTING.md](TROUBLESHOOTING.md) and
[TROUBLESHOOTING_WEB_INTERFACE.md](TROUBLESHOOTING_WEB_INTERFACE.md) apply here too.

---

## Uninstalling

For Quadlet, remove the unit from the machine user’s systemd configuration.

```powershell
podman machine ssh podman-machine-default systemctl --user stop lightnvr.service
podman machine ssh podman-machine-default rm .config/containers/systemd/lightnvr.container
podman machine ssh podman-machine-default systemctl --user daemon-reload
```

For the standalone container, run `podman stop lightnvr` and `podman rm lightnvr` instead.

### Remove only LightNVR

Keep the named volumes to preserve your configuration and recordings. Uncomment the command
only if you also want to **delete both volumes and all recordings**.

```powershell
# podman volume rm lightnvr-config lightnvr-data
```

If you used port forwarding, open an elevated PowerShell and remove only the proxies you added in step 5.
Use the same listen address you configured during setup.

```powershell
# Primary web UI proxy (example address from setup)
netsh interface portproxy delete v4tov4 listenport=8080 listenaddress=192.168.1.10

# Remove any additional TCP proxies you added
# netsh interface portproxy delete v4tov4 listenport=8554 listenaddress=192.168.1.10
# netsh interface portproxy delete v4tov4 listenport=8555 listenaddress=192.168.1.10

# Remove the web UI rule. Repeat with the names of any additional rules you created.
Remove-NetFirewallRule -DisplayName "LightNVR Web UI (Private LAN)"

# If you enabled mirrored networking earlier, remove the corresponding Hyper-V firewall rules.
Remove-NetFirewallHyperVRule -Name "LightNVR-WebUI-HTTP" -ErrorAction SilentlyContinue
Remove-NetFirewallHyperVRule -Name "LightNVR-RTSP-TCP" -ErrorAction SilentlyContinue
Remove-NetFirewallHyperVRule -Name "LightNVR-WebRTC-TCP" -ErrorAction SilentlyContinue
Remove-NetFirewallHyperVRule -Name "LightNVR-WebRTC-UDP" -ErrorAction SilentlyContinue
```

### Optional: remove Podman completely (destructive)

**Back up any data you need first.** Removing the Podman machine deletes all containers and
volumes in that machine (including unrelated workloads), even if you skipped volume removal above.

```powershell
podman machine stop
podman machine rm podman-machine-default
winget uninstall RedHat.Podman
```

---

## See also

- [DOCKER.md](DOCKER.md) — full container reference: every environment variable, volume, and compose options
- [CONFIGURATION.md](CONFIGURATION.md) — `lightnvr.ini` settings
- [REVERSE_PROXY.md](REVERSE_PROXY.md) — putting LightNVR behind HTTPS
