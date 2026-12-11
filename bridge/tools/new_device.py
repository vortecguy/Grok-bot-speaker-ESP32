#!/usr/bin/env python3
"""A new speaker token: paste the token into the speaker's settings page (Music token) and the hash into
devices.yaml. Only the hash is stored on the cluster.

    python3 tools/new_device.py Kitchen daniel
"""

import hashlib
import secrets
import sys

if len(sys.argv) != 3:
    raise SystemExit("usage: new_device.py <speaker name> <account>")
name, account = sys.argv[1], sys.argv[2]
token = secrets.token_urlsafe(32)
print(f"Speaker token for {name} (enter it on the speaker, keep a copy in your password manager):\n  {token}\n")
print("devices.yaml entry:")
print(f"  - name: {name}\n    account: {account}\n    token_sha256: \"{hashlib.sha256(token.encode()).hexdigest()}\"")
