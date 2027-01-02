#!/usr/bin/env bash
# Run against a locally built image. Extra docker run options precede the image.
# Example: scripts/smoke_docker_setup.sh lightnvr:local
set -euo pipefail
image=${1:?Provide a local LightNVR image}
shift
cid=$(docker run -d --network none "$@" "$image")
trap 'docker rm -fv "$cid" >/dev/null' EXIT
base=http://127.0.0.1:8080
wait_ready() {
    for _ in {1..60}; do
        if docker exec "$cid" curl -fsS --max-time 2 "$base/api/setup/status" 2>/dev/null; then
            return
        fi
        sleep 1
    done
    echo "Setup endpoint unavailable" >&2
    return 1
}
expect() {
    local expected=$1 path=$2 actual
    shift 2
    actual=$(docker exec -i "$cid" curl -sS --max-time 10 -w '%{http_code}' -o /dev/null \
        -H 'Content-Type: application/json' "$@" "$base$path")
    if [[ $actual != "$expected" ]]; then
        echo "$path returned $actual, expected $expected" >&2
        exit 1
    fi
}
wait_ready | grep -q '"setup_token_required":true'
docker exec "$cid" sh -c 'test "$(stat -c %a /etc/lightnvr/secrets.key)" = 600'
expect 200 /
expect 200 /api/health
expect 403 /api/streams
token=$(docker logs "$cid" 2>&1 | sed -nE 's/.*\*\*\* +([0-9a-f]{64}).*/\1/p')
[[ ${#token} == 64 ]]
password=$(od -An -N16 -tx1 /dev/urandom | tr -d ' \n')
body=$(printf '{"token":"%s","password":"%s"}' "$token" "$password")
expect 200 /api/setup/complete --data-binary @- <<<"$body"
expect 403 /api/setup/complete --data-binary @- <<<"$body"
docker restart -t 5 "$cid" >/dev/null
wait_ready | grep -q '"complete":true'
printf '{"username":"admin","password":"%s"}' "$password" | expect 200 /api/auth/login --data-binary @-
echo "Fresh setup, restart and login passed"
