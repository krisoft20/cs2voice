# Privacy

cs2voice has no server of its own. Demos are read on your PC and nothing is uploaded. The app goes online only to:

- check GitHub for a new version. Settings can turn this off.
- read the public Steam profiles of the players in your demos, for avatars and account age.
- read FACEIT for the level and Elo of players in your FACEIT demos, and for your own Elo history. One switch in
  Settings turns off both this and the Steam lookups.
- show FACEIT and Steam in their tabs and, when you are signed in there, download your new demos from Valve and
  FACEIT.
- download the server lists of WarmupServer and CYBERSHOKE when you open Servers, ask the servers on screen for
  their name, map and player count, download Valve's public list of regions and ping them.
- download the WebView2 Runtime, if it is missing and you agree.

Sign-ins in the FACEIT and Steam tabs stay in the app's own browser profile on this PC and go only to those sites.

The app's data (caches, settings, log, downloaded demos) is in `%LOCALAPPDATA%\cs2voice`. A backup file holds your
match results, the players you met, Track history and settings, and optionally clips and saved replays. Demos and
sign-ins are never in it.

One file, `gamestate_integration_cs2voice.cfg`, is added to the CS2 `cfg` folder. With it CS2 sends the state of your
match to the app on your own PC (127.0.0.1), so background work and downloads pause while you play. This is Valve's
game state integration.
