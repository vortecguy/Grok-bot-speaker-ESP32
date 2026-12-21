# YouTube Music bridge

A small service on the Talos cluster that lets each Grok bot speaker play YouTube Music from its own account.
The speaker asks Grok ("play my liked songs"), Grok calls the bridge, and the speaker pulls the music as plain
32 kHz PCM over HTTP, so the ESP32 needs no decoder. The bridge runs uvicorn with the h11 engine: the
default one sends chunked framing even to the speaker's HTTP/1.0 request, and the speaker would play it as noise.

```
speaker --(token)--> /v1/play, /v1/control, /v1/now   (ytmusicapi: search, playlists, liked songs, radio)
speaker --(token)--> /v1/stream                       (yt-dlp -> ffmpeg -> raw PCM)
```

Each speaker has a token. The bridge maps the token to a speaker name and that speaker to an account in
`devices.yaml`, so two speakers can share an account or use different ones. Queues and positions live in memory
per speaker: when Grok talks over the music, the speaker drops the stream and picks it up where it left off.
The next track starts downloading a minute before the current one has all been sent, and up to 30 s of it is kept
ready (`ytm_bridge/prefetch.py`), so songs follow each other without the several seconds yt-dlp takes to start one.

## Before you start

- Every account needs YouTube Premium. Premium is also what lets yt-dlp stream without proof-of-origin tokens in
  most cases; the bundled bgutil token server covers the rest.
- YouTube's terms don't allow automated clients. Accounts used this way can be flagged, and there are reports of
  suspensions with similar tools. Use accounts you can afford to have challenged, and keep request volume low
  (one request per voice command, `MAX_TRACKS` caps queue size).
- Google removed OAuth for YouTube Music in November 2024, so the bridge signs in with browser cookies. They last
  until that browser session ends. Signing out of the private window kills them.

## Setup

1. **Image.** Merging to `main` builds `ghcr.io/vortecguy/grok-music-bridge` (`.github/workflows/music-bridge.yml`).
   The package is private while the repo is, so give the cluster a pull secret:

   ```sh
   kubectl create namespace grok-music
   kubectl -n grok-music create secret docker-registry ghcr-pull \
     --docker-server=ghcr.io --docker-username=vortecguy --docker-password=<PAT with read:packages>
   ```

2. **Accounts.** For each YouTube account, capture cookies as `tools/make_account.py` describes and load them:

   ```sh
   pip install ytmusicapi
   deploy/talos/add-account.sh alex     # paste the request headers, Ctrl-D
   ```

3. **Speakers.** For each speaker, make a token and add it to `deploy/talos/devices.yaml`
   (copy `devices.example.yaml`; the real file is git-ignored):

   ```sh
   python3 bridge/tools/new_device.py Kitchen alex
   ```

4. **Deploy.**

   ```sh
   kubectl apply -k deploy/talos
   kubectl -n grok-music rollout status deploy/ytm-bridge
   curl http://<node-ip>:30480/healthz
   ```

5. **On each speaker**, open the settings portal (hold the button 5 s), set Music URL to `http://<node-ip>:30480`
   and paste its token.

After changing `devices.yaml` or refreshing cookies, run `kubectl apply -k deploy/talos` and
`kubectl -n grok-music rollout restart deploy/ytm-bridge`.

## API

All `/v1` calls take `Authorization: Bearer <speaker token>`. Responses carry a `result` sentence for Grok to say.
`played` is how many samples of the last stream the speaker actually played (`-1` if unknown).

| Call | Body / query | Does |
|------|--------------|------|
| `POST /v1/play` | `{"query", "kind": song\|radio\|album\|artist\|playlist\|liked, "shuffle"}` | Replaces the queue |
| `POST /v1/control` | `{"action": pause\|resume\|next\|previous\|stop, "played"}` | Changes playback |
| `GET /v1/now` | `?played=` | What's playing and where |
| `GET /v1/stream` | `?rate=32000&played=` (the speaker asks for 32 kHz) | Raw s16le mono PCM until the queue ends; ends early on any command |
| `GET /healthz`, `GET /metrics` | | Liveness and Prometheus metrics |

Songs and radio continue with YouTube Music's own "up next" when the queue runs out.

## When playback breaks

YouTube changes its player often. The usual fix is a newer yt-dlp: bump it in `requirements.txt`, merge, and
restart the deployment. Errors show in `kubectl -n grok-music logs deploy/ytm-bridge`, and
`ytm_track_errors_total` in `/metrics` climbs. If one account fails while others work, its cookies have expired:
run `add-account.sh` for it again.

## Development

```sh
cd bridge
pip install -r requirements-dev.txt
python -m pytest -q
```
