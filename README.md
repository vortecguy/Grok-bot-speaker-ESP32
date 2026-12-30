# Grok Bot Speaker ESP32

**[User guide](docs/index.html)** · [Flyer and user guide (PDF)](docs/Grok-Bot-Speaker-flyer.pdf) · [Build and flash](#build-and-flash) · [Updating](#updating-over-wifi)

A screenless "Hey Grok" smart speaker on the Waveshare **ESP32-S3-AUDIO-Board** (ESP32-S3R8, ES8311 speaker codec,
ES7210 microphone ADC with two mics, 7 RGB LEDs, keys). A button to talk and a light take the place of the
[display edition](https://github.com/vortecguy/Grok-bot-ESP32)'s touch screen. Grok runs in xAI's cloud over its
realtime voice API; the wake word and the echo cancelling run on the device. It answers questions (with web and X
search), sets cooking timers, keeps reminders, announces calendar meetings, controls lights and plugs through Home
Assistant, and drops in on the other Grok Bots in the home. You can talk over Grok to interrupt it.

<p><img src="docs/img/light_states.svg" width="600" alt="The status light's nine states"></p>

> **For educational purposes only.** Grok Bot is a personal hobby project shared so others can learn from it. It is
> not a product and is **not supported in any way**: no help, fixes, updates or warranty. Use it at your own risk,
> and never rely on it for medication, safety or emergency alerts. Not affiliated with or endorsed by xAI, X,
> Waveshare, Home Assistant, Tuya, Smart Life or Google (YouTube).

Status: **0.3.0** (December 2026).

## Buttons and light

<p><img src="docs/img/buttons.svg" width="600" alt="Five buttons from the power end: RESET, BOOT, K3, K2, K1"></p>

| Button (from the power end) | Does |
|---|---|
| 1 RESET | Restarts the board (settings are kept) |
| 2 BOOT, 3 K3 (talk) | Tap: talk, or stop Grok and listen, silence an alarm, hang up a drop-in, send an announcement. Hold 1 s: hang up, or pause the music. Double tap: mute/unmute (kept). Hold 6 s: reopen the setup hotspot. |
| 4 K2 | Volume up, with a high beep |
| 5 K1 | Volume down, with a low beep |

| Light | Means |
|---|---|
| Off | Waiting for "Hey Grok" |
| Orange, following the sound | Listening (your voice) or answering (Grok's) |
| Orange, slow pulse | Thinking, or calling another Grok Bot |
| Orange, flashing | Timer or reminder ringing, announcement playing |
| Red | Muted |
| Green | Drop-in call open |
| Blue, blinking | Setup hotspot open |
| Red, blinking | No WiFi, no or rejected key, or can't reach Grok |

## Features

| Feature | How |
|---|---|
| WiFi | WiFiManager. First boot opens the hotspot `GrokBot-xxxxxx` (no password; the light blinks blue). Hold the talk button 6 s to reopen it. |
| Sign in | Once online without a key the light blinks red. Open the device's page (`http://grokbot-<name>.local/`, see Network name) and Setup, and paste an xAI API key from console.x.ai; the device checks it with `GET /v1/api-key`. |
| Discussion mode | After each answer it keeps listening for `followUpSec` (default 16 s) for a follow-up, then hangs up with a tone. "Stop", "thank you", "that's all" and the like end it at once (matched on the device, and Grok can also call `end_conversation`). |
| Talk over Grok | Echo cancelling (SpeexDSP) with the ES7210's speaker loopback channel as the reference, so the microphone stays open while Grok speaks and the server's voice detection stops the answer when you talk. Setting "Talk over Grok to interrupt it". |
| Timers | "Set a 5 minute timer for eggs". When one finishes: the light flashes and it beeps, then Grok says "Your eggs timer is done", then two rounds of beeps with the mic open, and again, for up to 5 minutes. "Stop" or "thank you", a tap, or "Hey Grok" silences it. Kept in RAM. |
| Reminders | "Remind me at 3 pm tomorrow to call the plumber" / "in 20 minutes". Kept in NVS; Grok announces them when due. |
| Calendar | The Google Calendar "secret address in iCal format", pasted on the settings page. Read every 10 minutes (`src/Ics.*`, `src/Calendar.*`); Grok announces meetings `lead` minutes before (default 5) and answers "what's on my calendar". |
| Smart home | **Home Assistant:** its address and a long-lived token on the settings page; Grok's `home_assistant` tool sends the request to HA's conversation API (Assist), which controls the devices exposed to it. Smart Life / Tuya devices come in through HA's Tuya integration (Smart Life QR login, no device limit). The direct Tuya cloud connection was removed in 0.2.1: Tuya's cloud projects allow only 10 devices; the update erases any Tuya keys a speaker still holds. |
| Sleep mode | The hours you sleep, on the settings page (e.g. 22:00 to 7:00), or "I'm going to bed" (Grok's `sleep_mode` tool; "until 6:30" sets the end). Meanwhile no meeting alerts and no update announcements (they wait until it ends) and the light stays off; timers and reminders still ring. "Good morning" or a tap ends it (`src/Sleep.*`). |
| About itself | "What version are you running?", "how much memory is free?": Grok's `device_info` tool reads the board, firmware version and update slot, WiFi signal, free memory, uptime and why it last restarted. |
| Web search | xAI's `web_search` and `x_search` tools, on by default. |
| Location | "Your town" on the settings page (e.g. Dallas, Texas) is given to Grok in every conversation, for weather and local questions. |
| Memory | Each conversation with xAI starts from nothing, so the device keeps what should carry over (`src/Memory.*`, LittleFS on the `spiffs` partition). **Facts:** "remember that my dog is called Biscuit", or anything lasting you mention; Grok saves a short note with its `remember` tool and is given the notes at the start of every conversation (up to 40). "What do you remember about me?", "forget that". **The last conversation:** its transcript is kept, and read by Grok only when you ask to continue it ("let's continue our last conversation"). "Erase what Grok remembers" on the settings page deletes both. |
| Spoken errors | When something fails, the speaker says why: "I can't reach xAI. Check the internet connection.", "xAI isn't responding. Try again in a minute.", "The connection to xAI dropped.", "xAI didn't accept the API key", too many requests, not connected to WiFi, not signed in, microphone off. These have to play when xAI can't be reached, so the device records them in Grok's own voice ahead of time: shortly after it comes online it asks Grok to say each one, without sound or light, and keeps the audio in flash. It records them again when you change the voice. Until then, the error tone plays. |
| Network name | Each unit answers to `grokbot-<name>.local`, the device name made DNS-safe (Kitchen: `grokbot-kitchen.local`), or `grokbot-<the hotspot's six characters>.local` before it has a name; the router's device list shows the same. It also takes `grokbot.local` when no other device answers to it, so a home with one unit keeps the short address. Grok tells you the address when asked how to change its settings. |
| YouTube Music | "Play my liked songs", "play Hello by Adele", "play some Taylor Swift", "next song", "pause the music". Each speaker plays from its own YouTube Music account through the bridge in `bridge/`, which runs on the home Talos cluster (`deploy/talos/`); see `bridge/README.md`. Music pauses while Grok talks, during alarms, drop-ins and recordings, and carries on afterwards; chimes and announcements play over it. Set the bridge address and the speaker's token on the settings page. |
| Drop-in, announcements | "Drop in on Kitchen" / "Make an announcement", with any Grok Bot on the network that has the same house code, display units included (intercom protocol version 1, UDP/TCP port 47820). |
| Several units in earshot | When two or more Grok Bots with the same house code hear one "Hey Grok", the one that heard you best answers and the others stay quiet. Each compares your voice against its own background noise, so speakers and display units are judged alike. It takes about 0.3 s, and only when other units are online. A unit whose timer is ringing always takes it. Test with one board: `contend` in `tools/intercom/peer.py`. |

## What goes to xAI

Grok runs in xAI's cloud, so a conversation goes there. The rest stays in the home or goes only to the services you
set up.

| | What |
|---|---|
| Goes to xAI | Your voice, from "Hey Grok" or a tap until the conversation ends (including the follow-up window). With each conversation, Grok's instructions: the date and time, your town, the speaker's address and the facts it remembers. The last conversation's transcript, only when you ask to continue it. Calendar events, reminders and timers, when you ask about them or one is announced. What the tools Grok calls return (device info, Home Assistant's reply, the song playing). |
| Stays on the device | The microphone until the wake word: "Hey Grok" is detected on the board, and nothing is sent before it. Echo cancelling. The spoken error messages (recorded once in Grok's voice, then played from flash). Saved facts and the last transcript are kept in flash and sent only as above. |
| Stays on your network | Drop-in calls and announcements (encrypted with the house code), and which unit answers when several hear you. |
| Goes to your other services | Smart home requests to your Home Assistant (and from there to the services it uses), music requests to your bridge and from there to YouTube Music, and the calendar read from Google. |

## Settings page

<p>
<img src="docs/img/settings_menu.png" width="240" alt="The device's menu page">
<img src="docs/img/settings_grok.png" width="240" alt="Settings: Grok and general">
<img src="docs/img/settings_more.png" width="240" alt="Settings: calendar, smart home, drop-in">
</p>

## Layout

| Path | What |
|---|---|
| `src/main.cpp` | Start-up, WiFi, settings page, sign-in, button handling, light states, serial commands |
| `src/Board.h` | Pins, I2C addresses and expander bits of the Waveshare board |
| `src/Grok.*` | Realtime client: `wss://api.x.ai/v1/realtime?model=grok-voice-latest`, 16 kHz PCM both ways, server VAD, barge-in, discussion-mode timers |
| `src/Wake.*` | The only microphone reader: "Hey Grok" detector when idle, echo cancelling while the speaker plays, capture buffer during a conversation |
| `src/Echo.*` | SpeexDSP echo canceller (internal RAM) and residual-echo suppressor (PSRAM) |
| `src/Audio.*` | One I2S port in 4-slot TDM: ES8311 out, ES7210 in (slot 0 mic, slot 3 speaker loopback); streamed speech (1-minute PSRAM ring; a longer answer waits in a PSRAM backlog in `Grok.cpp`), chimes, and a 4-second music queue that plays only while no speech is queued. The bus runs at 32 kHz for music; speech is interpolated up and the microphones decimated down, so the rest of the device works at 16 kHz |
| `src/Expander.*` | TCA9555: amplifier enable (EXIO8) and keys K1-K3 (EXIO9-11) |
| `src/Button.*` | Talk button events (tap, double tap, hold, long hold) and the volume keys |
| `src/Light.*` | The 7 WS2812 LEDs on GPIO38 (RMT) |
| `src/Config.*` | Settings in NVS |
| `src/Assistant.*` | Grok's function tools (timers, reminders, calendar, Home Assistant, end conversation), the alarm, announcements |
| `src/Memory.*` | Saved facts and the last conversation's transcript (LittleFS), and the remember / forget / recall tools |
| `src/Notices.*` | Spoken reasons for failures, recorded once in Grok's voice and kept in LittleFS |
| `src/Ics.*`, `src/Calendar.*` | iCalendar reader (RRULE, EXDATE, overrides; tested by `test/host/ics_test.cpp`) and the fetch task |
| `src/Home.*` | Home Assistant conversation API client |
| `src/Firmware.*`, `include/FirmwareHtml.h` | The update page (/firmware): checks the project site for a newer release, installs it or a picked file, refuses files that aren't this speaker's firmware; automatic updates, the trial and rollback, the update announcements |
| `src/Sleep.*` | Sleep mode: the nightly hours and "I'm going to bed" |
| `src/NetLock.h` | One background HTTPS request at a time (calendar, key check, update check) |
| `src/Music.*` | YouTube Music: the bridge calls behind Grok's music tools, and the task that streams raw PCM from the bridge into the music queue |
| `bridge/` | The YouTube Music bridge (Python, FastAPI, ytmusicapi, yt-dlp, ffmpeg), its tests and image |
| `deploy/talos/` | Kubernetes manifests for the bridge and its token server, and `add-account.sh` for each YouTube account's cookies |
| `src/Intercom.*` | Drop-in and announcements on the local network: UDP discovery and calls, TCP announcements, AES-128-GCM with a key from the house code |
| `src/Ws.*` | Our WebSocket client (replaces IDF 4.4's, which overflowed on xAI's long Cloudflare headers) |
| `include/*CAs.h` | Root certificates for api.x.ai and Google Calendar, Let's Encrypt (Home Assistant over https) |
| `lib/` | TFLite Micro, ESP-NN, micro frontend (wake word), SpeexDSP 1.2.1 (echo cancelling); see `lib/README.md` |
| `tools/intercom/peer.py` | A computer as another Grok Bot, for testing drop-in and announcements with one board |
| `tools/wake/` | Wake word training (`gen_grok.sh` + the shared microWakeWord pipeline) |
| `tools/make-release.sh`, `tools/make-site.sh` | Build a release: `release/<version>/` for GitHub, and `site/` (the guide plus `firmware/latest.json` and the update file) for GitHub Pages |
| `.github/workflows/firmware.yml` | Builds every push; a `v*` tag publishes the release and deploys the site |
| `docs/releases/` | Each release's notes |
| `tools/docs/make_images.py` | Draws the light and button diagrams in `docs/img` |
| `tools/docs/make-flyer.sh` | Prints the guide (`docs/index.html`) to `docs/Grok-Bot-Speaker-flyer.pdf` with headless Chrome; its `@media print` rules lay it out for US Letter |
| `test/host/` | `make -C test/host` builds and runs the iCalendar tests |

## Secrets

None are in this repository or the firmware. The xAI key, WiFi, calendar address, Home Assistant
token, house code and music token are entered on the device's settings page and kept in its NVS flash.
Saved facts and the last conversation's transcript stay in the device's flash too, and are only sent to xAI as
part of a conversation. YouTube cookies live only in the cluster's `ytm-accounts` Secret (see `bridge/README.md`).

## Build and flash

PlatformIO isn't installed globally; run it through uv:

```sh
~/.local/bin/uvx --from platformio pio run                  # build (env s3audio)
~/.local/bin/uvx --from platformio pio run -t upload        # flash (board on USB)
~/.local/bin/uvx --from platformio pio device monitor       # serial log
```

If the board doesn't appear for flashing, hold BOOT, press RESET, then let go of BOOT.

## Updating over WiFi

On the settings page's menu, **Update firmware** shows the speaker's version and checks the project site for a
newer release. **Download and install** fetches it in the browser, checks its size and SHA-256, and uploads it; or
pick `grokbot-speaker-<version>-update.bin` from a GitHub release yourself. Before it restarts into the new
firmware, the speaker checks that the file is Grok Bot Speaker firmware for the ESP32-S3 and refuses anything else
(the complete USB image, another chip's or another project's firmware), so a wrong file changes nothing. Settings,
WiFi and saved facts are kept. While it installs, conversations and music stop and the light blinks blue.

**Automatic updates**, off until turned on on the same page: a check once after starting (90 s in) and once a day at
the hour picked. A newer version is installed only when the speaker is idle (no conversation, music, timer, call or
announcement): it restarts and downloads the update early in the next start, while nothing else runs.

**Rollback.** A new version starts on trial: once it has been online for 2 minutes it keeps itself; if it hasn't
within 10 minutes, or it keeps crashing, the bootloader goes back to the version before. A version that went back is
never installed automatically again (it can still be installed by hand).

**Announcements.** "I'm updating my software…" when an install starts, "My software update is finished." once the
new version has kept itself, and a spoken reason when an update didn't install or went back. None play in sleep mode:
the starting one is skipped and the others wait until it ends. They are recorded notices (`src/Notices.*`).

A release: raise `GROKBOT_VERSION` in `platformio.ini`, write `docs/releases/v<version>.md`, commit and push, then

```sh
git tag v<version> && git push origin v<version>
```

The workflow builds the files with `tools/make-release.sh`, publishes the GitHub release with those notes, then
deploys the site to GitHub Pages (Settings, Pages, source "GitHub Actions"), so the speakers see a version only once
its release exists. `tools/make-release.sh` also runs locally.

The release files: `grokbot-speaker-<version>-update.bin` (for the update page), `grokbot-speaker-<version>.bin`
(the complete image for a new board, flashed once over USB at 0x0), the licences and `SHA256SUMS.txt`.

Serial commands, for development: `t` talk, `p<text>` start a conversation with <text> as the first message, `m` log
microphone, loopback, cancelled and suppressed levels with the echo canceller's time per frame, `c` chime, `v`/`V`
volume, `u` mute, `r` codec register dump, `n<number>` speak a notice; intercom `h<code>` house code until restart, `d<name>` drop in, `a`
announce, `x` hang up.

## Found on the hardware

- **The ES8311's DAC can be left muted.** The board's factory firmware had left register 0x31 with its mute
  bits set and the speaker was silent; `codecInit` now clears them.
- **The amplifier needs a moment.** The NS4150B drops about the first 70 ms after it is enabled, which swallowed the
  volume beeps; every sound now starts with 200 ms of silence when the amplifier was off.
- **TDM slots, measured:** slot 0 is MIC1, 2 is MIC2, 3 is the speaker loopback (MIC3), 1 is empty. The ES7210 runs
  as a TDM slave on the same I2S port that drives the ES8311.
- **Echo cancelling and memory.** With all of SpeexDSP in internal RAM, about 20 KB was left and TLS to xAI failed
  ("esp-aes: Failed to allocate"). The canceller (about 50 KB) stays in internal RAM for speed and the suppressor
  goes to PSRAM. It runs only while the speaker plays and for a second after, at 3.6-4.6 ms per 10 ms frame.
- **Barge-in, measured during Grok's speech:** microphone median level 3894, after the canceller 384, after the
  suppressor 228, against 139 for a quiet room. A 20 s answer played without interrupting itself, and speech in
  the room stopped it.
- **Audio deltas are large** (~80 KB of base64, about 2 s of speech each). They are decoded straight out of the
  message (`handleAudioDelta` in `src/Grok.cpp`). Late deltas after an interruption are dropped until the next
  response starts.

## Still open

- **Drop-in with the speaker** hasn't been tested against a display unit yet.
- **Music on the board.** Played on hardware: 32 kHz streams keep up with room to spare
  (62 KB/s needed, the 4 s queue stays full), skips and "Hey Grok" over music work. The next song is fetched
  before the current one ends, so songs follow each other without a gap. Free internal
  RAM seemed to drop about 0.5 KB per conversation in one test; worth watching over a longer run.
- **Calendar time zones.** An event's TZID is taken to be the device's own time zone.

## Rebuilding the wake word model

On a Linux machine with an NVIDIA GPU, after `tools/wake/setup.sh` and `get_data.py` in `/opt/wake-train`:

```sh
mkdir -p /opt/wake-train/grok && ln -s /opt/wake-train/data /opt/wake-train/grok/data
bash tools/wake/gen_grok.sh
python train_wake.py --root /opt/wake-train/grok
cp /opt/wake-train/grok/trained/wakeword/tflite_stream_state_internal_quant/stream_state_internal_quant.tflite src/voice/hey_grok.tflite
```

The wake word training data has mixed licences, so the model is for non-commercial personal use.
