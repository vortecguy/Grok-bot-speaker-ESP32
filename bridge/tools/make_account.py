#!/usr/bin/env python3
"""Make one account's two credential files from the request headers of a signed-in YouTube Music tab.

1. Open a private window, sign in at music.youtube.com with the account (pick the brand account if you use one).
2. Open the browser's developer tools, Network tab, filter on "browse", click around so a POST to /youtubei/v1/browse
   shows up, and copy its request headers (Firefox: right click > Copy > Copy Request Headers; Chrome: the
   Headers tab, "Request Headers", view source, then copy).
3. Close the private window WITHOUT signing out (signing out ends the session the cookies belong to).
4. Paste the headers into this script:

       pbpaste | python3 tools/make_account.py out/daniel        # macOS
       python3 tools/make_account.py out/daniel < headers.txt

It writes out/daniel/browser.json (ytmusicapi) and out/daniel/cookies.txt (yt-dlp, Netscape format), readable by
you only. Keep both in your password manager and load them into the cluster with deploy/talos/add-account.sh. Never commit them.
"""

from __future__ import annotations

import os
import sys
import time
from pathlib import Path


def cookie_header(raw: str) -> str:
    for line in raw.splitlines():
        name, sep, value = line.partition(":")
        if sep and name.strip().lower() == "cookie":
            return value.strip()
    raise SystemExit("No Cookie header found in what was pasted.")


def netscape_cookies(cookie: str, days: int = 400) -> str:
    """yt-dlp's cookies.txt from a Cookie header. Expiry is set ahead: Google decides when the session really ends."""
    expires = int(time.time()) + days * 86400
    lines = ["# Netscape HTTP Cookie File", "# Made by tools/make_account.py from a Cookie header", ""]
    for part in cookie.split(";"):
        name, sep, value = part.strip().partition("=")
        if not sep or not name:
            continue
        lines.append("\t".join([".youtube.com", "TRUE", "/", "TRUE", str(expires), name, value]))
    if len(lines) == 3:
        raise SystemExit("The Cookie header had no cookies in it.")
    return "\n".join(lines) + "\n"


def main() -> None:
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    out = Path(sys.argv[1])
    raw = sys.stdin.read()
    cookie = cookie_header(raw)
    if "__Secure-3PAPISID" not in cookie:
        raise SystemExit("The cookies have no __Secure-3PAPISID: copy the headers from a signed-in tab.")
    out.mkdir(parents=True, exist_ok=True)
    os.chmod(out, 0o700)
    import ytmusicapi  # only needed here, so the cookie helpers above can be tested without it

    ytmusicapi.setup(filepath=str(out / "browser.json"), headers_raw=raw)
    (out / "cookies.txt").write_text(netscape_cookies(cookie))
    for f in ("browser.json", "cookies.txt"):
        os.chmod(out / f, 0o600)
    print(f"Wrote {out}/browser.json and {out}/cookies.txt")


if __name__ == "__main__":
    main()
