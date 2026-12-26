# Nordlux Harlow RGB Smart: Bluetooth Mesh protocol

How the Nordlux Harlow RGB Smart ceiling light (product 2110806101) is controlled over
Bluetooth SIG Mesh, as found while bringing it into Home Assistant through an ESP32 running
BleMesh2MQTT.

Each entry says how it was established:

- **Verified**: sent from the ESP32 and the result was seen on the light.
- **From the app**: read in the decompiled Nordlux Smart Light Android app (v2.6.2,
  package `com.nx.smbt5.a.android`), not tested on the light.
- **From sbarasco**: described by the [sbarasco/nordlux-harlow](https://github.com/sbarasco/nordlux-harlow)
  project (reverse-engineered from the same app), not re-tested here.

## The short version

The light speaks standard Bluetooth Mesh on the wire, but its firmware ignores the standard
meaning of nearly every message. Nordlux reuses **Light CTL Set Unacknowledged** as a command
channel: the "temperature" field selects the command and the "lightness" field carries its
argument. Colour goes through a **vendor message** (company `0x1111`). State is read back
with a plain **Light CTL Get**.

| What | Message | Payload after the opcode |
|---|---|---|
| Off | CTL Set Unack `82 5F` | lightness `0`, temperature `15000`, transition `0x00`, delay `0x01` |
| On | CTL Set Unack `82 5F` | lightness `0`, temperature `10000`, transition `0x00`, delay `0x01` |
| Brightness | CTL Set Unack `82 5F` | lightness `1..100` (%), temperature `901`, transition `0x04`, delay `0x01` |
| White temperature | CTL Set Unack `82 5F` | lightness `101` or `1..100`, temperature `800..900`, transition `0x04`, delay `0x01` |
| Colour | vendor `D2 11 11` | `R G B 00 00 04 00 brightness(0..100)` |
| Read state | CTL Get `82 5D` → CTL Status `82 60` | lightness = % (0 when off), temperature = 800..900 (white) or 901 (colour) |

All values are little-endian and unscaled. The standard ranges (lightness 0..65535,
temperature in kelvin) are ignored.

## Device

| | |
|---|---|
| Product | Nordlux Harlow RGB Smart, 2110806101 |
| SoC | Silicon Labs EFR32BG21 (from sbarasco) |
| Device UUID | `6e783030343962673231e06f93570f54`; it starts with ASCII `nx00`, which is how the bridge recognises a Nordlux light |
| Composition Data, page 0 | CID `0x02FF` (Silicon Labs), PID `0xF0B0`, VID `0x0003`, features Relay + Proxy + Friend |
| Elements | 2 (here: unicast `0x0005` and `0x0006`) |

Raw Composition Data page 0 (verified):

```
ff02b0f003002000070000000b0100000200001000130113021006100710041003130413111133330000020002100613
```

Models:

| Element | SIG models | Vendor models |
|---|---|---|
| 0 | `0x0000` Config Server, `0x0002` Health Server, `0x1000` Generic OnOff Server, `0x1300` Light Lightness Server, `0x1301` Lightness Setup Server, `0x1002` Generic Level Server, `0x1006` Generic Power OnOff Server, `0x1007` Power OnOff Setup Server, `0x1004` Default Transition Time Server, `0x1303` Light CTL Server, `0x1304` CTL Setup Server | `0x1111:0x3333` |
| 1 | `0x1002` Generic Level Server, `0x1306` Light CTL Temperature Server | |

There is **no Light HSL Server** (`0x1307`). Colour therefore cannot be sent through
standard HSL.

## Configuration after provisioning

These are the steps the bridge performed. Results are from the Config Status replies.

| Step | Result |
|---|---|
| AppKey Add (index 0) | status `0x00` (verified) |
| Model App Bind, element 0: `0x1000`, `0x1002`, `0x1300`, `0x1303`, `0x1006`, `0x1007` | OK (verified) |
| Model App Bind, element 1: `0x1306` | OK (verified) |
| Model App Bind, vendor `0x1111:0x3333` | no reply (timeout); vendor messages work anyway |
| Model Subscription Add `0xC000` for `0x1303` and `0x1000` | OK; On/Off sent to `0xC000` worked (verified) |

The light reads Composition Data and AppKey traffic reliably only when the ESP32 is close
to it. From further away, provisioning can succeed while Composition Data is lost. The
bridge then never adds the AppKey, and every command is silently dropped.

## Control: Light CTL Set Unacknowledged `0x825F`

Payload (9 bytes):

```
lightness u16 | temperature u16 | delta_uv u16 (0) | TID | transition | delay
```

| Effect | lightness | temperature | transition | delay | Status |
|---|---|---|---|---|---|
| Off | 0 | 15000 | `0x00` | `0x01` | verified |
| On (last brightness and mode) | 0 | 10000 | `0x00` | `0x01` | verified |
| Brightness | 1..100 (percent) | 901 = keep temperature | `0x04` | `0x01` | verified (10 %, 20 %, 100 %) |
| White temperature | 101 = keep brightness, or 1..100 | 800 (warm) .. 900 (cold) | `0x04` | `0x01` | verified: 800 warm yellowish, 850 neutral, 900 cold white |
| From colour back to white | any brightness | 800..900 | `0x04` | `0x01` | verified: a temperature alone switches the light from colour to white |

- `101` (lightness) and `901` (temperature) are the app's "unchanged" sentinels.
- The temperature is **not** in kelvin. According to sbarasco it saturates at full cold above 900.
- `transition` `0x04` is 400 ms, which is what the app sends.
- The TID must change between commands. The bridge sends every command 3 times, 120 ms
  apart, with the same TID. The message is unacknowledged and the radio link is lossy; the
  same TID makes the light treat the repeats as one transaction.

## Control: colour, vendor message `0xD2`

```
D2 11 11 | R | G | B | uv_lo | uv_hi | time | room | brightness
```

- Opcode: 3-byte vendor opcode `0xD2` (`0xC0 | 0x12`), company `0x1111` (bytes `11 11`).
- `R G B`: 0..255. `uv` = 0, `time` = 4, `room` = 0, as the app sends them. `brightness` is 0..100.
- Black (0,0,0) switches the light off (from sbarasco). The bridge never sends it: it always
  sends the colour at full value and carries the brightness in its own byte.
- It is sent from a vendor client model on the sender. The bridge registers
  `0x1111:0x3334` on its element 0 and binds AppKey 0 to it locally.
- Verified: red (255,0,0), blue (0,0,255), purple (255,0,255).
  - Green (0,255,0) was not visually confirmed.
  - Home Assistant's "blue" (4,51,255) looked green on the light. Whether the green channel is
    simply much stronger or the channels are in another order is **open**.
- No reply. There is no known way to read the colour back.

## Reading state

| Message | Reply | Meaning | Status |
|---|---|---|---|
| Light CTL Get `82 5D` | CTL Status `82 60` | present lightness = brightness %, **0 when off**; present temperature = 800..900 in white mode, **901 in colour mode** | verified, answers reliably |
| Generic OnOff Get `82 01` | `82 04` | 0 / 1 | verified, but answered far less reliably than CTL Get |
| Light Lightness Get `82 4B` | `82 4E` | raw percent (e.g. 10) | verified |
| (none known) | | RGB colour | not readable |

The bridge polls with CTL Get only. It derives on/off, brightness and white/colour mode from
the reply. While it doesn't know the light's colour (after a bridge restart, or a colour set
from the app), it changes brightness with temperature `901` so as not to overwrite the colour.
That `901` keeps a **colour**, and not only a white temperature, is **not verified** on a real
light.

## What the light ignores (tested)

| Message | Result |
|---|---|
| Generic OnOff Set `82 02` / Set Unack `82 03` | ignored (the acked one is acknowledged) |
| Light CTL Set `82 5E` with standard values (lightness 0..65535, kelvin) | ignored |
| Light CTL Set Unack with lightness `0x8000` and 2700 / 4000 / 6500 K | ignored |
| Light HSL Set `82 76` / Set Unack `82 77` (unicast and group `0xC000`) | ignored (no HSL server) |
| CTL Set Unack, temperature codes 1000..65000, lightness 50 | no visible change. Codes above 15000 and 902..999 were partly sent while the light was off, so that range is not conclusive |
| Generic OnPowerUp Get `82 11` | answers `0` (Off), yet the light always turns on when power returns |
| Generic OnPowerUp Set `82 13` (value 0) | no reply, no change in behaviour |
| Vendor `C4 11 11 06 01 01` ("re-power to old status"; the app shows it for plugs only) | no change in power-up behaviour |
| Vendor `D4 11 11 05 00 00 00 01` (app's `setRgbMemory`, never called by the app) | no change in power-up behaviour |

## Power-up behaviour

After a power cut the light **always turns on**, with its last brightness and mode.

- None of the messages above changes this.
- The bridge doesn't work around it: Home Assistant sees the light turn on at the next poll
  (~15 s).

## Other vendor messages in the app (not tested)

Silicon Labs lights, company `0x1111`, model `0x3333`:

| Opcode | Payload | App function |
|---|---|---|
| `D4` | `03, room, uv_lo, uv_hi, on/off` | candle effect |
| `D4` | `04, room, uv_lo, uv_hi, code` | colour circulation |
| `D4` | `06, room, uv_lo, uv_hi, on/off, time` | breathing effect |
| `D4` | `05, room, uv_lo, uv_hi, on/off` | "RGB memory" (tested, no effect on power-up) |
| `C4` | `07 01 01` | request power and status (plugs) |
| `C4` | `07 01 02` | request energy (plugs) |
| `C4` | `05 01 x` | plug on/off |
| `C4` | `06 01 x` | re-power to old status (plugs; tested, no effect here) |
| `C3` / `C4` / `C5` | 8 bytes | "DoubleRing" lights (two rings); sbarasco: no visible effect on the Harlow |

`room` and `uv` are 0 in everything the app sends to a single light.

## In the bridge

`main/ble_mesh/nordlux.cpp` (Standalone edition only) presents the light as a regular CTL + HSL
light, so Home Assistant, the dashboard and the web API need nothing specific. It only replaces
how commands are sent and how state is read:

- White temperature 2700..6500 K is mapped linearly onto 800..900; hue/saturation become RGB.
- A new command replaces one that is still waiting. The state is read back 2.5 s after a command
  and polled every 15 s.

## Radio

- The link is weak and lossy. Keep the ESP32 close to the light; a few metres with a clear
  path worked, further away and Composition Data was lost.
- On one ESP32, the light's replies stopped arriving about 45 s after boot until the Bluetooth
  controller was set to filter duplicate advertisements by device address *and* advertising data
  (`CONFIG_BTDM_SCAN_DUPL_TYPE_DATA_DEVICE=y`). The cause isn't confirmed.

## Factory reset (from sbarasco, not tried here)

Five quick off/on cycles with the wall switch, ending on. The light then has to be
provisioned again from the web UI.
