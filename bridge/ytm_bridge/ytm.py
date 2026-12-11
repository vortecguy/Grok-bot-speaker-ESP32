"""Turning "play my liked songs" into a list of tracks, as one YouTube Music account (ytmusicapi).

Each account has its own client, built from that account's browser.json, so searches, libraries and playlists are
that person's own. Requests are kept few: one search and one list per request, capped at max_tracks.
"""

from __future__ import annotations

import logging
import re
import threading
from typing import Any, Callable

from ytmusicapi import YTMusic

from .player import Track

log = logging.getLogger("ytm")

KINDS = ("song", "artist", "album", "playlist", "radio", "liked")
VIDEO_ID = re.compile(r"^[A-Za-z0-9_-]{11}$")


class NotFound(LookupError):
    """Nothing matched; the message is said to the user."""


def _seconds(item: dict[str, Any]) -> float | None:
    if item.get("duration_seconds"):
        return float(item["duration_seconds"])
    text = item.get("length") or item.get("duration")
    if isinstance(text, str) and re.fullmatch(r"\d+(:\d{1,2}){1,2}", text):
        total = 0
        for part in text.split(":"):
            total = total * 60 + int(part)
        return float(total)
    return None


def to_track(item: dict[str, Any], fallback_artist: str = "") -> Track | None:
    vid = item.get("videoId")
    if not vid or not VIDEO_ID.match(vid) or item.get("isAvailable") is False:
        return None
    artists = ", ".join(a.get("name", "") for a in (item.get("artists") or []) if a.get("name")) or fallback_artist
    return Track(video_id=vid, title=item.get("title") or "Unknown", artist=artists, duration_s=_seconds(item))


def to_tracks(items: list[dict[str, Any]], limit: int, fallback_artist: str = "") -> list[Track]:
    out: list[Track] = []
    seen: set[str] = set()
    for it in items or []:
        t = to_track(it, fallback_artist)
        if t and t.video_id not in seen:
            seen.add(t.video_id)
            out.append(t)
        if len(out) >= limit:
            break
    return out


class Library:
    """One ytmusicapi client per account, made on first use."""

    def __init__(self, make: Callable[[str], YTMusic], max_tracks: int = 200):
        self._make = make
        self._clients: dict[str, YTMusic] = {}
        self._lock = threading.Lock()
        self.max_tracks = max_tracks

    def client(self, account: str) -> YTMusic:
        with self._lock:
            if account not in self._clients:
                self._clients[account] = self._make(account)
            return self._clients[account]

    def forget(self, account: str) -> None:
        with self._lock:
            self._clients.pop(account, None)

    def resolve(self, account: str, query: str, kind: str) -> tuple[list[Track], str, bool]:
        """Tracks to play, how to describe them ("your liked songs"), and whether to keep going with radio after."""
        yt = self.client(account)
        query = (query or "").strip()
        kind = kind if kind in KINDS else "song"
        n = self.max_tracks
        if kind == "liked":
            tracks = to_tracks(yt.get_liked_songs(limit=n).get("tracks", []), n)
            if not tracks:
                raise NotFound("There are no liked songs on this account yet.")
            return tracks, "your liked songs", True
        if not query:
            raise NotFound("Say what to play: a song, an artist, an album or a playlist.")
        if kind == "playlist":
            return self._playlist(yt, query, n)
        if kind == "album":
            found = yt.search(query, filter="albums", limit=5)
            if not found:
                raise NotFound(f"I couldn't find an album called {query}.")
            album = yt.get_album(found[0]["browseId"])
            artist = ", ".join(a.get("name", "") for a in album.get("artists") or [])
            tracks = to_tracks(album.get("tracks", []), n, artist)
            if not tracks:
                raise NotFound(f"The album {album.get('title', query)} has nothing playable.")
            return tracks, f"the album {album.get('title', query)} by {artist}".strip(), True
        if kind == "artist":
            found = yt.search(query, filter="artists", limit=5)
            if not found:
                raise NotFound(f"I couldn't find an artist called {query}.")
            artist = yt.get_artist(found[0]["browseId"])
            name = artist.get("name") or found[0].get("artist") or query
            songs = artist.get("songs") or {}
            items = songs.get("results") or []
            if songs.get("browseId"):
                try:
                    items = yt.get_playlist(songs["browseId"], limit=n).get("tracks", []) or items
                except Exception:  # the short list from the artist page still works
                    log.warning("artist song list failed for %s", name)
            tracks = to_tracks(items, n, name)
            if not tracks:
                raise NotFound(f"I couldn't find songs by {name}.")
            return tracks, f"songs by {name}", True
        found = yt.search(query, filter="songs", limit=5)
        if not found:
            raise NotFound(f"I couldn't find a song matching {query}.")
        first = to_track(found[0])
        if not first:
            raise NotFound(f"I couldn't find a playable song matching {query}.")
        watch = yt.get_watch_playlist(videoId=first.video_id, radio=(kind == "radio"), limit=min(n, 50))
        tracks = to_tracks(watch.get("tracks", []), n) or [first]
        if tracks[0].video_id != first.video_id:
            tracks = [first] + [t for t in tracks if t.video_id != first.video_id]
        what = f"a radio station based on {first.spoken()}" if kind == "radio" else first.spoken()
        return tracks, what, True

    def _playlist(self, yt: YTMusic, query: str, n: int) -> tuple[list[Track], str, bool]:
        wanted = query.lower()
        pid, title = None, None
        try:
            for p in yt.get_library_playlists(limit=100) or []:  # the account's own playlists first
                t = (p.get("title") or "").lower()
                if t == wanted or (wanted in t and pid is None):
                    pid, title = p.get("playlistId"), p.get("title")
                    if t == wanted:
                        break
        except Exception:
            log.warning("library playlists unavailable")
        if not pid:
            found = yt.search(query, filter="playlists", limit=5)
            if not found:
                raise NotFound(f"I couldn't find a playlist called {query}.")
            pid, title = found[0]["browseId"], found[0].get("title")
        pl = yt.get_playlist(pid, limit=n)
        tracks = to_tracks(pl.get("tracks", []), n)
        if not tracks:
            raise NotFound(f"The playlist {title or query} has nothing playable.")
        return tracks, f"the playlist {pl.get('title') or title or query}", True

    def radio_after(self, account: str, last: Track, limit: int = 25) -> list[Track]:
        """More of the same once a queue runs out, as YouTube Music's autoplay does."""
        watch = self.client(account).get_watch_playlist(videoId=last.video_id, radio=True, limit=limit)
        return [t for t in to_tracks(watch.get("tracks", []), limit) if t.video_id != last.video_id]
