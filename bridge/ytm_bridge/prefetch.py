"""The next track, started before the current one ends, so it follows without a gap.

Starting a track takes yt-dlp several seconds (YouTube's player challenges, a proof-of-origin token, the first
range) before ffmpeg has anything to decode, and the speakers heard that as a gap of up to ~12 s between songs.
A Prefetch runs the next track's PCM source in the background and keeps up to `max_bytes` of it; when the current
track ends, the stream carries on from that buffer and then from the source itself.
"""

from __future__ import annotations

import asyncio
import contextlib
from typing import AsyncIterator

_END = object()


class _Failed:
    def __init__(self, error: BaseException):
        self.error = error


class Prefetch:
    def __init__(self, source: AsyncIterator[bytes], max_bytes: int, chunk: int):
        self._source = source
        # Bounded: once it holds max_bytes the source waits (and yt-dlp with it, on the pipe) until the stream
        # gets to this track.
        self._queue: asyncio.Queue = asyncio.Queue(maxsize=max(4, max_bytes // chunk))
        self._task = asyncio.create_task(self._fill())

    async def _fill(self) -> None:
        try:
            async with contextlib.aclosing(self._source) as it:
                async for data in it:
                    await self._queue.put(data)
            await self._queue.put(_END)
        except asyncio.CancelledError:
            raise
        except Exception as e:  # handed to the stream when it gets to this track, as if it had happened there
            await self._queue.put(_Failed(e))

    async def chunks(self) -> AsyncIterator[bytes]:
        """The track's PCM: what was buffered, then the rest as it comes. Raises what the source raised."""
        try:
            while True:
                item = await self._queue.get()
                if item is _END:
                    return
                if isinstance(item, _Failed):
                    raise item.error
                yield item
        finally:
            await self.close()

    async def close(self) -> None:
        """Stops the source (its processes are killed) if it is still running."""
        if not self._task.done():
            self._task.cancel()
        with contextlib.suppress(asyncio.CancelledError, Exception):
            await self._task
