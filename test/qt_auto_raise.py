#!/usr/bin/env python3
"""Check playlist auto-advance with python3 test/qt_auto_raise.py BUILD/bin/hakone-static."""

import argparse
import os
from pathlib import Path
import subprocess
import tempfile


def check(player, home, policy, expected, video_tracks=1):
    env = dict(os.environ, HOME=str(home), QT_QPA_PLATFORM='offscreen',
               QT_QUICK_BACKEND='software', QT_FORCE_STDERR_LOGGING='1',
               QT_QPA_PLATFORMTHEME='', DBUS_SESSION_BUS_ADDRESS='unix:path=' + str(home / 'no-bus'))
    for kind in ('CONFIG', 'DATA', 'CACHE', 'STATE'):
        env[f'XDG_{kind}_HOME'] = str(home / kind.lower())
    env['XDG_RUNTIME_DIR'] = str(home)
    sample = (f'mock://video_track_count={video_tracks};audio_track_count=1;'
              'video_width=128;video_height=72;length=900000')
    result = subprocess.run([
        str(player), '-vv', '--ignore-config', '--no-one-instance', '--no-media-library',
        '--no-metadata-network-access', '--no-qt-system-tray', '--no-qt-privacy-ask',
        '--intf=qt', '--qt-compositor=dummy', '--vout=dummy', '--aout=dummy',
        f'--qt-auto-raise={policy}', '--play-and-exit', sample, sample, sample,
    ], env=env, stderr=subprocess.PIPE, timeout=30, check=True)

    # Qt's offscreen platform logs every window raise. Check each item so
    # suppressing the initial user-requested raise cannot pass the test.
    items = result.stderr.split(b'on_player_current_media_changed')[1:]
    raises = [item.count(b'does not support raise()') for item in items]
    if raises != expected:
        raise AssertionError(f'--qt-auto-raise={policy} expected {expected}, got {raises}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('player', type=Path)
    player = parser.parse_args().player.resolve()
    with tempfile.TemporaryDirectory() as profile:
        # Video output and audio input changes take separate paths in MainCtx.
        check(player, Path(profile), 1, [1, 0, 0])
        check(player, Path(profile), 2, [1, 0, 0], video_tracks=0)
        check(player, Path(profile), 0, [0, 0, 0])
