import asyncio

import pytest

from ytm_bridge.prefetch import Prefetch


def run(coro):
    return asyncio.run(coro)


async def source(events, n=5, fail=False):
    events.append("start")
    try:
        for k in range(n):
            yield bytes([k]) * 4
        if fail:
            raise RuntimeError("no audio")
    finally:
        events.append("closed")


def test_buffers_ahead_and_hands_over_everything():
    async def go():
        events = []
        p = Prefetch(source(events), max_bytes=1000, chunk=4)
        await asyncio.sleep(0.01)
        assert events == ["start", "closed"]  # read to the end before anyone asked
        return b"".join([c async for c in p.chunks()])

    assert run(go()) == b"".join(bytes([k]) * 4 for k in range(5))


def test_bounded_buffer_holds_the_source_back():
    async def go():
        events = []
        p = Prefetch(source(events, n=100), max_bytes=16, chunk=4)  # room for 4 chunks
        await asyncio.sleep(0.01)
        assert events == ["start"]  # waiting for room
        got = [c async for c in p.chunks()]
        return len(got), events

    n, events = run(go())
    assert n == 100 and events == ["start", "closed"]


def test_failure_comes_out_when_the_stream_gets_there():
    async def go():
        p = Prefetch(source([], n=2, fail=True), max_bytes=1000, chunk=4)
        got = []
        with pytest.raises(RuntimeError, match="no audio"):
            async for c in p.chunks():
                got.append(c)
        return got

    assert len(run(go())) == 2


def test_close_stops_the_source():
    async def go():
        events = []
        p = Prefetch(source(events, n=100), max_bytes=16, chunk=4)
        await asyncio.sleep(0.01)
        await p.close()
        return events

    assert run(go()) == ["start", "closed"]
