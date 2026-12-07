#pragma once

#include "esphome/components/climate_ir/climate_ir.h"

namespace esphome {
namespace mirage {

// Temperature range accepted by the unit (byte 1 = 0x5C + °C)
const float MIRAGE_TEMP_MIN = 16.0f;
const float MIRAGE_TEMP_MAX = 32.0f;

// Custom fan modes: the remote has 5 speeds plus Auto
extern const char *const MIRAGE_FAN_SPEED_1;
extern const char *const MIRAGE_FAN_SPEED_2;
extern const char *const MIRAGE_FAN_SPEED_3;
extern const char *const MIRAGE_FAN_SPEED_4;
extern const char *const MIRAGE_FAN_SPEED_5;

class MirageClimate : public climate_ir::ClimateIR {
 public:
  MirageClimate();

  void setup() override;

  /// Off-timer / on-timer in whole hours (0 = cancel, max 24). Sent immediately.
  void set_timer_hours(uint8_t hours);
  uint8_t get_timer_hours() const { return this->timer_hours_; }

  /// "AHORRO" energy-saving level shown as ECO I / ECO II on the remote (0 = off, 1, 2). Sent immediately.
  void set_ahorro_level(uint8_t level);
  uint8_t get_ahorro_level() const { return this->ahorro_level_; }

  /// Toggle the indoor unit's display light (the remote sends a one-shot toggle, not a state).
  void toggle_display();

 protected:
  void control(const climate::ClimateCall &call) override;
  void transmit_state() override;
  bool on_receive(remote_base::RemoteReceiveData data) override;

  void send_(bool display_toggle);
  uint8_t fan_speed_() const;
  void set_fan_speed_(uint8_t speed);
  void schedule_timer_();

  uint8_t timer_hours_{0};
  uint8_t ahorro_level_{0};
  climate::ClimateMode last_on_mode_{climate::CLIMATE_MODE_COOL};
  uint32_t last_transmit_time_{0};
};

}  // namespace mirage
}  // namespace esphome
