# WSJT-W control messages, version 1

An addition to the WSJT-X UDP protocol, which is described in `Network/NetworkMessage.hpp`. Same framing, same schema, same port.
Logbook Magic is written against this file. Settled with Tim at step 3, on December 31, 2026.

**Built so far:** the three outgoing messages and GetCapabilities. Every other command is answered with "refused, `not-supported`" until its step is done. The Capabilities message lists what the running copy really supports, so read that and not this line.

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
| App version | `utf8` | WSJT-W's own, e.g. `0.1.0` |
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

Reason codes so far: `not-supported`, `number-reused`. From step 4: `bad-message` (fields missing or unreadable).

### ControlState (1002)

The real state, read back from the program. Sent at startup, on every change (checked five times a second), with each heartbeat, and after GetCapabilities.

| Field | Type | |
| --- | --- | --- |
| Id | `utf8` | |
| Accepting commands | `bool` | |
| Radio online | `bool` | also true for rig "None" when it is running |
| Monitoring | `bool` | |
| Dial frequency | `quint64` | the last one the radio reported, 0 if none yet |
| Band | `utf8` | of that frequency, e.g. `20m`. Empty if outside the bands |
| Mode | `utf8` | |
| Submode | `utf8` | empty if none |
| Transmit first | `bool` | the even slot in FT8 |
| CQ running | `bool` | Tx is enabled and message 6 is selected |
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
| `halt-command` | a stock HaltTx message |
| `watchdog` | WSJT-X's own Tx watchdog |
| `radio-error` | the connection to the radio failed |
| `high-swr` | WSJT-X's own SWR check |
| `program` | WSJT-X ended it itself, for example at the end of a contact or on a band change |
| `time-limit` | *step 5* |
| `lost-contact` | *step 5*: no KeepAlive |
| `change` | *step 4*: a frequency, band or mode command |

## In: Logbook Magic to WSJT-W

All carry Id, then request number `quint32`, then:

| Message | Type | Fields | Notes |
| --- | --- | --- | --- |
| GetCapabilities | 1100 | | Answered with Capabilities and ControlState, then the Result |
| SetFrequency | 1101 | dial frequency `quint64` | Done only when the radio reports the new frequency |
| SetBand | 1102 | band, e.g. `20m` | Goes to WSJT-X's working frequency for the current mode |
| SetMode | 1103 | mode, submode | Same path as stock Configure, but with a result |
| SetSlot | 1104 | transmit first `bool` | First is the even slot in FT8 |
| SetCQMessage | 1105 | text | Refused if it is not a valid CQ message |
| StartCQ | 1106 | time limit in seconds `quint32` | Refused if the radio is offline or the message isn't a CQ |
| SetTxEnabled | 1107 | on `bool`, time limit in seconds `quint32` | |
| SelectTxMessage | 1108 | 1 to 6 `quint8` | |
| SetOffsets | 1109 | Rx offset, Tx offset | The maximum `quint32` value means no change |
| KeepAlive | 1110 | | "I'm still here" |

Use the stock messages for the rest: Reply (4), HaltTx (8), FreeText (9), SwitchConfiguration (14), and Configure (15) for a DX call and grid.

## Transmit permission

*Built at step 5.*

- StartCQ and SetTxEnabled start a countdown. Transmit halts at its time limit, whatever happens.
- A time limit above **10 minutes** is refused. A limit of 0 is refused.
- A new StartCQ or SetTxEnabled restarts the countdown without stopping transmit, so a contact isn't cut off. **KeepAlive never extends it.**
- Transmit also halts if no KeepAlive arrives for **30 seconds**, so a crash or a lost network stops it. Send one every 5 to 10 seconds.
- Stock HaltTx always works and ends permission at once. So does the Halt Tx button.
- **Stock messages that start transmitting** (Reply, and FreeText with send) get a 10-minute limit, whoever sends them. Programs like GridTracker don't send KeepAlive, so for them that limit is the only one. If the sender (same address and port) has sent a KeepAlive in the last 30 seconds, the KeepAlive rule applies too.
- This is separate from WSJT-X's own Tx watchdog, which the operator can turn off and which some stock messages reset.

## Changing frequency, band or mode

*Built at step 4.*

1. If transmitting or Tx is enabled, halt first and wait until transmit has stopped.
2. Make the change.
3. Wait for the radio to report it. With no confirmation in **5 seconds**, the result is "timed out".
4. Leave transmit off, whatever the result.
