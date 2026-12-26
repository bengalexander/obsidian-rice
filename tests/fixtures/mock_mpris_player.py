#!/usr/bin/env python3
"""Obsidian test fixture: tiny local MPRIS player (no files/credentials leave the machine).

Used only by tests/test-plan.md (AT-22..27, AT-29) to exercise the media dashboard
without depending on Spotify. It exports org.mpris.MediaPlayer2.mock on the
session bus with two synthetic tracks. Audio itself is played separately by
pw-play (see tests/fixtures/test-tone.wav generation in test-plan.md).
"""
import argparse
import sys
import time
import gi
gi.require_version('Gio', '2.0')
from gi.repository import Gio, GLib

BUS_NAME = 'org.mpris.MediaPlayer2.mock'
PATH = '/org/mpris/MediaPlayer2'
IFACE_ROOT = 'org.mpris.MediaPlayer2'
IFACE_PLAYER = 'org.mpris.MediaPlayer2.Player'

XML = f'''
<node>
  <interface name="{IFACE_ROOT}">
    <method name="Raise"/>
    <method name="Quit"/>
    <property name="CanQuit" type="b" access="read"/>
    <property name="CanRaise" type="b" access="read"/>
    <property name="HasTrackList" type="b" access="read"/>
    <property name="Identity" type="s" access="read"/>
    <property name="DesktopEntry" type="s" access="read"/>
    <property name="SupportedUriSchemes" type="as" access="read"/>
    <property name="SupportedMimeTypes" type="as" access="read"/>
  </interface>
  <interface name="{IFACE_PLAYER}">
    <method name="Next"/>
    <method name="Previous"/>
    <method name="Pause"/>
    <method name="PlayPause"/>
    <method name="Stop"/>
    <method name="Play"/>
    <method name="Seek">
      <arg name="Offset" type="x" direction="in"/>
    </method>
    <method name="SetPosition">
      <arg name="TrackId" type="o" direction="in"/>
      <arg name="Position" type="x" direction="in"/>
    </method>
    <property name="PlaybackStatus" type="s" access="read"/>
    <property name="LoopStatus" type="s" access="readwrite"/>
    <property name="Rate" type="d" access="readwrite"/>
    <property name="Shuffle" type="b" access="readwrite"/>
    <property name="Metadata" type="a{{sv}}" access="read"/>
    <property name="Volume" type="d" access="readwrite"/>
    <property name="Position" type="x" access="read"/>
    <property name="MinimumRate" type="d" access="read"/>
    <property name="MaximumRate" type="d" access="read"/>
    <property name="CanGoNext" type="b" access="read"/>
    <property name="CanGoPrevious" type="b" access="read"/>
    <property name="CanPlay" type="b" access="read"/>
    <property name="CanPause" type="b" access="read"/>
    <property name="CanSeek" type="b" access="read"/>
    <property name="CanControl" type="b" access="read"/>
  </interface>
</node>
'''


class MockPlayer:
    def __init__(self, art_url, start_playing):
        self.art_url = art_url
        self.tracks = [
            ('Obsidian Test Track', 'Mock Artist', 'Monochrome Sessions', 184.0),
            ('Second Synthetic Song', 'Fixture Band', 'Test Signals', 97.0),
        ]
        self.idx = 0
        self.playing = start_playing
        self.volume = 0.8
        self.position_base = 12.0
        self._started = time.monotonic()
        self._loop = GLib.MainLoop()
        self._conn = None

    # ---- helpers ----
    def _track(self):
        return self.tracks[self.idx]

    def metadata(self):
        title, artist, album, length = self._track()
        md = {
            'mpris:trackid': GLib.Variant('o', f'/com/example/Mock/track/{self.idx + 1}'),
            'mpris:length': GLib.Variant('x', int(length * 1_000_000)),
            'xesam:title': GLib.Variant('s', title),
            'xesam:artist': GLib.Variant('as', [artist]),
            'xesam:album': GLib.Variant('s', album),
        }
        if self.art_url:
            md['mpris:artUrl'] = GLib.Variant('s', self.art_url)
        return md

    def position(self):
        pos = self.position_base
        if self.playing:
            pos += time.monotonic() - self._started
        return min(pos, self._track()[3] - 0.1)

    def _resume_clock(self):
        self._started = time.monotonic()

    def _emit(self, changed):
        self._conn.emit_signal(None, PATH, 'org.freedesktop.DBus.Properties',
                               'PropertiesChanged',
                               GLib.Variant('(sa{sv}as)', [IFACE_PLAYER, changed, []]))

    def _set_playing(self, playing):
        self.position_base = self.position()
        self.playing = playing
        self._resume_clock()
        self._emit({'PlaybackStatus': GLib.Variant('s', 'Playing' if playing else 'Paused')})

    # ---- methods ----
    def on_method(self, conn, sender, path, iface, method, params, invocation):
        args = params.unpack() if params is not None else ()
        if iface == IFACE_PLAYER:
            if method == 'PlayPause':
                self._set_playing(not self.playing)
            elif method == 'Play':
                self._set_playing(True)
            elif method == 'Pause':
                self._set_playing(False)
            elif method == 'Stop':
                self.position_base = 0.0
                self._set_playing(False)
            elif method in ('Next', 'Previous'):
                if method == 'Next':
                    self.idx = (self.idx + 1) % len(self.tracks)
                else:
                    self.idx = (self.idx - 1) % len(self.tracks)
                self.position_base = 0.0
                self._resume_clock()
                self.playing = True
                self._emit({
                    'Metadata': GLib.Variant('a{sv}', self.metadata()),
                    'PlaybackStatus': GLib.Variant('s', 'Playing'),
                })
            elif method == 'Seek':
                self.position_base = max(0.0, self.position() + args[0] / 1_000_000)
                self._resume_clock()
            elif method == 'SetPosition':
                trackid, pos_us = args
                self.position_base = max(0.0, pos_us / 1_000_000)
                self._resume_clock()
        invocation.return_value(None)

    def on_get_property(self, conn, sender, path, iface, prop):
        if iface == IFACE_ROOT:
            vals = {
                'CanQuit': GLib.Variant('b', True),
                'CanRaise': GLib.Variant('b', False),
                'HasTrackList': GLib.Variant('b', False),
                'Identity': GLib.Variant('s', 'Obsidian Mock Player'),
                'DesktopEntry': GLib.Variant('s', 'mock-player'),
                'SupportedUriSchemes': GLib.Variant('as', ['file', 'https']),
                'SupportedMimeTypes': GLib.Variant('as', ['audio/mpeg']),
            }
            return vals.get(prop)
        if iface == IFACE_PLAYER:
            if prop == 'PlaybackStatus':
                return GLib.Variant('s', 'Playing' if self.playing else 'Paused')
            if prop == 'LoopStatus':
                return GLib.Variant('s', 'None')
            if prop == 'Rate':
                return GLib.Variant('d', 1.0)
            if prop == 'Shuffle':
                return GLib.Variant('b', False)
            if prop == 'Metadata':
                return GLib.Variant('a{sv}', self.metadata())
            if prop == 'Volume':
                return GLib.Variant('d', self.volume)
            if prop == 'Position':
                return GLib.Variant('x', int(self.position() * 1_000_000))
            if prop == 'MinimumRate':
                return GLib.Variant('d', 1.0)
            if prop == 'MaximumRate':
                return GLib.Variant('d', 1.0)
            if prop in ('CanGoNext', 'CanGoPrevious', 'CanPlay', 'CanPause', 'CanSeek', 'CanControl'):
                return GLib.Variant('b', True)
        return None

    def on_set_property(self, conn, sender, path, iface, prop, value):
        if iface == IFACE_PLAYER and prop == 'Volume':
            self.volume = max(0.0, min(1.0, value.get_double()))
            self._emit({'Volume': GLib.Variant('d', self.volume)})
            return True
        return False

    def start(self):
        def on_bus(conn, name):
            self._conn = conn
            node = Gio.DBusNodeInfo.new_for_xml(XML)
            for iface_info in node.interfaces:
                conn.register_object(PATH, iface_info, self.on_method,
                                     self.on_get_property, self.on_set_property)
            print('MOCK_MPRIS_READY', flush=True)

        def on_name(conn, name):
            pass

        Gio.bus_own_name(Gio.BusType.SESSION, BUS_NAME, Gio.BusNameOwnerFlags.NONE,
                         on_bus, on_name, lambda *_: sys.exit(1))
        self._loop.run()


if __name__ == '__main__':
    ap = argparse.ArgumentParser()
    ap.add_argument('--art', default='')
    ap.add_argument('--paused', action='store_true')
    args = ap.parse_args()
    art = ''
    if args.art:
        from pathlib import Path
        art = Path(args.art).absolute().as_uri()
    MockPlayer(art, not args.paused).start()
