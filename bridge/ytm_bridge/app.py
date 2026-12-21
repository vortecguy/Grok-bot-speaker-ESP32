"""HTTP API for the speakers. Every call carries the speaker's own token (Authorization: Bearer ...), which picks
its device entry and so its YouTube Music account.

    POST /v1/play     {"query": "...", "kind": "song|artist|album|playlist|radio|liked", "shuffle": false}
    POST /v1/control  {"action": "pause|resume|next|previous|stop", "played": <samples heard of the last stream>}
    GET  /v1/now?played=N
    GET  /v1/stream?rate=16000&played=N    raw 16-bit little-endian mono PCM until the queue ends
    GET  /healthz, /metrics

Answers carry a "result" sentence that the speaker passes to Grok to say.
"""

from __future__ import annotations

import contextlib
import logging
import random
from typing import AsyncIterator, Awaitable, Callable

from fastapi import Depends, FastAPI, Header, HTTPException, Query
from fastapi.responses import JSONResponse, StreamingResponse
from prometheus_client import Counter, Gauge, make_asgi_app
from pydantic import BaseModel
from starlette.concurrency import run_in_threadpool

from . import audio
from .config import Device, Settings
from .player import DeviceState, StreamSession, Track
from .prefetch import Prefetch
from .ytm import KINDS, Library, NotFound

log = logging.getLogger("bridge")

RATES = (16000, 22050, 24000, 32000, 44100, 48000)
MAX_FAILURES_IN_A_ROW = 3  # tracks that won't play before the stream gives up
SHORT_BY_S = 8.0           # a track that ended this much early is retried from where it stopped (once)
PREFETCH_LEAD_S = 60.0     # the next track starts this long before the current one has all been sent
PREFETCH_MAX_S = 30.0      # and keeps at most this much of it until the stream gets there

PLAYS = Counter("ytm_bridge_play_requests_total", "Play requests", ["device", "kind"])
TRACKS = Counter("ytm_bridge_tracks_started_total", "Tracks started on a stream", ["device"])
TRACK_ERRORS = Counter("ytm_bridge_track_errors_total", "Tracks yt-dlp or ffmpeg couldn't play", ["account"])
LOOKUP_ERRORS = Counter("ytm_bridge_lookup_errors_total", "YouTube Music lookups that failed", ["account"])
STREAMS = Gauge("ytm_bridge_active_streams", "Speakers streaming now")

PcmSource = Callable[[str, str, int, float], AsyncIterator[bytes]]


class PlayIn(BaseModel):
    query: str = ""
    kind: str = "song"
    shuffle: bool = False


class ControlIn(BaseModel):
    action: str
    played: int = -1


def said(text: str, **extra) -> dict:
    return {"result": text, **extra}


def create_app(settings: Settings, library: Library, source: PcmSource | None = None) -> FastAPI:
    app = FastAPI(title="Grok Bot YouTube Music bridge")
    app.mount("/metrics", make_asgi_app())
    states: dict[str, DeviceState] = {d.name: DeviceState(name=d.name) for d in settings.devices}

    def pcm(account: str, video_id: str, rate: int, offset_s: float) -> AsyncIterator[bytes]:
        if source is not None:
            return source(account, video_id, rate, offset_s)
        return audio.pcm(settings, account, video_id, rate, offset_s)

    def device(authorization: str = Header(default="")) -> Device:
        token = authorization.removeprefix("Bearer ").strip()
        dev = settings.device_for_token(token) if token else None
        if dev is None:
            raise HTTPException(status_code=401, detail="unknown speaker token")
        return dev

    async def lookup(dev: Device, fn: Callable[[], object]) -> object:
        try:
            return await run_in_threadpool(fn)
        except NotFound:
            raise
        except Exception as e:  # cookies expired, YouTube changed something, network
            LOOKUP_ERRORS.labels(dev.account).inc()
            log.exception("lookup failed for %s (%s)", dev.name, dev.account)
            library.forget(dev.account)  # rebuilt from the secret next time, in case it was refreshed
            raise HTTPException(status_code=502, detail=f"YouTube Music didn't answer: {type(e).__name__}") from e

    @app.get("/healthz")
    def healthz() -> dict:
        missing = [a for a in settings.accounts if not settings.browser_json(a).exists()
                   or not settings.cookies_source(a).exists()]
        return {"ok": not missing, "devices": len(settings.devices), "accounts_missing_files": missing}

    @app.post("/v1/play")
    async def play(body: PlayIn, dev: Device = Depends(device)):
        kind = body.kind if body.kind in KINDS else "song"
        PLAYS.labels(dev.name, kind).inc()
        try:
            tracks, what, autoplay = await lookup(dev, lambda: library.resolve(dev.account, body.query, kind))
        except NotFound as e:
            return JSONResponse(status_code=404, content=said(str(e)))
        if body.shuffle or kind == "artist":
            random.shuffle(tracks)
        st = states[dev.name]
        with st.lock:
            st.load(tracks, what, autoplay)
        first = tracks[0]
        log.info("%s: playing %s (%d tracks)", dev.name, what, len(tracks))
        return said(f"Playing {what}" + ("" if what == first.spoken() else f", starting with {first.spoken()}") + ".",
                    title=first.title, artist=first.artist, tracks=len(tracks))

    @app.post("/v1/control")
    async def control(body: ControlIn, dev: Device = Depends(device)):
        st = states[dev.name]
        action = body.action.lower()
        with st.lock:
            st.apply_played(body.played)
            if not st.tracks and action != "stop":
                return said("Nothing is playing.")
            if action == "pause":
                st.pause()
                return said("Paused.")
            if action == "resume":
                st.resume()
                cur = st.current()
                return said(f"Resuming {cur.spoken()}." if cur else "Nothing left to play.")
            if action == "stop":
                st.stop()
                return said("Stopped the music.")
            if action not in ("next", "previous"):
                return JSONResponse(status_code=400, content=said(f"Unknown action {action}."))
            st.skip(+1 if action == "next" else -1)
            needs_more = st.index >= len(st.tracks) and st.autoplay and st.tracks
            last = st.tracks[-1] if st.tracks else None
        if needs_more and last:
            more = await lookup(dev, lambda: library.radio_after(dev.account, last))
            with st.lock:
                st.append(more)
        with st.lock:
            cur = st.current()
            return said(f"Now playing {cur.spoken()}." if cur else "That was the last song.")

    @app.get("/v1/now")
    def now(played: int = -1, dev: Device = Depends(device)):
        st = states[dev.name]
        with st.lock:
            index, offset = st.peek(played)
            cur = st.current(index)
            if not cur:
                return said("Nothing is playing.", playing=False)
            state = "paused" if st.paused else "playing"
            return said(f"{cur.spoken()}, from {st.description}." if st.description else cur.spoken(),
                        playing=not st.paused, state=state, title=cur.title, artist=cur.artist,
                        position_s=round(offset), duration_s=cur.duration_s)

    async def run(st: DeviceState, dev: Device, gen: int, session: StreamSession, rate: int) -> AsyncIterator[bytes]:
        STREAMS.inc()
        try:
            with st.lock:
                i, off = st.index, st.offset_s
            failures = 0
            nxt: Prefetch | None = None  # the next track, started early (see prefetch.py)
            nxt_at, nxt_id = -1, ""
            while True:
                with st.lock:
                    if gen != st.generation:
                        return
                    if i >= len(st.tracks) and st.autoplay and st.tracks:
                        last = st.tracks[-1]
                    else:
                        last = None
                    track: Track | None = st.current(i)
                if track is None and last is not None:
                    try:
                        more = await run_in_threadpool(library.radio_after, dev.account, last)
                    except Exception:
                        LOOKUP_ERRORS.labels(dev.account).inc()
                        log.exception("%s: autoplay lookup failed", dev.name)
                        more = []
                    with st.lock:
                        if gen != st.generation or not st.append(more):
                            return
                        track = st.current(i)
                if track is None:
                    log.info("%s: queue finished", dev.name)
                    return
                TRACKS.labels(dev.name).inc()
                retried = False
                while True:
                    with st.lock:
                        session.begin_segment(i, off)
                    start = session.sent
                    if nxt is not None and nxt_at == i and nxt_id == track.video_id and off == 0:
                        source, nxt = nxt.chunks(), None
                    else:
                        source = pcm(dev.account, track.video_id, rate, off)
                    try:
                        async with contextlib.aclosing(source) as it:
                            async for chunk in it:
                                if gen != st.generation:
                                    return
                                session.sent += len(chunk) // 2
                                yield chunk
                                if nxt is None and nxt_at <= i:
                                    sent_s = off + (session.sent - start) / rate
                                    if not track.duration_s or sent_s >= track.duration_s - PREFETCH_LEAD_S:
                                        nxt_at = i + 1  # tried once per track, whether or not there is one
                                        with st.lock:
                                            following = st.current(i + 1) if gen == st.generation else None
                                        if following is not None:
                                            nxt_id = following.video_id
                                            nxt = Prefetch(pcm(dev.account, nxt_id, rate, 0.0),
                                                           int(PREFETCH_MAX_S * rate) * 2, audio.CHUNK)
                        failures = 0
                    except audio.TrackFailed as e:
                        TRACK_ERRORS.labels(dev.account).inc()
                        log.warning("%s: %s (%s) failed: %s", dev.name, track.spoken(), track.video_id, e)
                        failures += 1
                        if failures >= MAX_FAILURES_IN_A_ROW:
                            log.error("%s: %d tracks failed in a row, ending the stream", dev.name, failures)
                            return
                        break
                    played_s = off + (session.sent - start) / rate
                    if (not retried and track.duration_s and played_s < track.duration_s - SHORT_BY_S
                            and session.sent > start):
                        log.warning("%s: %s ended at %.0f of %.0f s, picking it up again", dev.name, track.title,
                                    played_s, track.duration_s)
                        retried, off = True, played_s
                        continue
                    break
                i, off = i + 1, 0.0
                if nxt is not None and nxt_at != i:  # not for the track that comes now (a skip, or a failure)
                    await nxt.close()
                    nxt = None
        finally:
            if nxt is not None:
                await nxt.close()
            STREAMS.dec()

    @app.get("/v1/stream")
    async def stream(rate: int = Query(16000), played: int = Query(-1), dev: Device = Depends(device)):
        if rate not in RATES:
            raise HTTPException(status_code=400, detail=f"rate must be one of {RATES}")
        st = states[dev.name]
        with st.lock:
            st.apply_played(played)
            if not st.tracks or st.index >= len(st.tracks) and not st.autoplay:
                raise HTTPException(status_code=404, detail="nothing to play")
            st.paused = False
            st.generation += 1  # a second connection from the same speaker replaces the first
            gen = st.generation
            session = StreamSession(rate=rate)
            st.session = session
        return StreamingResponse(run(st, dev, gen, session, rate), media_type="application/octet-stream",
                                 headers={"X-Sample-Rate": str(rate), "Cache-Control": "no-store"})

    return app


def build() -> FastAPI:
    """The real thing, for uvicorn: settings from the environment, ytmusicapi clients from the account files."""
    from ytmusicapi import YTMusic

    logging.basicConfig(level=logging.INFO, format="%(asctime)s %(levelname)s %(name)s: %(message)s")
    settings = Settings().load()

    def make(account: str) -> YTMusic:
        acc = settings.accounts[account]
        return YTMusic(str(settings.browser_json(account)), user=acc.brand_account)

    log.info("%d devices, accounts: %s", len(settings.devices), ", ".join(settings.accounts))
    return create_app(settings, Library(make, settings.max_tracks))
