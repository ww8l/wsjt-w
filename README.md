# WSJT-W

> ## ⚠️ Experimental
>
> **WSJT-W is an early test version, and it can make your radio transmit, including on command from another program.** Expect bugs.
>
> - Stay at the radio while it runs, and have another way to switch the transmitter off.
> - Keep your normal WSJT-X installed. WSJT-W runs beside it, with its own settings and log.
> - It comes with no warranty. You are the control operator and responsible for what your station sends.

WSJT-W is a modified version of WSJT-X that lets a logging program fully control it over WSJT-X's existing UDP link. It is made for the ham radio logger [Logbook Magic](https://github.com/ww8l/logbookmagic), which doesn't use it yet.

**Based on WSJT-X 3.0.2. WSJT-W is not affiliated with or endorsed by the WSJT Development Team.** Please don't send them problems with this program: [report them here](https://github.com/ww8l/wsjt-w/issues). For the official program, see the [WSJT-X home page](https://wsjt.sourceforge.io/wsjtx.html).

## Status

The remote control messages are built: frequency, band, mode, CQ, transmit on and off, and halt. `PROTOCOL.md` describes them. They work only when "Accept UDP requests" is on. Anything started remotely has a time limit of 10 minutes or less. When they aren't used, WSJT-W is meant to behave like WSJT-X 3.0.2.

**What has been tested**

- One radio: an Icom IC-7610 over USB, in FT8 on 80 m. It received, changed bands, called CQ and stopped when told to.
- The remote control messages, with a test script. No logging program has used them yet.

**What hasn't**

- A complete contact on the air, including logging it.
- Other radios, and most other modes on the air.
- Windows, Linux and Intel Macs. There are no versions for them.

## Install

Needs an Apple silicon Mac with macOS 26 or later.

1. Download the `.dmg` from [Releases](https://github.com/ww8l/wsjt-w/releases), open it, and drag WSJT-W to Applications.
2. Open WSJT-W. It isn't signed with an Apple certificate, so macOS will probably refuse the first time. Go to **System Settings > Privacy & Security**, scroll down and choose **Open Anyway**.
3. Allow the microphone when asked. That is how it hears the radio.

If it says "Unable to create shared memory segment", it needs the same shared memory setting as WSJT-X. Follow that part of the WSJT-X installation instructions for the Mac.

## Build and run

Apple silicon Macs with [Homebrew](https://brew.sh) only, for now. It needs cmake, ninja, gcc, qt@5, boost, fftw, hamlib, libusb and portaudio.

| | |
| --- | --- |
| Build | `tools/dev.sh build` |
| Test | `tools/dev.sh test` |
| Run with test settings and no radio | `tools/dev.sh run` |
| Make the installer | `tools/package.sh` |

## Licence

GPL-3.0, the same as WSJT-X. See `COPYING` and `AUTHORS`. WSJT-X is copyright 2001-2026 by Joe Taylor, K1JT, and the other authors listed there.

The rest of this page is WSJT-X's own README.

---

# Weak Signal Communication Software

## Programs
*WSJT-X*, *MAP65*, and *QMAP* are open-source, multi-platform programs designed for weak-signal digital communication by amateur radio. *WSJT-X* works with a standard SSB transceiver, while *MAP65* and *QMAP* use wideband SDR-style hardware. The programs are open source, free of charge, and licensed under the GNU General Public License.

*WSJT-X* implements communication protocols or "modes" called **FST4**, **FST4W**, **FT4**, **FT8**, **JT4**, **JT9**, **JT65**, **MSK144**, **Q65**, **WSPR**, and **Echo**. The first nine modes were designed for making reliable, confirmed QSOs in a wide variety of weak-signal propagation circumstances. These modes use timed Transmit/Receive sequences of specific lengths, synchronized with UTC. **WSPR** mode is for probing potential propagation paths with low-power transmissions, and **Echo** mode is for detecting and measuring reflections of your own signals from the Moon.

*MAP65* implements a wideband receiver for **JT65** and **Q65** signals, optimized for EME on the VHF/UHF bands. It can be used together with *Linrad* (by SM5BSZ) or with direct input from a soundcard, FUNcube Dongle, or similar hardware. The program decodes all **JT65** or **Q65** signals in a passband up to 90 kHz wide, producing a sorted band map of decoded callsigns. In a dual-polarization system, *MAP65* optimally matches the linear polarization angle of each signal, thereby eliminating problems with Faraday rotation and spatial polarization offsets. *MAP65* also handles T/R switching and generates suitable messages and audio waveforms for the selected mode.

*QMAP* is similar to *MAP65* in providing wideband reception of signals over a full EME sub-band. It works cooperatively with *WSJT-X*, supporting the **Q65** mode in both 30-second and 60-second submodes. The *QMAP* + *WSJT-X* combination provides full rig control and Doppler compensation for the EME (Earth-Moon-Earth) path.


## Mode Details
**JT4**, **JT9**, and **JT65** use nearly identical message structure, efficient compression of messages for minimal QSOs, and 60-second T/R sequences. **JT4** and **JT65** were designed for EME on the VHF, UHF, and microwave bands, while **JT9** is optimized for the MF and HF bands. **JT9** is about 2 dB more sensitive than **JT65** while using less than 10% of the bandwidth.

**FT4** and **FT8** use T/R cycles of only 7.5 and 15 s, respectively. They have become extremely popular for world-wide DXing on the HF bands. **MSK144** is designed for Meteor Scatter on the VHF bands. **Q65** offers submodes with T/R sequence lengths from 15 seconds to 5 minutes, and a wide range of tone spacings. Particular Q65 submodes are highly recommended for EME, ionospheric scatter, and other weak signal work on VHF, UHF, and microwave bands. These modes include message formats explicitly supporting nonstandard callsigns and some popular radio contests.

**FST4** and **FST4W** are designed particularly for the LF and MF bands. On these bands their fundamental sensitivities are better than other *WSJT-X* modes with the same sequence lengths, approaching the theoretical limits for their rates of information throughput. **FST4** is optimized for two-way QSOs, while **FST4W** is for quasi-beacon transmissions of **WSPR**-style messages. **FST4** and **FST4W** do not require the strict, independent time synchronization and phase locking of modes like EbNaut.