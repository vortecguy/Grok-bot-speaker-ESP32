"""One track as raw PCM: yt-dlp fetches the audio as the account, ffmpeg decodes it to 16-bit mono at the
speaker's rate. yt-dlp needs a JavaScript runtime (Deno) for YouTube's player challenges and can ask a bgutil PO
token server for proof-of-origin tokens.

The two programs are joined by a pipe, so yt-dlp does the fetching (chunked ranges, retries) and ffmpeg only decodes.
"""

from __future__ import annotations

import asyncio
import collections
import contextlib
import hashlib
import logging
import os
import shutil
from pathlib import Path
from typing import AsyncIterator

from .config import Settings

log = logging.getLogger("audio")

CHUNK = 8192


class TrackFailed(RuntimeError):
    pass


def account_cookies(settings: Settings, account: str) -> Path:
    """A writable copy of the account's cookies.txt (yt-dlp writes refreshed cookies back), renewed whenever the
    mounted secret changes."""
    src = settings.cookies_source(account)
    dst_dir = settings.state_dir / account
    dst = dst_dir / "cookies.txt"
    stamp = dst_dir / "cookies.sha256"
    digest = hashlib.sha256(src.read_bytes()).hexdigest()
    if not dst.exists() or not stamp.exists() or stamp.read_text().strip() != digest:
        dst_dir.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src, dst)
        os.chmod(dst, 0o600)
        stamp.write_text(digest)
    return dst


def ytdlp_args(settings: Settings, account: str, video_id: str) -> list[str]:
    args = [
        settings.ytdlp, "--quiet", "--no-warnings", "--no-progress", "--no-playlist",
        "-f", "bestaudio/best",
        "--cookies", str(account_cookies(settings, account)),
        "--cache-dir", str(settings.state_dir / "yt-dlp-cache"),
        "-o", "-",
    ]
    if settings.pot_url:
        args += ["--extractor-args", f"youtubepot-bgutilhttp:base_url={settings.pot_url}"]
    args.append(f"https://music.youtube.com/watch?v={video_id}")
    return args


def ffmpeg_args(settings: Settings, rate: int, offset_s: float) -> list[str]:
    args = [settings.ffmpeg, "-hide_banner", "-loglevel", "error", "-nostdin", "-i", "pipe:0"]
    if offset_s > 0.05:
        args += ["-ss", f"{offset_s:.2f}"]  # after -i: decoded and dropped, exact on a pipe
    args += ["-vn", "-ac", "1", "-ar", str(rate)]
    if settings.audio_filter:
        args += ["-af", settings.audio_filter]
    args += ["-f", "s16le", "pipe:1"]
    return args


async def _drain(stream: asyncio.StreamReader | None, keep: collections.deque) -> None:
    if stream is None:
        return
    async for line in stream:
        keep.append(line.decode(errors="replace").rstrip())


async def pcm(settings: Settings, account: str, video_id: str, rate: int, offset_s: float = 0.0) -> AsyncIterator[bytes]:
    """Yields the track's PCM in whole samples. Raises TrackFailed if nothing could be played."""
    errors: collections.deque[str] = collections.deque(maxlen=8)
    r, w = os.pipe()
    fetch = decode = None
    try:
        fetch = await asyncio.create_subprocess_exec(
            *ytdlp_args(settings, account, video_id), stdout=w, stderr=asyncio.subprocess.PIPE)
        os.close(w)
        w = -1
        decode = await asyncio.create_subprocess_exec(
            *ffmpeg_args(settings, rate, offset_s), stdin=r, stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.PIPE)
        os.close(r)
        r = -1
        drains = [asyncio.create_task(_drain(fetch.stderr, errors)), asyncio.create_task(_drain(decode.stderr, errors))]
        carry = b""
        total = 0
        assert decode.stdout is not None
        while True:
            data = await decode.stdout.read(CHUNK)
            if not data:
                break
            data = carry + data
            cut = len(data) & ~1
            carry = data[cut:]
            if cut:
                total += cut
                yield data[:cut]
        await decode.wait()
        await fetch.wait()
        await asyncio.gather(*drains, return_exceptions=True)
        if total == 0:
            raise TrackFailed("; ".join(errors) or f"no audio for {video_id}")
        if fetch.returncode not in (0, None):
            log.warning("yt-dlp ended with %s for %s after %d bytes: %s", fetch.returncode, video_id, total,
                        "; ".join(errors))
    finally:
        for fd in (r, w):
            if fd >= 0:
                os.close(fd)
        for p in (fetch, decode):
            if p is not None and p.returncode is None:
                with contextlib.suppress(ProcessLookupError):
                    p.kill()
                with contextlib.suppress(Exception):
                    await p.wait()
