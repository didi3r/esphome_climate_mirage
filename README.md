## ESPHome AC Climate Mirage component

ESPHome IR climate component for Mirage air conditioners. The frame layout was decoded from a Mirage remote with the keys
ON/OFF, MODE, SWING, < >, SPEED, TURBO, FUNCTION, ECO, TIMER, AHORRO and DISPLAY.

### Supported

| Home Assistant | Remote |
| --- | --- |
| Modes: Off, Cool, Heat, Dry, Fan only, Heat/Cool (Auto) | MODE, ON/OFF |
| Target temperature 16–32 °C | < > |
| Fan: Auto, Speed 1–5 | SPEED |
| Swing: Off, Vertical | SWING |
| Preset Eco (26 °C, speed 1) | ECO |
| Preset Boost | TURBO |
| `set_ahorro_level(0..2)` | AHORRO (ECO I / ECO II) |
| `set_timer_hours(0..24)` | TIMER |
| `toggle_display()` | DISPLAY |

Pressing the original remote updates Home Assistant too (needs `receiver_id`).

Full findings — raw captures, test results, known unit behaviours, open questions and debugging guide — are in
[docs/FINDINGS.md](docs/FINDINGS.md).

### IR frame

14 data bytes, the protocol layer appends the checksum. Bytes not listed are 0.

| Byte | Meaning |
| --- | --- |
| 0 | `0x56` header |
| 1 | `0x5C` + °C |
| 4 | mode (high nibble: Heat 1, Cool 2, Dry 3, Auto 4, Fan 5) · `0x04` timer active · fan base (Auto 0, 5 → 1, 1–2 → 2, 3–4 → 3) |
| 5 | `0xC0` off · `0x02` swing · `0x04` display toggle · `0x01` Eco |
| 6 | `0x40` Heat · `0x02` Eco · `0x08` Sleep |
| 8 | `0x80` Turbo |
| 10 | `0x80` fan half step (speeds 2 and 4) · `0x20`/`0x40` Ahorro 1/2 · `0x1F` timer hours |
| 11 | `0x40` Eco |

### Example

```yaml
external_components:
  - source: github://didi3r/esphome_climate_mirage@main
    components: [mirage]
    refresh: 1d

remote_transmitter:
  id: remote_tx
  pin: GPIO4
  carrier_duty_percent: 50%

remote_receiver:
  id: remote_rx
  pin:
    number: GPIO14
    inverted: true
    mode:
      input: true
      pullup: true
  tolerance: 55%
  idle: 25ms

climate:
  - platform: mirage
    id: ac
    name: "AC"
    transmitter_id: remote_tx
    receiver_id: remote_rx

number:
  - platform: template
    name: "AC Timer"
    icon: mdi:timer-outline
    unit_of_measurement: h
    min_value: 0
    max_value: 24
    step: 1
    mode: box
    lambda: return id(ac).get_timer_hours();
    update_interval: 2s
    set_action:
      - lambda: id(ac).set_timer_hours((uint8_t) x);

select:
  - platform: template
    name: "AC Ahorro"
    icon: mdi:leaf
    options: ["Off", "ECO I", "ECO II"]
    lambda: |-
      static const char *const opts[] = {"Off", "ECO I", "ECO II"};
      return std::string(opts[id(ac).get_ahorro_level()]);
    update_interval: 2s
    set_action:
      - lambda: |-
          id(ac).set_ahorro_level(x == "ECO II" ? 2 : x == "ECO I" ? 1 : 0);

button:
  - platform: template
    name: "AC Display"
    icon: mdi:lightbulb-on-outline
    on_press:
      - lambda: id(ac).toggle_display();
```
