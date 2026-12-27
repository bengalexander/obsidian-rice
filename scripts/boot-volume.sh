#!/bin/sh
# Obsidian rice — set the default audio sink to 75% unmuted once at login.
i=0
while [ "$i" -lt 60 ]; do
    if wpctl get-volume @DEFAULT_AUDIO_SINK@ >/dev/null 2>&1; then
        wpctl set-mute @DEFAULT_AUDIO_SINK@ 0 >/dev/null 2>&1 || true
        wpctl set-volume @DEFAULT_AUDIO_SINK@ 0.75 >/dev/null 2>&1 || true
        exit 0
    fi
    i=$((i + 1))
    sleep 0.5
done
exit 0
