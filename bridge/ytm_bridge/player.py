"""Per-speaker queue and playback position.

The speaker plays a raw PCM stream and buffers up to a minute of it, so the bridge never knows exactly what is
audible. Instead every stream remembers where each track started in it (its segments), and the speaker reports how
many samples of the previous stream it actually played. That maps back to a track and an offset, which is where
playback resumes, what "next" skips from and what "what's playing" answers.
"""

from __future__ import annotations

import bisect
import threading
from dataclasses import dataclass, field

PREVIOUS_RESTARTS_AFTER_S = 5.0  # "previous" more than this far into a track restarts it, like a CD player


@dataclass(frozen=True)
class Track:
    video_id: str
    title: str
    artist: str
    duration_s: float | None = None

    def spoken(self) -> str:
        return f"{self.title} by {self.artist}" if self.artist else self.title


@dataclass
class StreamSession:
    """One stream connection: where each track began, counted in samples of this stream."""

    rate: int
    starts: list[int] = field(default_factory=list)  # stream sample where each segment begins (ascending)
    tracks: list[int] = field(default_factory=list)  # queue index of each segment
    offsets: list[float] = field(default_factory=list)  # seconds into that track where the segment begins
    sent: int = 0  # samples sent so far
    consumed: bool = False  # a reported position has already been applied

    def begin_segment(self, index: int, offset_s: float) -> None:
        self.starts.append(self.sent)
        self.tracks.append(index)
        self.offsets.append(offset_s)

    def locate(self, played: int) -> tuple[int, float] | None:
        """Queue index and seconds into that track after `played` samples of this stream were heard."""
        if not self.starts:
            return None
        played = max(0, min(played, self.sent))
        i = bisect.bisect_right(self.starts, played) - 1
        if i < 0:
            i = 0
        return self.tracks[i], self.offsets[i] + (played - self.starts[i]) / self.rate


@dataclass
class DeviceState:
    name: str
    tracks: list[Track] = field(default_factory=list)
    index: int = 0
    offset_s: float = 0.0
    paused: bool = False
    autoplay: bool = True
    description: str = ""
    generation: int = 0  # bumped to end the running stream (skip, stop, a new request, a new stream)
    session: StreamSession | None = None
    lock: threading.RLock = field(default_factory=threading.RLock)

    # ---- position ---------------------------------------------------------------------------------------------

    def apply_played(self, played: int) -> None:
        """The speaker heard `played` samples of the last stream (-1: unknown). Moves the cursor there, once."""
        s = self.session
        if s is None or s.consumed:
            return
        s.consumed = True
        if played < 0:
            # Unknown: restart the track that was being sent last (better than skipping ahead).
            if s.tracks:
                self.index, self.offset_s = s.tracks[-1], 0.0
            return
        where = s.locate(played)
        if where is None:
            return
        self.index, self.offset_s = where
        cur = self.current()
        if cur and cur.duration_s and self.offset_s >= cur.duration_s - 1:
            self.index, self.offset_s = self.index + 1, 0.0

    def peek(self, played: int) -> tuple[int, float]:
        s = self.session
        if s is not None and not s.consumed and played >= 0:
            where = s.locate(played)
            if where is not None:
                return where
        return self.index, self.offset_s

    def current(self, index: int | None = None) -> Track | None:
        i = self.index if index is None else index
        return self.tracks[i] if 0 <= i < len(self.tracks) else None

    # ---- commands ---------------------------------------------------------------------------------------------

    def load(self, tracks: list[Track], description: str, autoplay: bool) -> None:
        self.tracks = list(tracks)
        self.index, self.offset_s = 0, 0.0
        self.description = description
        self.autoplay = autoplay
        self.paused = False
        self.session = None
        self.generation += 1

    def skip(self, step: int) -> None:
        if step < 0 and self.offset_s > PREVIOUS_RESTARTS_AFTER_S:
            self.offset_s = 0.0
        else:
            self.index = max(0, min(self.index + step, len(self.tracks)))
            self.offset_s = 0.0
        self.paused = False
        self.session = None
        self.generation += 1

    def pause(self) -> None:
        self.paused = True
        self.generation += 1

    def resume(self) -> None:
        self.paused = False

    def stop(self) -> None:
        self.tracks = []
        self.index, self.offset_s = 0, 0.0
        self.paused = False
        self.session = None
        self.description = ""
        self.generation += 1

    def append(self, more: list[Track]) -> int:
        seen = {t.video_id for t in self.tracks}
        added = [t for t in more if t.video_id not in seen]
        self.tracks.extend(added)
        return len(added)
