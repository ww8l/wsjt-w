# WSJT-W control messages (draft 1)

An addition to the WSJT-X UDP protocol, which is described in `Network/NetworkMessage.hpp`. Same framing, same schema, same port.
This is a proposal. Settle it in step 3, before the code depends on it. Logbook Magic will be written against this file.

## Rules

- Stock messages are unchanged. WSJT-X's own rule is that unknown message types are ignored, so other programs aren't disturbed.
- New message types start at **1000**. Upstream numbers its types in order (the last in 3.0.2 is 16), so 17 would clash with a later WSJT-X. The stock reader treats anything above its last type as unknown, so our reader has to accept this range.
- Strings are `utf8`, frequencies are `quint64` Hz, audio offsets are `quint32` Hz.
- New fields go at the end of a message. Extra trailing data is ignored.
- Every command carries a request number, and gets exactly one result message. Repeating a request number repeats the result and does not repeat the action.
- A command that is refused changes nothing.

## Out: WSJT-W to Logbook Magic

| Message | Type | Fields after Id | Sent |
| --- | --- | --- | --- |
| Capabilities | 1000 | protocol version `quint32`, app name, app version, list of supported commands | At startup, and when asked |
| Result | 1001 | request number `quint32`, outcome `quint8` (0 done, 1 refused, 2 failed, 3 timed out), reason | Once per command |
| ControlState | 1002 | dial frequency the radio reported, radio online `bool`, band, mode, transmit first `bool`, CQ running `bool`, Tx enabled `bool`, transmitting `bool`, selected Tx message `quint8`, Rx offset, Tx offset, seconds of transmit permission left `quint32`, why transmit last stopped | On every change, and with each heartbeat |

## In: Logbook Magic to WSJT-W

All carry Id, then request number `quint32`, then:

| Message | Type | Fields | Notes |
| --- | --- | --- | --- |
| GetCapabilities | 1100 | | |
| SetFrequency | 1101 | dial frequency `quint64` | Done only when the radio reports the new frequency |
| SetBand | 1102 | band, e.g. `20m` | Goes to WSJT-X's working frequency for the current mode |
| SetMode | 1103 | mode, submode | Same path as stock Configure, but with a result |
| SetSlot | 1104 | transmit first `bool` | First is the even slot in FT8 |
| SetCQMessage | 1105 | text | Refused if it is not a valid CQ message |
| StartCQ | 1106 | time limit in seconds `quint32` | Refused if the radio is offline or the message isn't a CQ |
| SetTxEnabled | 1107 | on `bool`, time limit in seconds `quint32` | |
| SelectTxMessage | 1108 | 1 to 6 `quint8` | |
| SetOffsets | 1109 | Rx offset, Tx offset | The maximum `quint32` value means no change |
| KeepAlive | 1110 | | Renews transmit permission |

Use the stock messages for the rest: Reply (4), HaltTx (8), FreeText (9), SwitchConfiguration (14), and Configure (15) for a DX call and grid.

## Transmit permission

- StartCQ and SetTxEnabled start a countdown. Transmit halts at its time limit, whatever happens.
- It also halts if no KeepAlive arrives for **30 seconds** *(starting value)*, so a crash or a lost network stops it.
- A time limit above **10 minutes** *(starting value)* is refused. A limit of 0 is refused.
- Stock HaltTx always works and ends permission at once. So does the Halt Tx button.
- A stock Reply, or FreeText with send, can also start transmitting. Decide in step 3 how these get a time limit without changing what other programs see.
- This is separate from WSJT-X's own Tx watchdog, which the operator can turn off and which some stock messages reset.

## Changing frequency, band or mode

1. If transmitting or Tx is enabled, halt first and wait until transmit has stopped.
2. Make the change.
3. Wait for the radio to report it. With no confirmation in **5 seconds** *(starting value)*, the result is "timed out".
4. Leave transmit off, whatever the result.
