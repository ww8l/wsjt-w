# WSJT-W control messages, version 1

An addition to the WSJT-X UDP protocol, which is described in `Network/NetworkMessage.hpp`. Same framing, same schema, same port.
Logbook Magic is written against this file. Settled with Tim at step 3, on December 31, 2026.

**Built so far:** everything here. Any other command from 1100 to 1199 is answered with "refused, `not-supported`". The Capabilities message lists what the running copy really supports, so read that and not this line.

## Rules

- Stock messages are unchanged. WSJT-X's own rule is that unknown message types are ignored, so other programs aren't disturbed. Checked with stock WSJT-X 3.0.2.
- Added types start at **1000**. Upstream numbers its types in order (the last in 3.0.2 is 16), so 17 would clash with a later WSJT-X. 1000 to 1099 go out, 1100 to 1199 come in.
- Commands work only when "Accept UDP requests" is on. With it off they are ignored, without a result, like stock requests. Capabilities and ControlState say whether it is on.
- **The Id in a command must match** the WSJT-W copy it is meant for, exactly. Otherwise it is ignored. (Stock messages don't check this.)
- Strings are `utf8`: a `quint32` byte count, then the bytes. `bool` is one byte. Numbers are big-endian. Frequencies are `quint64` Hz, audio offsets are `quint32` Hz.
- New fields go at the end of a message. Ignore extra trailing data. New fields and new commands don't change the protocol version. A change in meaning does.
- A command that is refused changes nothing.

### Request numbers

- Every command carries a request number, chosen by the sender, and gets exactly one Result.
- Sending the same message again within **60 seconds** repeats the Result and does not repeat the action. So if no Result arrives, send the same bytes again.
- Using a number again within that time for a *different* message is refused (`number-reused`).
- Numbers are kept apart by sender address and port. Start from a random number each time the program starts, and count up.

## Out: WSJT-W to Logbook Magic

Sent to the configured UDP server, like the stock messages.

### Capabilities (1000)

Sent at startup, with each heartbeat (15 seconds), when "Accept UDP requests" changes, and when asked.

| Field | Type | |
| --- | --- | --- |
| Id | `utf8` | |
| Protocol version | `quint32` | 1 |
| App name | `utf8` | `WSJT-W` |
| App version | `utf8` | WSJT-W's own, e.g. `27.1.1` |
| Accepting commands | `bool` | "Accept UDP requests" is on |
| Longest time limit | `quint32` | seconds, 600 |
| KeepAlive timeout | `quint32` | seconds, 30 |
| Command count | `quint32` | |
| Commands | `quint32` each | the types this copy supports |

### Result (1001)

Sent once per command, and again if the command is repeated.

| Field | Type | |
| --- | --- | --- |
| Id | `utf8` | |
| Request number | `quint32` | from the command |
| Command | `quint32` | the command's type |
| Outcome | `quint8` | 0 done, 1 refused, 2 failed, 3 timed out |
| Reason code | `utf8` | empty when done. For programs |
| Reason | `utf8` | empty when done. For people, and the wording may change |

A Result normally comes at once. For SetFrequency, SetBand and SetMode it comes when the radio confirms, usually within 1 to 5 seconds and at most about 10 (5 to stop transmit, 5 for the radio). A repeat sent meanwhile gets no extra answer.

| Reason code | Outcome | |
| --- | --- | --- |
| `not-supported` | refused | not in this version |
| `bad-message` | refused | fields missing or unreadable |
| `number-reused` | refused | see above |
| `busy` | refused | a frequency, band or mode change is still under way. Wait for its Result, then send again with a new number |
| `bad-value` | refused | no such mode or submode, or not a CQ message this station can send |
| `out-of-range` | refused | frequency, offset, time limit or message number |
| `no-frequency` | refused | no working frequency for that band in this mode |
| `not-available` | refused | not with the current mode or settings |
| `radio-offline` | refused | |
| `not-accepting` | refused | permission was turned off before the change was made |
| `still-transmitting` | failed | transmit didn't stop, so nothing was changed |
| `radio-error` | failed | the connection to the radio was lost |
| `not-accepted` | failed | WSJT-X ended up in another mode or submode, for example Q65 F with a short T/R period. ControlState has the real one |
| `no-confirmation` | timed out | the radio didn't report the new frequency |

### ControlState (1002)

The real state, read back from the program. Sent at startup, on every change (checked five times a second, and the countdown going down is not a change), with each heartbeat, and after GetCapabilities.

| Field | Type | |
| --- | --- | --- |
| Id | `utf8` | |
| Accepting commands | `bool` | |
| Radio online | `bool` | also true for rig "None" when it is running |
| Monitoring | `bool` | |
| Dial frequency | `quint64` | the last one the radio itself reported, 0 if none yet. A frequency that was only asked for never appears here, so a change shows after a second or two |
| Band | `utf8` | of that frequency, e.g. `20m`. Empty if outside the bands |
| Mode | `utf8` | |
| Submode | `utf8` | empty if none |
| Transmit first | `bool` | the even slot in FT8 |
| CQ running | `bool` | Tx is enabled and message 6 is selected. Always false in WSPR and FST4W |
| Tx enabled | `bool` | |
| Transmitting | `bool` | |
| Selected Tx message | `quint8` | 1 to 6 |
| CQ message | `utf8` | the text of message 6 |
| Rx offset | `quint32` | |
| Tx offset | `quint32` | |
| Transmit permission left | `quint32` | seconds. 0 when there is none, which includes transmitting started by the operator |
| Why transmit last stopped | `utf8` | see below |

Transmit has stopped when Tx is not enabled and nothing is being sent. The reason is one of:

| Code | |
| --- | --- |
| *(empty)* | it hasn't run since startup |
| `operator` | Halt Tx, Enable Tx or Esc, at the WSJT-W window |
| `halt-command` | a stock HaltTx message, or SetTxEnabled off |
| `watchdog` | WSJT-X's own Tx watchdog |
| `radio-error` | the connection to the radio failed |
| `high-swr` | WSJT-X's own SWR check |
| `program` | WSJT-X ended it itself, for example at the end of a contact or on a band change |
| `time-limit` | the time limit was reached |
| `lost-contact` | no KeepAlive for 30 seconds |
| `permission-off` | "Accept UDP requests" was turned off during a remotely started transmission |
| `change` | a frequency, band or mode command |

## In: Logbook Magic to WSJT-W

All carry Id, then request number `quint32`, then:

| Message | Type | Fields | Notes |
| --- | --- | --- | --- |
| GetCapabilities | 1100 | | Answered with Capabilities and ControlState, then the Result |
| SetFrequency | 1101 | dial frequency `quint64` | 100 kHz to 300 GHz. Done only when the radio reports the new frequency |
| SetBand | 1102 | band, e.g. `20m` | Goes to WSJT-X's working frequency for the current mode |
| SetMode | 1103 | mode, submode | FT8, FT4, FST4, FST4W, JT4, JT9, JT65, Q65, MSK144 or WSPR. Not Echo or FreqCal. An empty submode leaves it alone. Often moves the frequency to that mode's own on the same band |
| SetSlot | 1104 | transmit first `bool` | First of each pair of periods: in FT8 those starting at 0 and 30 seconds. Doesn't halt transmit |
| SetCQMessage | 1105 | text | `CQ`, then up to 4 letters or exactly 3 digits if wanted, then this station's own callsign, then a 4 character grid if wanted. Also refused if it would be cut short on the air. Starts nothing. WSJT-X rebuilds the message after each contact: it keeps the `CQ POTA` part and adds its own callsign and grid |
| StartCQ | 1106 | time limit in seconds `quint32` | Selects message 6 and enables Tx. A message being sent is finished first. Refused if the radio is offline, Tune is on or message 6 isn't a CQ, and in WSPR, FST4W and Fox mode |
| SetTxEnabled | 1107 | on `bool`, time limit in seconds `quint32` | Off needs no time limit, is never refused, and lets the message being sent finish. To stop at once, use HaltTx |
| SelectTxMessage | 1108 | 1 to 6 `quint8` | For the next period. Refused if that message is empty. Starts nothing |
| SetOffsets | 1109 | Rx offset, Tx offset | The maximum `quint32` value means no change. If either is refused, neither changes. Doesn't halt transmit |
| KeepAlive | 1110 | | "I'm still here". Each one needs a new request number: a repeat doesn't count |

Use the stock messages for the rest: Reply (4), HaltTx (8), FreeText (9), SwitchConfiguration (14), and Configure (15) for a DX call and grid.

## Transmit permission

- StartCQ and SetTxEnabled start a countdown. Transmit halts at its time limit, whatever happens.
- A time limit above **10 minutes** is refused. A limit of 0 is refused.
- A new StartCQ or SetTxEnabled restarts the countdown without stopping transmit, so a contact isn't cut off. **KeepAlive never extends it.**
- Transmit also halts if no KeepAlive arrives for **30 seconds**, so a crash or a lost network stops it. Send one every 5 to 10 seconds, from the same address and port as the command. The 30 seconds start at the command.
- Stock HaltTx always works and ends permission at once. So does the Halt Tx button. Turning off "Accept UDP requests" stops a remotely started transmission too, because nobody could halt it remotely any more.
- **Once stopped, it stays stopped** until a new command or the operator starts it. WSJT-X's own "Wait and Reply" feature, which is on by default, would otherwise start again when a station calls. This holds after a time limit, lost contact, a halt, and every frequency, band or mode change.
- If WSJT-X stops by itself, for example at the end of a contact, the countdown goes on. It may then start again by itself to answer a repeat, but only within that time.
- If the operator starts transmit at the window, it is theirs, and these limits no longer apply.
- No command or stock Reply can start transmit while a frequency, band or mode change is under way.
- Time the computer spends asleep counts.
- **Stock messages that start transmitting** (Reply, and FreeText with send) get a 10-minute limit, whoever sends them. Programs like GridTracker don't send KeepAlive, so for them that limit is the only one. It replaces any time limit already running. If the sender (same address and port) has sent a KeepAlive in the last 30 seconds, the KeepAlive rule applies too.
- This is separate from WSJT-X's own Tx watchdog, which the operator can turn off and which some stock messages reset.

## Changing frequency, band or mode

1. Check the values. A refusal stops here and changes nothing.
2. Halt, as the Halt Tx button does, and wait until transmit has stopped and the radio is unkeyed.
3. Make the change, the same way the window's own controls do. Like them, this turns Monitor on.
4. Wait for the radio to report it. With no confirmation in **5 seconds**, the result is "timed out".
5. Leave transmit off, whatever the result.

"Report" means a frequency read back from the radio at least a second after the change. WSJT-X first repeats what it asked for, and Hamlib can do so for half a second, so neither counts. Some radios round to 10 or 100 Hz: a frequency less than 100 Hz away counts if the radio moved, and ControlState has the exact one. A radio that can't report its frequency always times out.

If the radio reports that it hasn't moved, the frequency is sent again after 1.5 and 3 seconds, because WSJT-X's TCI code drops one that comes within about 2 seconds of the last. It isn't sent again if transmit has been enabled, permission turned off, or the radio tuned by hand since.
