import asyncio
import hashlib

import pytest
from fastapi.testclient import TestClient

from ytm_bridge.app import create_app
from ytm_bridge.config import Account, Device, Settings
from ytm_bridge.player import Track
from ytm_bridge.ytm import NotFound

TOKENS = {"Kitchen": "kitchen-token", "Office": "office-token"}


class FakeLibrary:
    def __init__(self):
        self.calls = []

    def resolve(self, account, query, kind):
        self.calls.append((account, query, kind))
        if query == "nothing":
            raise NotFound("I couldn't find a song matching nothing.")
        tracks = [Track(f"{account[:4]}{i:07d}", f"{account} song {i}", "Band", 2.0) for i in range(3)]
        return tracks, f"{account}'s mix", True

    def radio_after(self, account, last, limit=25):
        return [Track("radio000000", "Radio song", "Band", 2.0)]

    def forget(self, account):
        pass


async def fake_pcm(account, video_id, rate, offset_s):
    # 2 s per track at `rate`, as bytes that say which track they came from
    yield video_id.encode().ljust(int(rate * (2.0 - offset_s)) * 2, b"\0")


@pytest.fixture
def client(tmp_path):
    s = Settings(config_path=tmp_path / "devices.yaml", accounts_dir=tmp_path, state_dir=tmp_path / "state")
    s.accounts = {"alex": Account("alex"), "robin": Account("robin")}
    s.devices = [Device("Kitchen", "alex", hashlib.sha256(b"kitchen-token").hexdigest()),
                 Device("Office", "robin", hashlib.sha256(b"office-token").hexdigest())]
    lib = FakeLibrary()
    c = TestClient(create_app(s, lib, fake_pcm))
    c.lib = lib
    return c


def auth(name):
    return {"Authorization": f"Bearer {TOKENS[name]}"}


def test_token_required(client):
    assert client.post("/v1/play", json={"query": "x"}).status_code == 401
    assert client.post("/v1/play", json={"query": "x"}, headers={"Authorization": "Bearer nope"}).status_code == 401


def test_each_speaker_uses_its_own_account(client):
    r = client.post("/v1/play", json={"query": "anything", "kind": "song"}, headers=auth("Kitchen"))
    assert r.status_code == 200 and "alex's mix" in r.json()["result"]
    client.post("/v1/play", json={"query": "anything", "kind": "liked"}, headers=auth("Office"))
    assert client.lib.calls == [("alex", "anything", "song"), ("robin", "anything", "liked")]


def test_not_found_is_spoken(client):
    r = client.post("/v1/play", json={"query": "nothing"}, headers=auth("Kitchen"))
    assert r.status_code == 404 and "couldn't find" in r.json()["result"]


def test_stream_resume_and_next(client):
    client.post("/v1/play", json={"query": "x"}, headers=auth("Kitchen"))
    rate = 16000
    with client.stream("GET", f"/v1/stream?rate={rate}", headers=auth("Kitchen")) as r:
        assert r.status_code == 200 and r.headers["x-sample-rate"] == "16000"
        body = b"".join(r.iter_bytes())
    # 3 queued tracks of 2 s, then one autoplay radio track
    assert len(body) == 4 * 2 * rate * 2
    assert body.startswith(b"alex0000000")
    # The speaker heard 2.8 s of that stream: the middle of track 1
    r = client.get("/v1/now?played=44800", headers=auth("Kitchen")).json()
    assert r["title"] == "alex song 1" and r["position_s"] == 1
    r = client.post("/v1/control", json={"action": "next", "played": 44800}, headers=auth("Kitchen")).json()
    assert r["result"] == "Now playing alex song 2 by Band."
    with client.stream("GET", f"/v1/stream?rate={rate}", headers=auth("Kitchen")) as r:
        body = b"".join(r.iter_bytes())
    assert body.startswith(b"alex0000002")


def test_resume_after_pause_starts_mid_track(client):
    client.post("/v1/play", json={"query": "x"}, headers=auth("Office"))
    with client.stream("GET", "/v1/stream?rate=16000", headers=auth("Office")) as r:
        b"".join(r.iter_bytes())
    client.post("/v1/control", json={"action": "pause", "played": 8000}, headers=auth("Office"))
    assert client.get("/v1/now", headers=auth("Office")).json()["state"] == "paused"
    client.post("/v1/control", json={"action": "resume"}, headers=auth("Office"))
    with client.stream("GET", "/v1/stream?rate=16000", headers=auth("Office")) as r:
        body = b"".join(r.iter_bytes())
    # track 0 from 0.5 s (1.5 s left), tracks 1 and 2, and the radio track
    assert body.startswith(b"robi0000000") and len(body) == int((1.5 + 2 + 2 + 2) * 16000) * 2


def test_stop(client):
    client.post("/v1/play", json={"query": "x"}, headers=auth("Kitchen"))
    assert client.post("/v1/control", json={"action": "stop"}, headers=auth("Kitchen")).json()["result"] == "Stopped the music."
    assert client.get("/v1/stream", headers=auth("Kitchen")).status_code == 404
    assert client.get("/v1/now", headers=auth("Kitchen")).json()["playing"] is False


def test_bad_rate(client):
    client.post("/v1/play", json={"query": "x"}, headers=auth("Kitchen"))
    assert client.get("/v1/stream?rate=12345", headers=auth("Kitchen")).status_code == 400


def test_next_track_starts_before_the_current_one_ends(tmp_path):
    events = []

    async def logged_pcm(account, video_id, rate, offset_s):
        events.append(("start", video_id))
        for _ in range(4):
            yield video_id.encode().ljust(rate // 2 * 2, b"\0")  # 0.5 s
            await asyncio.sleep(0)
        events.append(("end", video_id))

    s = Settings(config_path=tmp_path / "devices.yaml", accounts_dir=tmp_path, state_dir=tmp_path / "state")
    s.accounts = {"alex": Account("alex")}
    s.devices = [Device("Kitchen", "alex", hashlib.sha256(b"kitchen-token").hexdigest())]
    c = TestClient(create_app(s, FakeLibrary(), logged_pcm))
    c.post("/v1/play", json={"query": "x"}, headers=auth("Kitchen"))
    with c.stream("GET", "/v1/stream?rate=16000", headers=auth("Kitchen")) as r:
        body = b"".join(r.iter_bytes())
    # the three tracks and the radio track, whole and in order
    assert len(body) == 4 * 2 * 16000 * 2
    ids = [body[k * 64000:k * 64000 + 11] for k in range(4)]
    assert ids == [b"alex0000000", b"alex0000001", b"alex0000002", b"radio000000"]
    # the second track's download began while the first was still being sent, and every track was started once
    assert events.index(("start", "alex0000001")) < events.index(("end", "alex0000000"))
    assert sorted(e[1] for e in events if e[0] == "start") == ["alex0000000", "alex0000001", "alex0000002", "radio000000"]
