# YouTube Music bridge for the Grok bot speakers.
FROM denoland/deno:bin-2.9.9 AS deno

FROM python:3.13-slim
RUN apt-get update \
 && apt-get install -y --no-install-recommends ffmpeg ca-certificates \
 && rm -rf /var/lib/apt/lists/*
# yt-dlp needs a JavaScript runtime to solve YouTube's player challenges.
COPY --from=deno /deno /usr/local/bin/deno
WORKDIR /app
COPY requirements.txt .
RUN pip install --no-cache-dir -r requirements.txt
COPY ytm_bridge ./ytm_bridge
COPY tools ./tools
RUN useradd --uid 10001 --create-home bridge
USER 10001
ENV PYTHONUNBUFFERED=1 STATE_DIR=/state
# h11: plain (not chunked) bodies for the speaker's HTTP/1.0 stream request.
EXPOSE 8080
CMD ["uvicorn", "ytm_bridge.app:build", "--factory", "--host", "0.0.0.0", "--port", "8080", "--http", "h11", "--no-access-log"]
