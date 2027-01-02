# WSJT-W: kickoff

Written December 31, 2026, from a planning session in the Logbook Magic project.

## What this is

Logbook Magic (`~/logbookmagic`, public at github.com/ww8l/logbookmagic, GPL-3.0) is Tim's ham radio logger, written in Rust and TypeScript. Tim is WW8L. He wants it to run WSJT-X fully: decodes, answering, calling CQ, and changing band, mode and frequency.

Stock WSJT-X accepts some commands over UDP, but it can't be told to start CQ, choose the slot, or set the frequency. WSJT-W adds what's missing. The two programs share no code and talk only over UDP.

**Logbook Magic's side is not built yet.** Until it is, test with a small script (step 3).

## Goals

**Control, over the existing UDP link**

- Frequency: set the exact dial frequency through WSJT-X's own radio connection, so the two programs never fight over the radio
- Band: change band and land on WSJT-X's working frequency for the current mode
- Mode: FT8, FT4 and the rest
- Time slot: even or odd
- CQ: set the message (CQ, CQ DX, CQ POTA and so on) and start calling
- Transmit: turn Enable Tx on and off, and choose which message goes next
- Audio offsets: set the transmit and receive positions
- Stations: answer a decode, or set a call and grid (stock already does most of this)
- Report the real state after each change, and whether each command was done or refused, and why
- Announce itself as WSJT-W, with a protocol version, so Logbook Magic knows full control is available

**Safety**

- Halt always works and overrides everything else
- Every remotely started transmission has a time limit, and stops if Logbook Magic goes away
- Changing frequency, band or mode halts transmit first, and it stays off
- If the radio doesn't confirm a change, transmit stays off
- It never starts transmitting by itself
- Bad commands are refused and unknown ones ignored

**Still a normal WSJT-X**

- Decoding, transmitting, logging and rig control are the same as stock 3.0.2. All of WSJT-X's radio support stays as it is, and no radio is special
- Other programs that use the stock UDP messages keep working
- It runs beside the installed copies, with its own name and settings, and several at once

**Easy to maintain**

- A small patch in few files
- One documented command to build, on the Mac first and Windows later

**Not in this project:** who to answer, worked-before checks, when to call CQ, band limits. Logbook Magic does those. Audio devices, radio type and ports stay in WSJT-X's own settings.

## Decisions already made

| Decision | Choice |
| --- | --- |
| Base | WSJT-X tag `v3.0.2`, the newest stable tag on December 31, 2026. Not a 3.3 beta |
| Name | WSJT-W. Tim chose it knowing the trademark policy below |
| Repo | Public, `ww8l/wsjt-w` on GitHub |
| Folder | `~/wsjt-w` |
| First platform | This Mac (Apple silicon). Windows later |
| Test radio | Not decided, and no need to. Tim picks one at step 6 |

**Trademark policy.** WSJT-X's `TRADEMARK.md` (on its master branch, added September 2026) asks people who distribute a changed version not to use "WSJT" in its main name. Tim knows this and chose WSJT-W. Don't reopen it, but:

- keep the name in as few places as possible, so a rename is easy if it's ever needed
- state "based on WSJT-X, not affiliated with or endorsed by the WSJT Development Team" in the README and About box
- use our own version numbers, not ones that look like WSJT-X releases, and don't use their icons
- send the program's own name with PSK Reporter spots, which the policy asks for

## Steps

Do these in order. Each ends with something Tim can see.

### Step 0: Repo

This folder isn't empty, so don't clone into it. Instead:

```bash
git init -b main
git remote add upstream https://github.com/WSJTX/wsjtx.git
git fetch upstream tag v3.0.2
git reset --hard v3.0.2
```

Our four files aren't in the upstream source, so `git reset --hard` leaves them alone. Check that they are still there, then commit them as the first commit on top of `v3.0.2`.

- Keep upstream's history, so later versions can be merged or rebased onto.
- The source brings its own `.github/workflows`. Turn these off or remove them on our branch before the first push, so they don't run or fail on our repo.
- Create the public repo `ww8l/wsjt-w` with `gh`, which is signed in on this Mac. Show Tim what will be pushed first. Push only our branch and the `v3.0.2` tag.

*Done when:* `git log` shows our commit on top of `v3.0.2`, and the repo is on GitHub.

### Step 1: Build stock, unchanged

- Work out of the source tree, for example in `build/`. Upstream's `.gitignore` doesn't cover it, so add it.
- Run the project's own tests (`ctest`).
- Build into this folder, not `/Applications`.
- Start it with `--rig-name` set to a new name, such as `wsjtw-test`, so it gets its own settings. Without that it opens the real WSJT-X settings. Use rig "None".
- Write the working build, test and run commands in `CLAUDE.md`.

*Done when:* our build opens, decodes the recorded FT8 file `samples/FT8/210703_133430.wav`, and gives the same decodes as the installed WSJT-X on that file.

### Step 2: Its own identity

Change the application name so settings, logs, the lock file, shared memory and the UDP Id are all WSJT-W's own. Change the bundle name and identifier, the window title, the About box, the PSK Reporter name and the README.

*Done when:* it runs at the same time as an installed WSJT-X, and a before and after listing shows no WSJT-X file changed.

*Result:* done on the Mac.

- The name and the base version are set once each, in `CMakeLists.txt` (`PROJECT_BUNDLE_NAME`, `WSJTX_BASE_VERSION`), and reach the code through `wsjtx_config.h`. WSJT-W's own version is the `project ()` version, the release date. A few messages, the two ADIF `programid` fields, the bundle ID and the file names below still name it directly.
- `base_version ()` gives the WSJT-X version, for the places that look up WSJT-X's sample list and manual by version.
- Two things every WSJT-X copy shares would have been shared with WSJT-W too, so they have new names: the event logging settings (`wsjtw_log_config.ini`) and the QMAP shared memory (`mem_qmap_wsjtw`, changed in our QMAP as well). Stock QMAP therefore won't link to WSJT-W; use the one in our app.
- Diagnostic logs go in `logs/WSJT-W/` on the Desktop.
- Left as it was: tooltips and messages that say "WSJT-X" in passing (changing them breaks their translations), data file names such as `wsjtx_log.adi`, and the "WSJTX" client name given to Hamlib, which may affect how it talks to some radios.
- Not done, left for step 7: names and icons in the Windows and Linux packages.

### Step 3: Capabilities, results and state

Settle `PROTOCOL.md` with Tim. Add Capabilities, Result and ControlState, and a small test script in `tools/` that can send every message and print what comes back.

*Done when:* the script shows live state from a running copy, and a stock WSJT-X ignores the new messages.

*Result:* done on the Mac, with rig "None" and nothing transmitted.

- Our logic is in `Network/RemoteControl.{hpp,cpp}`. `widgets/mainwindow_remote.cpp` reads the window's state for it. `MessageClient` only carries the messages.
- Changes are found by checking the state five times a second, so no upstream code has to report them.
- For steps 4 and 5: add each command to `supported_commands` and the switch in `RemoteControl.cpp`. Commands that wait for the radio need their Result sent later, and a repeat that arrives meanwhile must not start the action again.
- `note_stop ()` records why transmit is stopping. Call it before any new code that halts transmit.
- The reasons transmit stopped are covered by the unit test but haven't been seen live, because that needs transmitting. Check them at step 5.

### Step 4: Frequency, band, mode, slot, offsets

*Done when:* each works from the script with rig "None", bad values are refused with a reason, and then with a real radio, receive only.

*Result:* done with rig "None", with Hamlib's pretend radio (`rigctld -m 1`), and receive only on Tim's IC-7610 through wfview's TCI server over the LAN (frequency and mode control, without TCI audio).

- Right after a change, WSJT-X reports the frequency it asked for as if it came from the radio. So the radio classes now mark a frequency as `confirmed` only when it was read back at least a second later. This adds about 30 lines to `Transceiver/` and one extra update after each frequency change.
- The real radio showed what the pretend one couldn't: WSJT-X's TCI code silently drops a frequency sent within about 2 seconds of the last one. WSJT-W now sends it again. So on TCI, commands sent back to back take 3 to 5 seconds.
- To make sure a TCI test can't key the radio, set PTT to VOX: the TCI code then never sends a transmit command.
- OmniRig (Windows) isn't a polled radio and never marks a frequency as confirmed, so every change there would time out. Fix it at step 7.
- To test with a pretend radio, run `rigctld -m 1` and choose the rig "Hamlib NET rigctl". A small program between the two can make it round, ignore commands or drop out.
- Checked with silent transmissions on rig "None": a band, frequency and mode command each stopped one in under 0.2 seconds, and transmit stayed off.
- Found on the way, not fixed: two copies started at the same instant can crash one of them, because both create the memory shared with QMAP (`mem_qmap` in `mainwindow.cpp`). Stock has the same code.

### Step 5: CQ, Enable Tx, message choice, and the time limit

Build and test the time limit and the 30-second check **before** the commands that start transmitting. Test with rig "None" and no audio going to a radio: killing the script, pulling the connection, and halting in the middle of a transmission must each stop it.

*Done when:* every one of those stops transmit, shown by tests.

*Result:* done with rig "None" and silent audio. Nothing has been sent to a radio yet.

- Stopped live, in the middle of a transmission: HaltTx, the time limit, SetTxEnabled off (after the message), and a band and a frequency change. A killed script and a cut connection each stopped it after 30 seconds, and it stayed off.
- WSJT-X's "Wait and Reply", on by default, turns transmit on by itself when a station calls. Seen live. After one of our stops or a remote change that is now blocked, by one line in `auto_tx_mode ()` in `mainwindow.cpp`. Without remote control it works as in stock.
- An operator's start is told from WSJT-X's own by mouse or key use in the second before it.
- The unit tests move the clock forward, so a 10-minute limit takes no time to test.
- Not seen live: the operator's own clicks (unit test only), and a Mac going to sleep during a transmission.
- To transmit in a test, WSJT-X needs a valid sound output. Set `OutAttenuation=450` in the profile to silence it.

### Step 6: On the air

Tim picks the radio and is at it. Receive only first, then a dummy load, then a real CQ. Halt is tested at each stage.

*Result:* done on Tim's IC-7610 over USB, in FT8 on 80 m. Nobody answered the CQ, so a full contact hasn't been tried.

- Receive only: decoded 80 m, and the radio confirmed ten band, frequency and mode changes on the first try.
- Dummy load, about half a watt: WSJT-W reached the radio through `rigctld`, so a script could read the radio's own transmit state. In the middle of a transmission, HaltTx unkeyed it in 0.34 seconds, a 3-second limit in 3.36, and silence from the sender in 30.4. Each time it stayed off.
- SetBand unkeyed the radio first (0.34 seconds), then moved it (0.56). It never transmitted on the new band.
- Real CQ, about 49 watts, also through `rigctld`: three full calls, 30 seconds apart. HaltTx in the middle of the fourth unkeyed the radio in 0.37 seconds, and it stayed off.
- The antenna may already have been connected for part of the dummy load test: shortly after it, the receiver was decoding stations at normal strength.
- Watch the audio level. At full output the radio's ALC was at its limit. Turned down 29 dB (`OutAttenuation=290`), ALC was about halfway and the power almost the same.
- The sender has to send KeepAlive. A test script that forgot to was cut off after 30 seconds, in the middle of a transmission.
- HaltTx was repeated on the direct USB connection. WSJT-W reported off in 0.20 seconds. The radio's own state was only read after the test.
- Opening a serial port on a Mac raises DTR for a moment. If the radio keys CW from DTR, keep it out of CW while a program connects.

### First release: 27.1.1, experimental

Tim decided to publish an experimental Mac release before step 7.

- The version is the release date, as in Tim's other programs. The tag adds the WSJT-X version it is based on: `v27.1.1-3.0.2`. Change `VERSION` in `CMakeLists.txt` for each release.
- `tools/package.sh` makes the DMG. It doesn't use WSJT-X's own packaging, whose installer window and ReadMe name WSJT-X and send people to its helpers.
- The app carries its own libraries. They are Homebrew's, built for macOS 26, so that is the oldest version it runs on.
- It is signed ad hoc. A Developer ID certificate would remove the Open Anyway step.
- To check a package, run it with Homebrew blocked: `sandbox-exec -p '(version 1)(allow default)(deny file-read* (subpath "/opt/homebrew"))'`. That found a missing library that a normal run hid.

### Step 7: Later

Windows build (with its names and icons, see step 2), and moving the patch to a newer WSJT-X.

*OmniRig:* written, not yet tried with the real OmniRig. `Transceiver/ConfirmFrequency.hpp` reads the frequency back a second after each request. Its timing is covered by a unit test on the Mac, with a pretend rig.

*Windows:* prepared, not built yet.

- `.github/workflows/wsjtw-windows.yml` builds it on GitHub's Windows machines, tests it, installs it and checks the installed copy. WSJT-X's own workflows are left as they came.
- Names: `wsjtw.exe`, folder `C:\WSJT\wsjtw`, and an installer with its own icon and registry keys, so it can sit beside WSJT-X.
- The decoder is `wsjtw_jt9.exe` on Windows. WSJT-X stops every `jt9.exe` when it starts, so with the same name each program would kill the other's decoder.

*Newer WSJT-X:* waiting for 3.3.0. On January 1, 2027, 3.0.2 was the latest finished version and 3.3.0 was at beta 16. The patch was tried on that beta and not finished:

- 18 files conflict. Most are only names, but the build files are reorganised and use Qt 6 unless told otherwise (`-DWSJTX_QT_MAJOR=5`).
- Turning transmit on was rewritten (`setAutoTxEnabled ()`, `TxControlOrigin`). The block in `auto_tx_mode ()` and everything in `mainwindow_remote.cpp` that starts or stops transmit must be redone there, then tested again with a radio, as in steps 5 and 6.
- It has its own check that the radio took a frequency (`frequency_readback_expected ()`). Use that and drop our `confirmed` changes if it does the job.
- Its new UDP messages are 17 and 18, which don't clash with ours.

## Notes from the source

Read from the `v3.0.2` tag on GitHub on December 31, 2026. Line numbers are for that tag. Nothing has been built or run yet.

**UDP**

- Messages are described in the comment in `Network/NetworkMessage.hpp`. The `Type` list ends with AnnotationInfo (16).
- `Network/MessageClient.cpp` reads incoming messages in a switch near line 246, after checking that requests are accepted (line 237). Unknown types are ignored.
- `Network/NetworkMessage.cpp` line 90 turns any type at or above `maximum_message_type_` into "unknown", so types from 1000 need a change there as well as in the list.
- `widgets/mainwindow.cpp` connects each message to an action, from line 668. Halt clicks the real Halt Tx button, or unchecks Enable Tx when "auto only" is set.
- `UDPExamples/` has a sample server that is useful for testing.
- Stock Configure (15) already sets mode, submode, T/R period, Rx offset, DX call and grid. It has no reply. It can also move the frequency if the current one isn't in the table for the new mode.

**Where the new commands would connect**, all in `widgets/mainwindow.cpp`:

| Need | Look at |
| --- | --- |
| Frequency | `setRig` (13925), `band_changed` (12134) |
| Band | `on_bandComboBox_activated` (12118) |
| Mode | `set_mode` (15421), `remote_configure` (15454) |
| Slot | `txFirstCheckBox`, `m_txFirst` (8671) |
| Enable Tx | `auto_tx_mode` (3834), `on_autoButton_clicked` (3781) |
| Halt | `on_stopTxButton_clicked` (12354) |
| Offsets | `on_TxFreqSpinBox_valueChanged` (11821), `on_RxFreqSpinBox_valueChanged` (11865) |
| Radio's reply | `handle_transceiver_update` (12499), `handle_transceiver_failure` (12623) |
| CQ text | `genCQMsg` |

**Things that could catch you out**

- `setRig` gives no error. It does nothing to the radio if WSJT-X isn't monitoring, if the radio is offline, or if it is transmitting without "Allow Tx frequency changes". Check those first and refuse, and don't report success until the radio's own update arrives.
- The Tx watchdog (`tx_watchdog`, 14106) can be turned off in settings, and the stock FreeText message resets it. Our time limit must not depend on it.
- `mainwindow.cpp` is over 17,000 lines. Put our logic in its own class and call into the window from there.
- The app name is set in `main.cpp` (142), and `--rig-name` adds to it (206). Settings, the lock file and the UDP Id come from it, and shared memory does when there is more than one copy.
- "WSJT-X" is also written directly in `mainwindow.cpp` (556, PSK Reporter, and 4120, a user agent), `revision_utils.cpp` (116) and `Configuration.cpp` (3722). There will be others.
- The even slot is "transmit first" in FT8. Check what it means in the other modes.

**Building on this Mac**

- *Step 1 result:* 3.0.2 builds unchanged with Homebrew's libraries and nothing extra installed. `tools/dev.sh` has the working settings. All 6 upstream tests pass. On `210703_133430.wav` the app gives the same 18 decodes as 3.3.0-beta1, and the command-line decoder gives the same 21 as both installed apps.
- *Settled at step 4, left alone:* the build doesn't find Hamlib's cache function, because that check isn't told where Homebrew's headers are. So `HamlibTransceiver.cpp` (822) leaves Hamlib's cache on while it works out the radio's frequency resolution. The official 3.3.0-beta1 doesn't turn it off either, so ours behaves the same.
- Apple silicon, Homebrew. Installed: cmake 4.3.3, gcc and gfortran 15.2, Qt 5.15 (`qt@5`), Boost 1.90, FFTW 3.3.11, Hamlib 4.7.1, libusb, PortAudio, asciidoctor, libtool. **Not** installed: autoconf, automake, texinfo. They may not be needed if Homebrew's Hamlib works.
- Upstream's own Mac build is in `.github/workflows/build-macos.yml`. Read it before inventing a build. It uses Hamlib 4.7.1, and builds its libraries from source so the app runs on other Macs. We only need it to run here, so try Homebrew's libraries first.
- Flags it uses that we probably want: `-DCMAKE_POLICY_VERSION_MINIMUM=3.5` (the project asks for an old CMake), `-DWSJT_SKIP_MANPAGES=ON`, `-DWSJT_BUILD_TESTS=ON`.
- `-DWSJT_SKIP_MAP65=ON`: the source says MAP65 fails to build with GCC 15, which is what's installed. We don't need MAP65.
- `-DWSJT_GENERATE_DOCS=OFF` should save time.
- The build insists on a static `libgomp.a`. Homebrew's gcc has one, at `/opt/homebrew/opt/gcc/lib/gcc/current/libgomp.a`. If it isn't found, set `WSJT_MACOS_LIBGOMP_LIBRARY`.
- The `INSTALL` file's Mac section is old. Prefer the workflow.
- macOS asks for microphone access the first time a new build runs. Tim clicks that himself.
- WSJT-X needs more shared memory than macOS gives by default. This Mac is already set up for it (`shmmax` 104857600). Each running copy uses some.

**Tim's WSJT-X setups on this Mac**

- `/Applications/wsjtx.app` is **WSJT-Z** built on 3.0.0, not stock WSJT-X (found at step 1). `/Applications/wsjtx-3.2.app` is really WSJT-X 3.3.0-beta1, and says it stops working after January 5, 2027.
- About ten setups (KX3, IC-7610, IC-705, Flex and others), each with its own settings in `~/Library/Preferences/WSJT-X*.ini` and data in `~/Library/Application Support/WSJT-X*`. Treat all of these as read-only.
- They all send UDP to 127.0.0.1 port 2237. For testing, use a different port, such as 2240, so nothing else is disturbed.

**WSJT-Z** (github.com/sq9fve/wsjt-z) is another GPL fork with Auto CQ built in. Its code for starting CQ may be worth reading. If any is copied, keep its copyright notice and say where it came from.

## Calling CQ and the rules

A control operator is present for every CQ run, and starts each one. Before building anything that repeats CQ or answers without the operator, go through the FCC automatic control rules with Tim.

The 10-minute, 30-second and 5-second limits in `PROTOCOL.md` are starting values, not decisions. Confirm them with Tim at step 3.
