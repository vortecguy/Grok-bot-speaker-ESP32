from ytm_bridge.player import DeviceState, StreamSession, Track

T = [Track(f"vid{i:08d}", f"Song {i}", "Band", 100.0) for i in range(4)]


def session_over(st: DeviceState, rate: int = 10) -> StreamSession:
    """A stream that sent track 0 from 20 s, then all of tracks 1 and 2."""
    s = StreamSession(rate=rate)
    s.begin_segment(0, 20.0)
    s.sent += 80 * rate
    s.begin_segment(1, 0.0)
    s.sent += 100 * rate
    s.begin_segment(2, 0.0)
    s.sent += 30 * rate
    st.session = s
    return s


def test_locate_maps_samples_to_track_and_offset():
    st = DeviceState("Kitchen")
    st.load(T, "x", True)
    s = session_over(st)
    assert s.locate(0) == (0, 20.0)
    assert s.locate(79 * 10) == (0, 99.0)
    assert s.locate(80 * 10) == (1, 0.0)
    assert s.locate(185 * 10) == (2, 5.0)
    assert s.locate(10**9) == (2, 30.0)  # never past what was sent


def test_apply_played_once():
    st = DeviceState("Kitchen")
    st.load(T, "x", True)
    session_over(st)
    st.apply_played(120 * 10)
    assert (st.index, st.offset_s) == (1, 40.0)
    st.apply_played(0)  # already applied: ignored
    assert (st.index, st.offset_s) == (1, 40.0)


def test_unknown_position_restarts_last_track_sent():
    st = DeviceState("Kitchen")
    st.load(T, "x", True)
    session_over(st)
    st.apply_played(-1)
    assert (st.index, st.offset_s) == (2, 0.0)


def test_end_of_track_moves_on():
    st = DeviceState("Kitchen")
    st.load(T, "x", True)
    s = StreamSession(rate=10)
    s.begin_segment(0, 0.0)
    s.sent += 100 * 10
    st.session = s
    st.apply_played(100 * 10)
    assert (st.index, st.offset_s) == (1, 0.0)


def test_previous_restarts_then_goes_back():
    st = DeviceState("Kitchen")
    st.load(T, "x", True)
    st.index, st.offset_s = 2, 30.0
    st.skip(-1)
    assert (st.index, st.offset_s) == (2, 0.0)
    st.skip(-1)
    assert (st.index, st.offset_s) == (1, 0.0)


def test_commands_end_the_running_stream():
    st = DeviceState("Kitchen")
    st.load(T, "x", True)
    g = st.generation
    st.skip(1)
    assert st.generation == g + 1
    st.pause()
    assert st.paused and st.generation == g + 2
    st.stop()
    assert st.tracks == [] and st.generation == g + 3


def test_append_skips_duplicates():
    st = DeviceState("Kitchen")
    st.load(T[:2], "x", True)
    assert st.append(T[1:]) == 2
    assert [t.video_id for t in st.tracks] == [t.video_id for t in T]
