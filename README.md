<div align="center">
  <img src="icon.png">
  <h3>wiidrome</h3>
  <p>Navidrome client for the Wii.</p>
</div>

A (not so) feature-rich Navidrome client targeting the Nintendo Wii, written in C and tested on both Dolphin Emulator and actual Wii hardware.

### features:
- login in the app, it remembers you (saves a token, not your password, http only for now)
- mp3 playback (uses server-side transcoding if the server doesn't provide mp3 directly)
- home menu with artists, albums, songs, genres, decades, recently added and more
- search, favourites, playlists and a queue (hold A on anything for more options)
- album covers
- synced lyrics from your server, or [lrc.red](https://lrc.red) if it has none
- scrobbling
- simple text-based UI for now, with color themes (Home > Settings > Themes) and screensavers that move with the music (Home > Settings > Screensaver), plus a clock (Home > Settings > Clock)
- 60fps player with a small visualizer, shuffle/repeat, volume and more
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

Extra letters are from the Linux console fonts (kbd, GPL-2.0-or-later) and [GNU Unifont](https://unifoundry.com/unifont/) (GPL-2.0-or-later with the font exception, or OFL-1.1).
