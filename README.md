<h1 align="center">cs2voice</h1>

<p align="center">
  <img alt="C++20" src="https://img.shields.io/badge/C%2B%2B-20-00599C?style=for-the-badge&logo=cplusplus&logoColor=white">
  <img alt="TypeScript and React" src="https://img.shields.io/badge/TypeScript-React-3178C6?style=for-the-badge&logo=typescript&logoColor=white">
  <img alt="Windows 10 and 11" src="https://img.shields.io/badge/Windows-10%20%7C%2011-0078D4?style=for-the-badge">
  <br>
  <a href="https://github.com/krisoft20/cs2voice/releases/latest"><img alt="Release" src="https://img.shields.io/github/v/release/krisoft20/cs2voice?style=for-the-badge&color=F26B21"></a>
  <a href="LICENSE"><img alt="License GPL-3.0" src="https://img.shields.io/badge/license-GPL--3.0-44CC11?style=for-the-badge"></a>
  <a href="https://discord.gg/4vsvva5GHM"><img alt="Discord" src="https://img.shields.io/badge/Discord-5865F2?style=for-the-badge&logo=discord&logoColor=white"></a>
</p>

<p align="center">
  Free Windows app that plays the voice chat from your CS2 demos, with stats, a 2D radar, Steam replays and clips.
</p>

<p align="center">
  <a href="https://apps.microsoft.com/detail/9pdv2hrck9ws?mode=direct"><img src="https://get.microsoft.com/images/en-us%20dark.svg" width="200" alt="Get it from Microsoft Store"></a>
</p>

<p align="center">
  <a href="https://github.com/krisoft20/cs2voice/releases/latest/download/cs2voice.exe">Download cs2voice.exe</a> ·
  <a href="https://krisoft20.github.io/cs2voice/">Website</a> ·
  <a href="https://discord.gg/4vsvva5GHM">Discord</a>
</p>

<p align="center">
  <img src="docs/overview.png" width="900" alt="A FACEIT match in cs2voice: demo list, both teams with Elo, K/D/A and rating, and the match awards">
</p>

<p align="center">
  <img src="docs/players.png" width="900" alt="Players tab: one player's rating, K/D, ADR, KAST, aim accuracy, time to damage, reaction time and crosshair placement for the match">
</p>

## Download

[Microsoft Store](https://apps.microsoft.com/detail/9pdv2hrck9ws?mode=direct) or [cs2voice.exe](https://github.com/krisoft20/cs2voice/releases/latest/download/cs2voice.exe). The exe is one file, no installer, and it updates itself.

The exe isn't signed, so the first time you run it Windows shows "Windows protected your PC". Click **More info**, then **Run anyway**. The Store version doesn't have this.

cs2voice is free and only comes from this repo and the Microsoft Store. cs2voice.com is a different service.

## Voice chat

FACEIT demos have everyone's voice chat in them, your team's and the enemy's. Open a demo, go to Voices and play a round. You see who talked and when, next to the kills and the bomb.

- Listen to everyone or to one team
- Volume and mute for each player
- Skip silence, change the speed
- Save a part as a WAV file

Valve matchmaking demos don't have voice, so there is nothing to play there. The rest of the app still works with them.

<img src="docs/voices.png" width="900" alt="Voices tab: round timeline and one row per player showing when they talked">

## The rest of a match

- Overview: scoreboard with FACEIT level and Elo, ratings, and awards like MVP, entry and shotcaller
- Players: rating, round swing, K/D, ADR, KAST, time to damage, reaction time, crosshair placement, counter strafing, first shot accuracy
- Open a stat in Players to see the kills and deaths it came from
- Ping, FPS and sensitivity of every player
- Steam account age and VAC bans
- How many times you played with or against each player before
- Details: every round with its kills and economy
- Radar: 2D replay of each round with paths, duels and grenades. Each throw shows how it was thrown and has a `setpos` to copy
- Crosshairs of all ten players
- Skins with float, pattern and stickers

**Watch in game** copies the command for the CS2 console. While the demo plays in CS2, a marker in the game chat can show who is talking (off by default). A demo that crashes CS2 because of the pet chicken bug can be fixed with one button.

## Replays and clips

Replays needs background recording turned on in Steam (Settings, Game Recording, Record in background). It plays that video with the rounds and kills from the demo on the timeline.

- Jump by round, kill, death or Steam bookmark
- Highlight mode skips from one of your moments to the next
- Speed control and frame by frame
- Save a match before Steam deletes it, with freeze time and the time after you die cut out
- Keep your last few matches automatically

Clips are cut from a replay. Pick a Discord limit (20, 50 or 500 MB), make the clip and paste it in Discord. It can have the voice chat from the demo in it. The Clips page keeps them all, with search and favourites.

<img src="docs/replays.png" width="900" alt="Replays: a Steam recording with kills on the timeline and rounds on the right">

## Track

Stats from all your demos in one place. Results stay after you delete the demo.

- Rating, win rate, K/D, ADR, KAST, round swing and FACEIT Elo over time
- By map and by side
- Kills by weapon, clutches, entry and flash success
- When you play: by hour and by weekday

<img src="docs/track.png" width="900" alt="Track: rating, win rate, K/D, ADR, KAST and FACEIT Elo over time">

## FACEIT and Steam

Both sites open inside the app.

- Sign in and your new demos download on their own: FACEIT matches, and Premier, Competitive and Wingman from Steam
- FACEIT match rooms get win rates per map, your earlier matches with each player and a mark on possible smurfs
- Matches on FACEIT pages get an **Open in cs2voice** button
- A notice when your FACEIT match is found, and a Join button when the server is ready
- Trackers and ads on FACEIT are blocked

## Servers

- Favourite community servers, with import from Steam favourites
- WarmupServer and CYBERSHOKE server lists
- History of the servers you joined
- Blocking Valve matchmaking regions (a Windows firewall rule, needs admin)

## Other

- Demos are found in the CS2 replays folder, Downloads and folders you add. Search by player or map
- Cleanup of old demos, with a review before anything is removed
- One backup file for your results and settings, with an optional password
- Can be installed to the Start menu, sit in the tray and start with Windows
- Background work pauses while you are in a match
- 10 languages

## Requirements

Windows 10 or 11 and CS2 installed, because maps, icons and skins are read from the game files. On Windows 10 you may get a prompt to install the WebView2 Runtime.

## Privacy

There is no cs2voice server and nothing from your demos is uploaded. Internet is used for update checks, the Steam and FACEIT profiles of players in your demos (avatars, Elo), server lists, and the FACEIT and Steam tabs. The full list is in [PRIVACY.md](PRIVACY.md).

## Help

Bugs go to [issues](https://github.com/krisoft20/cs2voice/issues), questions to [Discord](https://discord.gg/4vsvva5GHM). Build steps are in [BUILDING.md](BUILDING.md). If you want to translate or send a fix, see [CONTRIBUTING.md](CONTRIBUTING.md).

## License

[GPL-3.0](LICENSE), with two exceptions. The zstd and bzip2 decoders (`core/parser/demo/zstdx.*` and `bz2x.*`) are MIT. The WebView2 SDK in `third_party/webview2` is Microsoft's and has its own [license](third_party/webview2/LICENSE.txt).

Not affiliated with Valve or FACEIT.
