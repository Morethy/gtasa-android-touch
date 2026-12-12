# Agent notes

Last updated: 2026-12-12

## Goal

Make the touch port's SA-MP client behave like the official AG-SAMP client on
`185.112.33.99:7777` (`Agsa.Arsacia.ir`): no "unsupported version" warning,
account/stat loading, remote players/vehicles, and spawn/teleport after login.

## What the capture proved

- Capture: `/sdcard/Download/PCAPdroid/PCAPdroid_12_Dec_12_55_44.pcap`
  (94,110 bytes, 1145 packets). Parser: `/tmp/opencode/pcap_ag.py`;
  output: `/tmp/opencode/pcap_official2.out`.
- The official client's join RPC 25 is byte-identical to the port/probe:
  protocol 4057, name `axios`, token 0x7cf4c396, key
  `AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA934`, version `0.3.7-R2`.
  So the warning is not caused by the join version or key.
- Official client-check replies (C>S RPC 103):
  `04 80 30 00 00 00` and `04 80 10 00 00 00`.
- Server check to the probe/port was raw
  `14 67 e4 84 80 30 00 00 00 30 00 30 00`; the useful response is
  type `4` with address `0x3080` / `0x1080` and result `0`.
- The port's old reply echoed `48 00 03 ...` (the parse is bit-shifted), so it
  now writes type `4` and `(address << 12) | 0x80`.
- The probe with the corrected check still warns ~10 s after joining because it
  never retries spawn after login. The port now does retry; this is the main
  remaining thing to verify on-device.

## Spawn bug

`port.log` from the previous build: RPC 128 class response arrived, the port
sent RPC 129, and the server replied `allow=0` (login dialog had just opened).
The port set `spawn_requested=true` and never asked again after login, so the
server stayed in class selection while chat worked.

Fixes in `port/network/samp_session.cpp`:

- Ignore invalid RPC 128 class responses (bad skin/position).
- On RPC 129 `allow=0`, clear spawn/class state and schedule a retry.
- On a dialog response, clear spawn/class state and schedule a retry.
- Reply to RPC 103 with the official type/address form.

## Test state

- Probe builds live in `/tmp/opencode/probe/` (not committed):
  `dialogprobe_map`, `dialogprobe_type4_login`, `dialogprobe_align`.
- Latest probe run `map.out`: corrected RPC 103 reply; warning still at
  ~10 s because the probe has no post-login spawn retry.
- Port changes are not yet built/tested on device.

## Next

1. Build/install 1.1.15, join as `axios`, wait ~20 s.
2. Check `port.log` for `RPC 129 spawn response ... allow=1`, `RPC 52 Spawn
   notification sent`, and absence of the warning.
3. If the warning remains, compare the server's RPC 103 check type and the
   spawn state; capture again if needed.

## Useful commands

```sh
python3 /tmp/opencode/pcap_ag.py /sdcard/Download/PCAPdroid/PCAPdroid_12_Dec_12_55_44.pcap
rg -n 'RPC 103|RPC 128|RPC 129|WARNING|spawn' /sdcard/GTASA.z2p/port.log | tail -80
```
