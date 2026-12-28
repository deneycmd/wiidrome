<div align="center">
  <h3>wiidrome</h3>
  <p>Lightweight Navidrome client for the Wii</p>
</div>

A (not so) feature-rich Navidrome client targeting the Nintendo Wii, written in C and tested on both Dolphin Emulator and actual Wii hardware via the Homebrew Channel (HBC).

### features:
- log in right in the app, it remembers you (only a login token is saved, not your password; http servers only for now)
- mp3 playback (uses server-side transcoding if the server doesn't provide mp3 directly)
- scrobbling (now playing, and a play after half the song or 4 minutes)
- home menu with artists, albums, songs, genres, decades, recently added, recently played and most played
- search, favourites and playlists (hold A on anything for more options)
- queue you can edit
- album covers
- lyrics that follow the song, from your server or [lrc.red](https://lrc.red) if it has none (sends the song and artist name there)
- simple text-based UI for now
- functional player with a small visualizer that follows the music, shuffle/repeat, volume and more
### screenshots:

<table>
  <tr>
    <td align="center">
      <strong>Library</strong>
    </td>
    <td align="center">
      <strong>Now Playing</strong>
    </td>
  </tr>
  <tr>
    <td>
      <img src="screenshots/library.png" width="100%">
    </td>
    <td>
      <img src="screenshots/player.png" width="100%">
    </td>
  </tr>
</table>

<sub>screenshots captured using Dolphin Emulator</sub>

### contributions:
PRs and Issues are welcome! We intend to maintain this project further in our free time, so please avoid low-effort or AI-generated contributions that haven't been reviewed and tested.

Whilst we aren't against the use of AI, we expect contributions to be properly understood, tested and maintained.

### license:
This project is licensed under the AGPL-3.0 license.

The extra letters come from the Linux console fonts (kbd, GPL-2.0-or-later) and [GNU Unifont](https://unifoundry.com/unifont/) (GPL-2.0-or-later with the font exception, or OFL-1.1).
