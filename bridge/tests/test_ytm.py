import pytest

from ytm_bridge.ytm import Library, NotFound, to_track


class FakeYT:
    def __init__(self):
        self.calls = []

    def search(self, q, filter=None, limit=20):
        self.calls.append(("search", q, filter))
        if q == "nothing":
            return []
        if filter == "songs":
            return [{"videoId": "AAAAAAAAAAA", "title": "Hello", "artists": [{"name": "Adele"}], "duration_seconds": 295}]
        if filter == "albums":
            return [{"browseId": "MPREb_album"}]
        if filter == "artists":
            return [{"browseId": "UCartist", "artist": "Adele"}]
        if filter == "playlists":
            return [{"browseId": "VLPLpublic", "title": "Public mix"}]
        return []

    def get_watch_playlist(self, videoId=None, playlistId=None, limit=25, radio=False, shuffle=False):
        self.calls.append(("watch", videoId, radio))
        return {"tracks": [
            {"videoId": videoId, "title": "Hello", "artists": [{"name": "Adele"}], "length": "4:55"},
            {"videoId": "BBBBBBBBBBB", "title": "Skyfall", "artists": [{"name": "Adele"}], "length": "4:46"},
            {"videoId": None, "title": "broken"},
        ]}

    def get_liked_songs(self, limit=100):
        return {"tracks": [{"videoId": "CCCCCCCCCCC", "title": "Liked", "artists": [{"name": "X"}]},
                           {"videoId": "DDDDDDDDDDD", "title": "Gone", "artists": [], "isAvailable": False}]}

    def get_album(self, browse_id):
        return {"title": "25", "artists": [{"name": "Adele"}],
                "tracks": [{"videoId": "EEEEEEEEEEE", "title": "Hello", "artists": None, "duration_seconds": 295}]}

    def get_artist(self, channel_id):
        return {"name": "Adele", "songs": {"browseId": "VLOLAKartist", "results": [
            {"videoId": "FFFFFFFFFFF", "title": "Rolling", "artists": [{"name": "Adele"}]}]}}

    def get_playlist(self, pid, limit=100):
        self.calls.append(("playlist", pid))
        return {"title": "Road trip" if pid == "PLmine" else "Public mix",
                "tracks": [{"videoId": "GGGGGGGGGGG", "title": "Drive", "artists": [{"name": "Y"}]}]}

    def get_library_playlists(self, limit=25):
        return [{"playlistId": "PLmine", "title": "Road Trip"}]


@pytest.fixture
def lib():
    yt = FakeYT()
    library = Library(lambda account: yt, max_tracks=50)
    library.fake = yt
    return library


def test_song_plays_then_up_next(lib):
    tracks, what, autoplay = lib.resolve("daniel", "hello adele", "song")
    assert [t.video_id for t in tracks] == ["AAAAAAAAAAA", "BBBBBBBBBBB"]
    assert what == "Hello by Adele" and autoplay
    assert tracks[0].duration_s == 295.0 and tracks[1].duration_s == 286.0


def test_radio(lib):
    _, what, _ = lib.resolve("daniel", "hello", "radio")
    assert what.startswith("a radio station based on Hello")
    assert ("watch", "AAAAAAAAAAA", True) in lib.fake.calls


def test_liked_skips_unavailable(lib):
    tracks, what, _ = lib.resolve("daniel", "", "liked")
    assert [t.title for t in tracks] == ["Liked"] and what == "your liked songs"


def test_own_playlist_first(lib):
    tracks, what, _ = lib.resolve("daniel", "road trip", "playlist")
    assert what == "the playlist Road trip"
    assert ("playlist", "PLmine") in lib.fake.calls


def test_album_artist_fills_in(lib):
    tracks, what, _ = lib.resolve("daniel", "25", "album")
    assert tracks[0].artist == "Adele" and what == "the album 25 by Adele"


def test_artist_uses_song_list(lib):
    tracks, what, _ = lib.resolve("daniel", "adele", "artist")
    assert what == "songs by Adele" and tracks[0].title == "Drive"


def test_not_found(lib):
    with pytest.raises(NotFound):
        lib.resolve("daniel", "nothing", "song")
    with pytest.raises(NotFound):
        lib.resolve("daniel", "", "album")


def test_rejects_bad_video_ids():
    assert to_track({"videoId": "bad id; rm -rf", "title": "x"}) is None
