# ZimaOS Custom App

Import the [ZimaOS Compose file](../deploy/zimaos/docker-compose.yml) through
ZimaOS's Custom App Compose import. The file includes the `x-casaos` app entry
metadata used for the dashboard shortcut and maps the web UI to port 8080.
Ports 8554 and 8555 expose RTSP and WebRTC. Change the published ports before
installing if they conflict with other apps.

The Compose variant uses named `config` and `data` volumes. The `data` volume
contains the database, recordings, models, and swap under
`/var/lib/lightnvr/data`. Keep both volumes when updating the app. Do not
replace these mounts with empty host directories during an upgrade: that makes
the existing database and recordings disappear from the container's view.

For an existing LightNVR installation, back up and migrate its config and data
before importing this variant. See [Data paths in existing installations](DOCKER.md#data-paths-in-existing-installations).

The container runs as UID:GID 10001:10001. If you choose bind mounts instead
of named volumes, create the host directories and make them writable by that
UID:GID before starting. See the [Docker deployment guide](DOCKER.md) for
ownership migration and troubleshooting.

## AI object detection

LightNVR has built-in motion detection, but doesn't include an AI model. To
detect people, cars and other objects, run
[light-object-detect](https://github.com/opensensor/light-object-detect) as a
second app. Import this as another Custom App:

```yaml
name: light-object-detect
services:
  light-object-detect:
    image: ghcr.io/opensensor/light-object-detect:latest
    restart: unless-stopped
    ports:
      - "8000:8000"
```

1. Open `http://YOUR-ZIMAOS-IP:8000/health` to check that it is running.
2. In LightNVR, edit a camera and set **Detection Model** to **Custom API
   detection**.
3. Set the endpoint URL to `http://YOUR-ZIMAOS-IP:8000/api/v1/detect`. Don't use
   `localhost`, which points to the LightNVR container itself.
4. Set **Object Filter Mode** to include the objects you want, such as
   `person, car`.

The detection API has no login, so don't expose port 8000 to the internet.

With **Built-in Motion Detection**, set **Object Filter Mode** to **None (detect
all objects)** instead. Built-in motion only reports `motion`, so a list such as
`person, car` discards every event.
