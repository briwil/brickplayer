# BrickPlayer

A Poweramp-style FLAC player for the TrimUI Brick Hammer running Knulli.

**Download:** open [Releases](../../releases) and get `BrickPlayer.zip` from the newest one.

**Install:** unzip it, copy `BrickPlayer.sh` and the `brickplayer` folder into `share/roms/ports`
on the Brick, restart, and open it under Ports.

**Now Playing:** LEFT and RIGHT change songs, L1 and R1 wind back and forward 10 seconds. These work with the screen off too, and so does A for pause and play.

**Record:** Y turns the screen off, Y again shows a spinning record with the cover in the middle, Y again a white cassette with the
song written on its label, then a black one, and Y once more goes back to the usual screen.

**Playlists:** the Shuffle All row at the top plays the whole list in random order. In the list of playlists,
SELECT deletes one (it asks first). The songs stay; the file is renamed to end in `.deleted`.

**Rating:** on Now Playing, UP and DOWN move one step between liked, neutral and disliked. Rating only
updates the lists; playback carries on. START (or the Now Playing front button)
opens the song menu: Like, Dislike, Add to playlist and New playlist. Liked songs go in the "Highly Rated" playlist, disliked ones in "Low Rated". In the Low Rated list, SELECT deletes those files from the card (it asks first).
Playlists are `.m3u8` files in `music/Playlists`.

**Preamp:** the Pre slider on the EQ screen sets the overall level. Lower it if loud parts sound squashed.

**Your own equalizer settings:** press START on the equalizer screen, type a name and save. X steps
through the built-in presets and then yours.

**Headphone correction:** put AutoEq `ParametricEQ.txt` files in `brickplayer/headphones`
(from https://github.com/jaakkopasanen/AutoEq), then pick one with SELECT on the equalizer screen.

**Quit:** choose Quit at the bottom of the library menu, or hold any two buttons for 3 seconds.

**Problems:** send the file `roms/ports/brickplayer/log.txt`.

## Plan
1. Test app: screen, buttons, headphone sound (done)
2. Library: artists, albums, queue, Poweramp playlists, screen-off (testing)
3. Now Playing art and waveform, ReplayGain, MP3 and M4A, search (testing)
4. Sound: 10-band EQ, bass/treble, presets, headphone correction, extra buttons (testing)
5. Poweramp-style library (all songs, folders, albums, genres, years, recently played), mini player,
   song menu and playlists, rescan (testing)
6. Later: crossfade, Bluetooth

## Choices so far
About 400 GB of FLAC; browse by artist and playlists; wired headphones first;
keeps playing with the screen off; Poweramp-like dark layout with original artwork.
