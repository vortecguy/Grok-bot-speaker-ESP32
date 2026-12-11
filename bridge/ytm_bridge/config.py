"""Settings from the environment and the device map (devices.yaml).

devices.yaml:

    accounts:
      daniel: {}       # cookies in $ACCOUNTS_DIR/daniel.browser.json and daniel.cookies.txt (or daniel/...)
      jamie:
        brand_account: "123456789012345678901"   # optional: a brand account's 21-digit id
    devices:
      - name: Kitchen
        account: daniel
        token_sha256: "<sha256 of the speaker's token, from tools/new_device.py>"

Speakers are told apart by their token, never by name or address (every unit answers to grokbot.local).
"""

from __future__ import annotations

import hashlib
import hmac
import os
from dataclasses import dataclass, field
from pathlib import Path

import yaml


@dataclass(frozen=True)
class Account:
    name: str
    brand_account: str | None = None


@dataclass(frozen=True)
class Device:
    name: str
    account: str
    token_sha256: str


@dataclass
class Settings:
    config_path: Path = Path(os.environ.get("BRIDGE_CONFIG", "/config/devices.yaml"))
    accounts_dir: Path = Path(os.environ.get("ACCOUNTS_DIR", "/accounts"))
    state_dir: Path = Path(os.environ.get("STATE_DIR", "/state"))
    pot_url: str = os.environ.get("POT_URL", "")  # bgutil PO token server, e.g. http://bgutil-pot:4416
    ytdlp: str = os.environ.get("YTDLP_BIN", "yt-dlp")
    ffmpeg: str = os.environ.get("FFMPEG_BIN", "ffmpeg")
    audio_filter: str = os.environ.get("AUDIO_FILTER", "")  # optional ffmpeg -af chain, e.g. dynaudnorm
    max_tracks: int = int(os.environ.get("MAX_TRACKS", "200"))  # cap per request: keeps YouTube calls low
    accounts: dict[str, Account] = field(default_factory=dict)
    devices: list[Device] = field(default_factory=list)

    def load(self) -> "Settings":
        data = yaml.safe_load(self.config_path.read_text()) or {}
        self.accounts = {
            name: Account(name=name, brand_account=(spec or {}).get("brand_account") or None)
            for name, spec in (data.get("accounts") or {}).items()
        }
        self.devices = []
        for d in data.get("devices") or []:
            dev = Device(name=str(d["name"]), account=str(d["account"]), token_sha256=str(d["token_sha256"]).lower())
            if dev.account not in self.accounts:
                raise ValueError(f"device {dev.name}: unknown account {dev.account}")
            self.devices.append(dev)
        names = [d.name.lower() for d in self.devices]
        if len(names) != len(set(names)):
            raise ValueError("device names must be unique")
        return self

    def device_for_token(self, token: str) -> Device | None:
        digest = hashlib.sha256(token.encode()).hexdigest()
        for d in self.devices:
            if hmac.compare_digest(d.token_sha256, digest):
                return d
        return None

    def account_file(self, account: str, name: str) -> Path:
        """$ACCOUNTS_DIR/<account>/<name>, or $ACCOUNTS_DIR/<account>.<name> (one Kubernetes Secret, flat keys)."""
        nested = self.accounts_dir / account / name
        return nested if nested.exists() else self.accounts_dir / f"{account}.{name}"

    def browser_json(self, account: str) -> Path:
        return self.account_file(account, "browser.json")

    def cookies_source(self, account: str) -> Path:
        return self.account_file(account, "cookies.txt")
