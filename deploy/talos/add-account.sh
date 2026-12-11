#!/usr/bin/env bash
# Adds or refreshes one YouTube account's cookies in the ytm-accounts Secret.
#
#   ./add-account.sh daniel
#
# Paste the raw request headers from music.youtube.com when asked (see the README), then press Ctrl-D.
# Needs python3 with ytmusicapi (pip install ytmusicapi) and kubectl pointed at the Talos cluster.
set -euo pipefail
name="${1:?usage: add-account.sh <account-name>}"
[[ "$name" =~ ^[a-z0-9-]+$ ]] || { echo "account name: lowercase letters, digits and dashes only" >&2; exit 1; }
here="$(cd "$(dirname "$0")" && pwd)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

echo "Paste the request headers for $name, then press Ctrl-D:" >&2
python3 "$here/../../bridge/tools/make_account.py" "$work"

kubectl get namespace grok-music >/dev/null 2>&1 || kubectl create namespace grok-music
if ! kubectl -n grok-music get secret ytm-accounts >/dev/null 2>&1; then
  kubectl -n grok-music create secret generic ytm-accounts
fi
b64() { base64 < "$1" | tr -d '\n'; }
patch=$(printf '{"data":{"%s.browser.json":"%s","%s.cookies.txt":"%s"}}' \
  "$name" "$(b64 "$work/browser.json")" "$name" "$(b64 "$work/cookies.txt")")
kubectl -n grok-music patch secret ytm-accounts --type merge -p "$patch" >/dev/null
echo "Saved $name. Restart the bridge to pick it up: kubectl -n grok-music rollout restart deploy/ytm-bridge" >&2
