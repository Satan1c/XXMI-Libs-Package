#!/bin/sh
# Makes the MP3s of Mp3StreamTests, with ffmpeg 9.1 and LAME 4.0.
# The signal is 1.5 s of mono silence at 48 kHz, with a click that peaks at frame 6000 and every 12000 after it.
set -eu

cd "$(dirname "$0")"
wav=$(mktemp --suffix=.wav)
trap 'rm -f "$wav"' EXIT

ffmpeg -v error -y -f lavfi -i "aevalsrc='0.8*exp(-pow((mod(n,12000)-6000)/8,2))':s=48000:d=1.5" \
	-c:a pcm_s16le "$wav"

lame --quiet --noreplaygain -m m -b 64 --resample 48 "$wav" clicks_tagged.mp3
lame --quiet --noreplaygain -m m -b 64 --resample 48 -t "$wav" clicks_headerless.mp3
