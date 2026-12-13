# BrickPlayer

A Poweramp-style FLAC player for the TrimUI Brick Hammer running Knulli.

**Download:** open [Releases](../../releases) and get `BrickPlayer.zip` from the newest one.

**Install:** unzip it, copy `BrickPlayer.sh` and the `brickplayer` folder into `share/roms/ports`
on the Brick, restart, and open it under Ports.

**Headphone correction:** put AutoEq `ParametricEQ.txt` files in `brickplayer/headphones`
(from https://github.com/jaakkopasanen/AutoEq), then pick one with SELECT on the equalizer screen.

**Problems:** send the file `roms/ports/brickplayer/log.txt`.

## Plan
1. Test app: screen, buttons, headphone sound (done)
2. Library: artists, albums, queue, Poweramp playlists, screen-off (testing)
3. Now Playing art and waveform, ReplayGain, MP3 and M4A, search (testing)
4. Sound: 10-band EQ, bass/treble, presets, headphone correction, extra buttons (testing)
5. Later: crossfade, Bluetooth

## Choices so far
About 400 GB of FLAC; browse by artist and playlists; wired headphones first;
keeps playing with the screen off; Poweramp-like dark layout with original artwork.
