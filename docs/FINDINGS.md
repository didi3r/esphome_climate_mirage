# Mirage IR protocol — findings, captures and test results

This document records how the component's byte map was derived, the raw frames it was derived from, what was
verified on real hardware, and what is still unknown. Read it before changing `components/mirage/mirage.cpp` or
before concluding that a command is being "misread".

## TL;DR for agents

- Every byte/bit used by the component came from capturing the real remote (§3). Nothing was taken from other
  Mirage/IRremoteESP8266 tables. Don't "correct" values to match another library without a new capture.
- The remote always sends its **whole state**. The component does the same. Consequently the remote and HA
  overwrite each other's settings, and the remote's LCD never reflects HA changes (§7). Most "misreads" are this.
- Decoding is verified (§6). Before changing code, capture the frame that was actually transmitted/received
  (§9) and compare with §2.
- Unmodelled remote features (FUNCTION menu: sleep, clean, mute, health, I-feel, heater) are dropped by the next
  HA command (§8).
- Only the Office AC was exercised end to end. Three more units run the same build untested (§10).

- Hardware: Mirage split units (Mexico), remote with keys ON/OFF, MODE, SWING, `<` `>`, SPEED, TURBO, FUNCTION,
  ECO, TIMER, AHORRO, DISPLAY. No dedicated temp +/- keys: `<` / `>` change temperature.
- IR node: ESP8266 (esp01_1m), transmitter GPIO4 (50 % duty), receiver GPIO14 inverted with pull-up,
  `tolerance: 55%`, `filter: 10us`, `idle: 25ms`.
- ESPHome 2026.11.2. Mapping work done on 2026-12-06 on the "Office AC" unit.

## 1. How the map was obtained

1. The receiver was left on `dump: all`, so every frame the remote sends shows in the device log as
   `[remote.mirage] Received Mirage: 56:74:00:...` (14 data bytes; the checksum is checked and stripped by
   ESPHome's `MirageProtocol`).
2. Logs were read for 30 s windows while one key at a time was pressed on the remote, with the expected
   remote display state written down for each press.
3. Because the remote always transmits its **entire state** on every key press, consecutive frames differ
   only in the bits that key changed. Each bit below comes from such a diff.

## 2. Frame layout

14 data bytes, LSB first on the wire. The protocol layer (`esphome/components/remote_base/mirage_protocol.cpp`)
appends a 15th checksum byte = sum of all nibbles. Bytes not listed were always `00` in every capture.

| Byte | Bits | Meaning | Evidence |
|---|---|---|---|
| 0 | `0x56` | header, constant | every frame |
| 1 | all | target temp = `0x5C + °C`, 16–32 | 16 °C = `6C`, 24 °C = `74`, 25 °C = `75`, 26 °C = `76` |
| 3 | `0x01` | unknown — only seen inside the FUNCTION menu | §3.8 |
| 4 | `0xF0` | mode: Heat `1x`, Cool `2x`, Dry `3x`, Auto `4x`, Fan `5x` | §3.3 |
| 4 | `0x04` | timer active | §3.9 |
| 4 | `0x03` | fan base speed (see fan table) | §3.4 |
| 5 | `0xC0` | power **off** (rest of frame keeps the last running state) | §3.2 |
| 5 | `0x02` | swing (vertical, on/off only) | §3.5 |
| 5 | `0x04` | display light **toggle** (one-shot, not a state) | §3.7 |
| 5 | `0x01` | part of ECO | §3.6 |
| 6 | `0x40` | always set by the remote in Heat mode (meaning unknown) | §3.3 |
| 6 | `0x02` | part of ECO | §3.6 |
| 6 | `0x08` | probably Sleep (FUNCTION → moon) | §3.8 |
| 7 | various | unknown — only seen inside the FUNCTION menu (`40`, `29`, `69`) | §3.8 |
| 8 | `0x80` | TURBO | §3.6 |
| 10 | `0x80` | fan half step (speeds 2 and 4) | §3.4 |
| 10 | `0x60` | AHORRO level: `20` = ECO I, `40` = ECO II | §3.6 |
| 10 | `0x1F` | timer hours (1–24) | §3.9 |
| 11 | `0x40` | part of ECO | §3.6 |

### Fan speed table

| Remote | byte 4 `& 0x03` | byte 10 `& 0x80` | HA fan mode |
|---|---|---|---|
| Auto | 0 | 0 | `auto` |
| 1 bar (lowest) | 2 | 0 | `Speed 1` |
| 2 | 2 | 1 | `Speed 2` |
| 3 | 3 | 0 | `Speed 3` |
| 4 | 3 | 1 | `Speed 4` |
| 5 (highest) | 1 | 0 | `Speed 5` |

Note the base values are **not** in order: 1 = high, 2 = low, 3 = medium.

## 3. Raw captures

All frames are the 14 bytes as logged by `Received Mirage:`. Columns that never changed are omitted where noted.

### 3.1 Temperature (Cool, fan Auto, swing off)

```
ON (cool 24)    56:74:00:00:20:00:00:00:00:00:00:00:00:00
>  25           56:75:00:00:20:00:...
<  24           56:74:00:00:20:00:...
<  23..16       56:73 .. 56:6C   (one step per press, rest unchanged)
<  below 16     nothing transmitted (remote minimum is 16)
```

Max (32) was not captured; the formula is assumed to hold.

### 3.2 Power

```
ON/OFF -> off   56:6C:00:00:20:C0:00:00:00:00:00:00:00:00
ON/OFF -> on    56:6C:00:00:20:00:00:00:00:00:00:00:00:00
```

There is no separate "power on" command: an on-frame is just a normal state frame with byte 5 not `C0`.

### 3.3 Mode (MODE pressed repeatedly, starting in Cool 16)

```
Dry     56:74:00:00:30:00:00:...
Fan     56:74:00:00:52:00:00:...      fan-only forces fan base 2 (speed 1)
Heat    56:74:00:00:10:00:40:...      byte 6 = 0x40 only in Heat
Auto    56:74:00:00:40:00:00:...
Cool    56:6C:00:00:20:00:00:...      remote keeps a separate setpoint for Cool (16 here)
```

Dry, Fan, Heat and Auto all reported 24 °C in this run.

### 3.4 Fan (SPEED pressed 6×, in Cool)

```
1   56:6C:00:00:22:00:00:00:00:00:00:...
2   56:6C:00:00:22:00:00:00:00:00:80:...
3   56:6C:00:00:23:00:00:00:00:00:00:...
4   56:6C:00:00:23:00:00:00:00:00:80:...
5   56:6C:00:00:21:00:00:00:00:00:00:...
A   56:6C:00:00:20:00:00:00:00:00:00:...
```

User confirmed the remote displays 5 speeds + Auto in this order.

### 3.5 Swing (SWING pressed 6×)

```
on   56:6C:00:00:20:02:00:...
off  56:6C:00:00:20:00:00:...
(repeated 3 times)
```

Louvers only start/stop; there is no fixed-position step and no horizontal swing.

### 3.6 TURBO, ECO, AHORRO

```
TURBO on    56:6C:00:00:20:00:00:00:80:00:00:00:00:00
TURBO off   56:6C:00:00:20:00:00:00:00:00:00:00:00:00
ECO on      56:76:00:00:22:01:02:00:00:00:00:40:00:00   -> 26 °C, fan speed 1, b5|01, b6|02, b11|40
ECO off     56:6C:00:00:20:00:00:00:00:00:00:00:00:00   -> previous temp/fan restored by the remote
AHORRO      byte 10 cycles 00 -> 20 -> 40 -> 00  (remote shows "ECO" with 1 / 2 bars)
```

### 3.7 DISPLAY

```
press 1   56:6C:00:00:20:04:00:00:00:00:40:00:00:00
press 2   56:6C:00:00:20:04:00:00:00:00:40:00:00:00   (identical)
```

The AC display went off then on, so `0x04` is a toggle command, not a state. It must never be set in normal
frames or the display flips every time a command is sent.

### 3.8 FUNCTION menu (incomplete, intentionally skipped)

The menu holds 6 items: moon (sleep), broom (self-clean), speaker crossed (mute), leaf (health), person +
thermometer (I-feel), heater + lines. The user never uses them, so they were not mapped. One attempt produced a
burst of 12 frames ~0.3 s apart that set and then cleared bits progressively:

```
b6=08 ; b6=08 b7=40 ; b3=01 b6=08 ; b3=01 b6=0A ; b3=01 b6=0A b7=29 ; b3=01 b5=01 b6=0A b7=29 ;
b3=01 b5=01 b6=02 b7=29 ; ... b7=69 ; b3=00 ... ; b6=00 ; b7=00 ; all cleared
later, clean:  b6=08  (most likely Sleep on)
```

Not understood. The component ignores bytes 3 and 7 and the sleep bit.

### 3.9 TIMER

```
1 h      56:6C:00:00:26:00:00:00:00:00:C1:00:00:00
2 h      56:6C:00:00:26:00:00:00:00:00:C2:00:00:00
cancel   56:6C:00:00:22:00:00:00:00:00:C0:00:00:00
```

`C0` in byte 10 here is fan half step (`80`) + AHORRO II (`40`) that were active at the time, not timer data.
The user reports the timer goes up to 24 h. Half-hour steps were not checked.

## 4. Bugs found in the previous implementation

| Old behaviour | Effect on the unit |
|---|---|
| Sent `0x1A` in byte 5 on every power-on | set swing + display-toggle bits |
| Swing "off" sent `0x02 | position << 2` with a counter that incremented on every command | swing turned **on**, and bit `0x04` toggled the display light at random |
| Swing vertical sent `0x1A`, horizontal `0x01` | not values the remote ever sends; `0x01` is part of ECO |
| No half-step bit, no presets, no heat flag | only 3 of 5 speeds; Eco/Turbo/Ahorro/Timer unavailable |
| Decoder: "both" swing overwritten by later checks; swing-off never published | HA stuck on "vertical" |
| Decoder treated byte 5 `0x01` as horizontal swing | remote ECO made HA show horizontal swing |
| Remote power-off not reflected in HA (deployed build) | HA stayed on Cool after turning off with the remote |

## 5. How the current component works

- `transmit_state()` builds the full 14-byte state every time (like the remote) from the climate entity plus
  `timer_hours_` and `ahorro_level_`. Off frames still carry the last running mode (`last_on_mode_`).
- Heat always adds byte 6 `0x40`. Fan-only with fan Auto is sent as speed 1 (unit has no Auto in fan-only).
- Preset ECO sets b5 `01`, b6 `02`, b11 `40`; selecting it from HA also sets 26 °C and Speed 1, mirroring the
  remote. Preset BOOST sets b8 `80`.
- `toggle_display()` sends the current state once with b5 `04`.
- `set_timer_hours(h)` sends b4 `04` + hours in b10, and schedules a local timeout so HA flips to Off (or back
  on) when the unit's timer elapses.
- `on_receive()` decodes every field above and publishes it, so the remote and HA stay in sync. Frames arriving
  within 500 ms of our own transmission are ignored (echo suppression). ECO is detected from b11 only and takes
  priority over TURBO. Receiving a frame restarts the local timer countdown with the hours in that frame.

## 6. Hardware test results (Office AC, 2026-12-06)

| Test | HA → AC | Remote → HA |
|---|---|---|
| Cool 24, Speed 3, swing on | ✅ | — |
| Heat 26, Speed 4 | ✅ (see unit behaviours) | — |
| ECO preset | ✅ | ✅ (HA showed Eco, 26, Speed 1, swing off) |
| BOOST (Turbo) | ✅ stronger airflow, no indicator on unit | — |
| AHORRO ECO I | ✅ beeps, no indicator on unit | ✅ (select followed remote) |
| Display toggle off / on | ✅ | — |
| Timer 1 h / cancel | ✅ timer icon shown / cleared | — |
| Off | ✅ | ✅ (see "remote memory" below) |

Guest's Room, Living Room and Mia's Room ACs were flashed with the same code but **not exercised** (people were
sleeping). The Bedroom AC uses a different integration and does not run this component.

## 7. Unit behaviours that look like bugs but are not

- **Heat start-up:** display temp flashes, indoor fan stays off and louvers park for 1–3 min (cold-air
  prevention). Swing resumes on its own once the coil is warm; re-sending the frame does not speed it up.
- **ECO dims the display:** a few seconds after ECO is enabled (from HA or the remote) the unit turns its
  display off. When ECO was enabled from HA with swing on, the unit briefly showed a timer icon, then a leaf,
  then display off.
- **AHORRO and TURBO show nothing** on the indoor unit display.
- **The remote does not know what HA sent.** IR is one-way, so the remote's LCD and internal state stay at
  whatever it last sent. Its next key press transmits that stale full state, which overwrites anything HA
  changed (it re-enabled ECO during testing). ON/OFF on the remote toggles the remote's own idea of power: after
  HA turned the unit off, the first remote ON/OFF press sent "off" (no change) and the second turned it on.
  **This is the most likely cause of "the command was misread" reports.** Check the log for the frame that was
  actually received before assuming a decode error.

## 8. Open questions / not verified

- Byte 6 `0x40` in Heat: copied from the remote, meaning unknown.
- ECO **with swing on** gives b5 = `03`. The remote was never captured sending ECO + swing, so it is not proven
  that the unit reads `03` the same way (it did show a timer icon in that state — see §7).
- Temperatures above 26 °C and the 32 °C maximum were not captured.
- Timer half-hour steps, and whether a timer set while the unit is off is an on-timer.
- Whether ECO / ECO II / TURBO can be combined on the remote, and how they encode together.
- FUNCTION menu items (sleep, self-clean, mute, health, I-feel, heater) and bytes 3 and 7.
- Any field the component does not model (sleep, function items) is **cleared** by the next HA command,
  because HA always sends the full state.

## 9. Debugging a suspected misread

1. Watch the node log while reproducing (`esphome logs <node>.yaml`, or the ESPHome MCP `get_device_logs`).
   Set `remote_receiver: dump: mirage`. Outgoing frames log as `Transmit Mirage:`, incoming as
   `Received Mirage:`, and the component logs `Remote: mode=.. temp=.. fan=.. swing=.. eco=.. turbo=..
   ahorro=.. timer=..h` after decoding.
2. Compare the frame with §2–§3. If the received frame matches what the remote displayed, the decode is right
   and the mismatch is the remote's stale state (§7).
3. If a frame from the remote does not appear at all, check that the receiver can see the remote (line of
   sight to the ESP, not just the AC) and that nothing was sent by the ESP in the preceding 500 ms.
4. If HA shows a fan mode of `on`, that is a value restored from the old firmware; the next command replaces it.

## 10. Deployment (state as of 2026-12-07)

All units are ESP8266 boards (`esp01_1m`) managed by the ESPHome add-on (dashboard ESPHome 2026.11.2) and load
this repo straight from GitHub, so **pushing to `main` and reflashing is the deploy**:

```yaml
external_components:
  - source: github://didi3r/esphome_climate_mirage@main
    components: [mirage]
    refresh: 0s        # always re-fetch main on compile
```

Before 2026-12-06 the units used `source: {type: local, path: components}` (a copy inside the add-on's config
folder that is no longer used and may still contain the old code).

| ESPHome node | Climate id (YAML) | Home Assistant entities | Status |
|---|---|---|---|
| `office-ac` | `office_ac` | `climate.office_ac_office_ac`, `number.office_office_ac_timer`, `select.office_office_ac_ahorro`, `button.office_office_ac_display` | flashed + fully tested |
| `guests-room-ac` | `guests_room_ac` | `climate.guests_room_ac_guest_s_room_ac` + Timer / Ahorro / Display | flashed, not exercised |
| `living-room-ac` | `living_room_ac` | `climate.living_room_ac_living_room_ac` + Timer / Ahorro / Display | flashed, not exercised |
| `mias-room-ac` | `mias_room_ac` | `climate.mias_room_ac_mia_s_room_ac` + Timer / Ahorro / Display | flashed, not exercised |
| — | — | `climate.clima_de_la_recamara` (Bedroom) | different integration, not this component |

Entity IDs for the Timer/Ahorro/Display entities on the three untested nodes follow the same pattern as the Office
ones but were not checked. Stale duplicates (`climate.office_ac`, `climate.living_room_ac`, `climate.guest_s_room_ac`,
`climate.mia_s_room_ac`) exist in HA as `unavailable` — leftovers from an earlier device registration, not
created by this component.

Each node's YAML is identical apart from names/keys:

- `remote_receiver: dump: mirage` (was `all`; `mirage` keeps logs readable).
- `climate: - platform: mirage` with an `id`, `transmitter_id: remote_tx`, `receiver_id: remote_rx`.
- Template `number` "Timer" (0–24 h, box) → `set_timer_hours()`, polled every 2 s via `get_timer_hours()`.
- Template `select` "Ahorro" (Off / ECO I / ECO II) → `set_ahorro_level()`, polled every 2 s.
- Template `button` "Display" → `toggle_display()`.

The template number/select are polled (not pushed) so that values received from the remote show up in HA within
2 s. HA only records a state change when the value actually changes.

Flashing reboots the ESP only. `setup()` restores the last climate state from flash and **does not transmit**,
so a reflash never changes what the AC is doing.

## 11. Code walkthrough (`components/mirage/`)

| File | Role |
|---|---|
| `__init__.py` | empty package marker |
| `climate.py` | ESPHome codegen: schema = `climate_ir.climate_ir_with_receiver_schema(MirageClimate)`, `to_code` = `climate_ir.new_climate_ir`. No extra YAML options. |
| `mirage.h` | `MirageClimate : climate_ir::ClimateIR`. Public API used by YAML lambdas: `set_timer_hours`, `get_timer_hours`, `set_ahorro_level`, `get_ahorro_level`, `toggle_display`. |
| `mirage.cpp` | constants for every bit in §2, constructor (traits), `control`, `send_` (encode), `on_receive` (decode), timer scheduling. |

Key functions in `mirage.cpp`:

- **Constructor** — passes to `ClimateIR`: 16–32 °C, step 1, dry + fan-only supported, fan modes `{AUTO}`, swing
  `{OFF, VERTICAL}`, presets `{NONE, ECO, BOOST}`, then `set_supported_custom_fan_modes(FAN_SPEEDS)` for
  `"Speed 1"…"Speed 5"`. Heat, Cool and Heat/Cool come from `ClimateIR` defaults.
- **`setup()`** — base setup (restore), then remembers the restored mode as `last_on_mode_` if it was not Off.
- **`control()`** — overrides `ClimateIR::control` because the base class ignores custom fan modes. Applies mode,
  temperature, standard fan mode, custom fan mode, swing, preset (entering ECO forces 26 °C + Speed 1), cancels the
  local timer when turned Off, then `transmit_state()` + `publish_state()`.
- **`send_(display_toggle)`** — builds the 14 bytes in this order: header; temp; mode (+heat flag); fan
  (Fan-only + Auto → Speed 1); swing; preset bits; Ahorro; timer; optional display toggle; and finally, if Off,
  **replaces byte 5 with `C0`** (so swing/eco/display bits in b5 are not sent while off, matching the remote's off
  frame). Records `last_transmit_time_` and transmits via `MirageProtocol::encode` (which adds the checksum).
- **`on_receive()`** — drops frames within 500 ms of our own transmit; decodes with `MirageProtocol::decode`
  (checksum verified there); requires 14 bytes and header `0x56`; sets `last_on_mode_` from the mode nibble even in
  off frames; Off if `(b5 & 0xC0) == 0xC0`; temp only if within 16–32; fan from base + half step via the speed
  table; swing only updated when not off; preset ECO if b11 `0x40`, else BOOST if b8 `0x80`, else NONE; Ahorro from
  b10 bits 5–6; timer hours from b10 low 5 bits only if b4 `0x04`; restarts the local timer; logs a `Remote:` line;
  publishes.
- **`schedule_timer_()`** — `set_timeout("timer", hours * 3600 s)`; when it fires, clears the timer and flips HA
  state Off (or back to `last_on_mode_` if the unit was off). It does **not** transmit — the unit's own timer does
  the switching. Lost on ESP reboot.

## 12. ESPHome API notes (2026.11)

- `ClimateIR` constructor signature: `(min, max, step, supports_dry, supports_fan_only, ClimateFanModeMask,
  ClimateSwingModeMask, ClimatePresetMask)`. Masks are `FiniteSetMask`, built from initializer lists.
- Custom fan modes: `Climate::set_supported_custom_fan_modes(const char *const (&)[N])` copies the pointer list;
  set/clear with protected `set_custom_fan_mode_(...)` / `set_fan_mode_(...)` (setting one clears the other).
  Read with `has_custom_fan_mode()` / `get_custom_fan_mode()` (returns `StringRef`).
- `ClimateCall` exposes `get_fan_mode()` (optional enum) and `has_custom_fan_mode()` / `get_custom_fan_mode()`.
- `MirageProtocol` lives in `esphome/components/remote_base/mirage_protocol.h`, namespace
  `esphome::remote_base`, data type `MirageData { std::vector<uint8_t> data; }`. Packet = 120 bits incl. checksum;
  decode refuses anything shorter or with a bad checksum.
- Older ESPHome versions used a different climate traits API (`std::set`, custom modes as `std::string`). This
  component targets 2026.11+.

## 13. Capturing new codes (procedure that worked)

1. On the test node set `remote_receiver: dump: all` (or `mirage`). No reflash is needed if it is already set.
2. Put the remote in a known baseline (e.g. Cool 24, fan Auto, swing off). Presses made before the capture are
   fine — they just set the baseline.
3. Start a log capture (30 s max per window with the ESPHome MCP; the API handshake eats ~3 s). Press **one key
   at a time, ≥3 s apart** (key repeats and menu navigation can produce bursts ~0.3 s apart — see §3.8).
4. Write down what the remote LCD showed after each press; diff consecutive frames.
5. Keep sequences short (≤6 presses per window). Point the remote at the ESP's receiver, not only the AC.

## 14. Repository history

- `d09df01`…`6375d85`: original fork, derived from ESPHome's Whirlpool climate component. Mappings were guesses;
  see §4 for what was wrong.
- `86553cd` (2026-12-06): rewrite from the captures in this document.
- This document added 2026-12-07.

## 15. Glossary

- **AHORRO** — Spanish for "saving". Remote LCD shows it as "ECO" with 1 or 2 bars; distinct from the ECO key.
- **ECO** (key) — preset that jumps to 26 °C / lowest fan and dims the indoor display.
- **TURBO** — maximum airflow; maps to HA preset `boost`.
- **Half step** — byte 10 bit 7, turns base speeds low/medium into the in-between speeds 2 and 4.
