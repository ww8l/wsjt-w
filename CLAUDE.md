# WSJT-W

A fork of WSJT-X 3.0.2 that adds full remote control over WSJT-X's existing UDP link, for the ham radio logger Logbook Magic.
WSJT-W is the modem and holds the radio. Logbook Magic decides who to call, when to call CQ and when to stop.

Read `KICKOFF.md` (goals, steps, source notes) before starting, and `PROTOCOL.md` (the added messages) before touching the UDP code.
If either is unclear or wrong, ask. If a decision changes, update the file in the same commit.

## Rules that never bend

1. **Transmit always stops.** Halt overrides everything. Every remotely started transmission has a time limit, enforced here and not by Logbook Magic.
2. **Never transmit by surprise.** Nothing transmits at launch, after a reconnect, or after a frequency, band or mode change, until told to again.
3. **Commands need permission.** Added commands work only when "Accept UDP requests" is on.
4. **Still a normal WSJT-X.** Without Logbook Magic it behaves like stock 3.0.2. Existing UDP messages keep their numbers, fields and meaning.
5. **Never touch the installed WSJT-X copies** in `/Applications`, their settings, or their logs.
6. **Small patch.** Put new code in new files where possible, and keep edits to upstream files short, so moving to a newer version stays easy.

## Project rules

- Licence: GPL-3.0, same as upstream. Keep every upstream copyright notice, `COPYING` and `AUTHORS`.
- The repo is public. Never commit settings files (`.ini`), logs, passwords, keys or real contacts.
- Say "based on WSJT-X", never anything that suggests it is official. Don't use WSJT-X's icons.
- Don't add answering rules, worked-before checks or log features. Those belong in Logbook Magic.
- Don't run anything that can key a radio unless Tim is there and has said to go ahead. Automated tests use no radio (rig "None") and no audio to a radio.
- Work one step of `KICKOFF.md` at a time.
- Ask Tim questions one at a time, not as a list.

## Commands

| | |
| --- | --- |
| Build | `tools/dev.sh build` |
| Test | `tools/dev.sh test` |
| Run | `tools/dev.sh run` |
| Make the installer | `tools/package.sh` (build first) |
| Talk to it | `tools/remote.py` (`--list` shows the messages) |

Output goes in `build/`, which git ignores. `run` opens `build/install/WSJT-W.app` with its own test settings (`WSJT-W - dev`), rig None, monitor off, UDP port 2240 and "Accept UDP requests" on.
Opened without `--rig-name`, WSJT-W uses the `WSJT-W` settings, and a new setup sends to UDP port 2237 like WSJT-X does.
