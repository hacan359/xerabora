---
name: Bug report
about: Create a report to help us improve
title: ''
labels: bug
assignees: ''
type: Bug

---

---
name: Problem
about: A game hangs, an achievement does not unlock, the client fails.
title: "[Bug] "
labels: bug
assignees: ''
<!--
One issue per game or per problem. Put the game and its serial in the title:
[Bug] Sly Cooper SCUS_971.98: hangs on the first loading screen

Do the clean start first:
https://github.com/hacan359/xerabora/blob/main/docs/TROUBLESHOOTING.md#a-clean-start
For a locked achievement, check the list first:
https://github.com/hacan359/xerabora/discussions/12
What went wrong (keep one):
the game hangs or does not start / an achievement did not unlock / an achievement unlocked by itself / no connection between the console and the client / the client / game patches or the network gamepad / something else
Release: v2.8.0
Client version on the TV (after RA: test PC connection): xerabora/2.8.0
Client runs on: Windows / Linux x86_64 / Linux aarch64 / macOS / Android
ELF: OPL-RA-debug.ELF / OPL-RA.ELF
Console and network adapter: SCPH-xxxxx, fat or slim, adapter
Where the game is: USB stick / internal HDD / MMCE / MX4SIO / disc / network share (SMB) / from the PC / PS1 through POPStarter
Game, serial, image file name:
Runs on plain OPL from the same device: yes / no / not tried
What you did and what you saw
1.
2.
3.
If the game hangs: how many seconds after the start.
What you expected
Logs (drag the files here, do not paste them)
`xerabora.log` from the client's folder: `%LOCALAPPDATA%\xerabora`, `~/.config/xerabora`; Android: Back → Send log
`RA\launch.txt` from the stick or the share (debug ELF only)
for an achievement: SAVE THE LAST MINUTE on SETTINGS, in the TEST MODE pane, right after it happens (leave the TEST MODE switch off)
Clean start
[ ] The ELF and the client come from the same release, older ELFs are gone
[ ] One client runs on the whole network
[ ] I ran RA: check game support on this game with this release
