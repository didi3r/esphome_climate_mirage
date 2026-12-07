#include "mirage.h"
#include "esphome/core/log.h"
#include "esphome/components/remote_base/mirage_protocol.h"

#include <algorithm>
#include <cstring>

// Mirage IR frame (14 data bytes; the protocol layer appends the checksum).
// Decoded from a Mirage remote with ON/OFF, MODE, SWING, SPEED, TURBO, FUNCTION, ECO, TIMER, AHORRO, DISPLAY keys.
//
//  byte 0   0x56 header
//  byte 1   temperature: 0x5C + °C (16..32)
//  byte 4   high nibble = mode, bit 0x04 = timer active, bits 0x03 = fan base speed
//  byte 5   0xC0 = power off, 0x02 = swing, 0x04 = display toggle (one-shot), 0x01 = ECO
//  byte 6   0x40 = sent in HEAT, 0x02 = ECO, 0x08 = sleep (not used)
//  byte 8   0x80 = TURBO
//  byte 10  0x80 = fan half step, 0x20/0x40 = AHORRO level 1/2, 0x1F = timer hours
//  byte 11  0x40 = ECO

namespace esphome {
namespace mirage {

static const char *const TAG = "mirage.climate";

const char *const MIRAGE_FAN_SPEED_1 = "Speed 1";
const char *const MIRAGE_FAN_SPEED_2 = "Speed 2";
const char *const MIRAGE_FAN_SPEED_3 = "Speed 3";
const char *const MIRAGE_FAN_SPEED_4 = "Speed 4";
const char *const MIRAGE_FAN_SPEED_5 = "Speed 5";
static const char *const FAN_SPEEDS[] = {MIRAGE_FAN_SPEED_1, MIRAGE_FAN_SPEED_2, MIRAGE_FAN_SPEED_3,
                                         MIRAGE_FAN_SPEED_4, MIRAGE_FAN_SPEED_5};

static const uint8_t STATE_LENGTH = 14;
static const uint8_t HEADER = 0x56;
static const uint8_t TEMP_OFFSET = 0x5C;

// byte 4
static const uint8_t MODE_HEAT = 0x10;
static const uint8_t MODE_COOL = 0x20;
static const uint8_t MODE_DRY = 0x30;
static const uint8_t MODE_AUTO = 0x40;
static const uint8_t MODE_FAN = 0x50;
static const uint8_t MODE_MASK = 0xF0;
static const uint8_t TIMER_ACTIVE = 0x04;
static const uint8_t FAN_BASE_MASK = 0x03;
// byte 5
static const uint8_t POWER_OFF = 0xC0;
static const uint8_t DISPLAY_TOGGLE = 0x04;
static const uint8_t SWING_ON = 0x02;
static const uint8_t ECO_B5 = 0x01;
// byte 6
static const uint8_t HEAT_FLAG = 0x40;
static const uint8_t ECO_B6 = 0x02;
// byte 8
static const uint8_t TURBO = 0x80;
// byte 10
static const uint8_t FAN_HALF_STEP = 0x80;
static const uint8_t AHORRO_SHIFT = 5;
static const uint8_t AHORRO_MASK = 0x60;
static const uint8_t TIMER_HOURS_MASK = 0x1F;
// byte 11
static const uint8_t ECO_B11 = 0x40;

// Fan speed 1..5 -> (byte 4 base bits, byte 10 half-step). Index 0 = Auto.
static const uint8_t FAN_BASE[] = {0, 2, 2, 3, 3, 1};
static const bool FAN_HALF[] = {false, false, true, false, true, false};

static const float ECO_TEMPERATURE = 26.0f;

MirageClimate::MirageClimate()
    : climate_ir::ClimateIR(MIRAGE_TEMP_MIN, MIRAGE_TEMP_MAX, 1.0f, true, true, {climate::CLIMATE_FAN_AUTO},
                            {climate::CLIMATE_SWING_OFF, climate::CLIMATE_SWING_VERTICAL},
                            {climate::CLIMATE_PRESET_NONE, climate::CLIMATE_PRESET_ECO,
                             climate::CLIMATE_PRESET_BOOST}) {
  this->set_supported_custom_fan_modes(FAN_SPEEDS);
}

void MirageClimate::setup() {
  climate_ir::ClimateIR::setup();
  if (this->mode != climate::CLIMATE_MODE_OFF)
    this->last_on_mode_ = this->mode;
}

uint8_t MirageClimate::fan_speed_() const {
  if (this->has_custom_fan_mode()) {
    auto current = this->get_custom_fan_mode();
    for (uint8_t i = 0; i < 5; i++) {
      if (strcmp(current.c_str(), FAN_SPEEDS[i]) == 0)
        return i + 1;
    }
  }
  return 0;  // Auto
}

void MirageClimate::set_fan_speed_(uint8_t speed) {
  if (speed == 0 || speed > 5) {
    this->set_fan_mode_(climate::CLIMATE_FAN_AUTO);
  } else {
    this->set_custom_fan_mode_(FAN_SPEEDS[speed - 1]);
  }
}

void MirageClimate::control(const climate::ClimateCall &call) {
  if (call.get_mode().has_value())
    this->mode = *call.get_mode();
  if (call.get_target_temperature().has_value())
    this->target_temperature = *call.get_target_temperature();
  if (call.get_fan_mode().has_value())
    this->set_fan_mode_(*call.get_fan_mode());
  if (call.has_custom_fan_mode())
    this->set_custom_fan_mode_(call.get_custom_fan_mode());
  if (call.get_swing_mode().has_value())
    this->swing_mode = *call.get_swing_mode();
  if (call.get_preset().has_value()) {
    auto preset = *call.get_preset();
    bool entering_eco = preset == climate::CLIMATE_PRESET_ECO && this->preset != climate::CLIMATE_PRESET_ECO;
    this->set_preset_(preset);
    if (entering_eco) {
      // The remote's ECO key jumps to 26 °C and fan speed 1; mirror that so HA shows what the unit does.
      this->target_temperature = ECO_TEMPERATURE;
      this->set_fan_speed_(1);
    }
  }
  if (this->mode == climate::CLIMATE_MODE_OFF)
    this->cancel_timeout("timer");
  this->transmit_state();
  this->publish_state();
}

void MirageClimate::transmit_state() { this->send_(false); }

void MirageClimate::toggle_display() { this->send_(true); }

void MirageClimate::set_timer_hours(uint8_t hours) {
  this->timer_hours_ = std::min<uint8_t>(hours, 24);
  this->schedule_timer_();
  this->send_(false);
}

void MirageClimate::set_ahorro_level(uint8_t level) {
  this->ahorro_level_ = std::min<uint8_t>(level, 2);
  this->send_(false);
}

void MirageClimate::schedule_timer_() {
  this->cancel_timeout("timer");
  if (this->timer_hours_ == 0)
    return;
  // When the timer runs out the unit switches itself (off, or on when set while off). Track it so HA stays in sync.
  this->set_timeout("timer", this->timer_hours_ * 3600UL * 1000UL, [this]() {
    this->timer_hours_ = 0;
    if (this->mode == climate::CLIMATE_MODE_OFF) {
      this->mode = this->last_on_mode_;
    } else {
      this->mode = climate::CLIMATE_MODE_OFF;
    }
    ESP_LOGI(TAG, "Timer elapsed");
    this->publish_state();
  });
}

void MirageClimate::send_(bool display_toggle) {
  uint8_t s[STATE_LENGTH] = {0};
  s[0] = HEADER;

  bool powered_on = this->mode != climate::CLIMATE_MODE_OFF;
  if (powered_on)
    this->last_on_mode_ = this->mode;
  // An off frame still carries the last running state, like the remote does.
  auto mode = powered_on ? this->mode : this->last_on_mode_;

  auto temp = (uint8_t) roundf(clamp(this->target_temperature, MIRAGE_TEMP_MIN, MIRAGE_TEMP_MAX));
  s[1] = TEMP_OFFSET + temp;

  switch (mode) {
    case climate::CLIMATE_MODE_HEAT:
      s[4] |= MODE_HEAT;
      s[6] |= HEAT_FLAG;
      break;
    case climate::CLIMATE_MODE_DRY:
      s[4] |= MODE_DRY;
      break;
    case climate::CLIMATE_MODE_HEAT_COOL:
      s[4] |= MODE_AUTO;
      break;
    case climate::CLIMATE_MODE_FAN_ONLY:
      s[4] |= MODE_FAN;
      break;
    case climate::CLIMATE_MODE_COOL:
    default:
      s[4] |= MODE_COOL;
      break;
  }

  uint8_t speed = this->fan_speed_();
  if (speed == 0 && mode == climate::CLIMATE_MODE_FAN_ONLY) {
    // Fan-only has no Auto speed on this unit; the remote uses speed 1.
    speed = 1;
    this->set_fan_speed_(1);
  }
  s[4] |= FAN_BASE[speed];
  if (FAN_HALF[speed])
    s[10] |= FAN_HALF_STEP;

  if (this->swing_mode == climate::CLIMATE_SWING_VERTICAL)
    s[5] |= SWING_ON;

  if (this->preset == climate::CLIMATE_PRESET_ECO) {
    s[5] |= ECO_B5;
    s[6] |= ECO_B6;
    s[11] |= ECO_B11;
  } else if (this->preset == climate::CLIMATE_PRESET_BOOST) {
    s[8] |= TURBO;
  }

  s[10] |= (this->ahorro_level_ << AHORRO_SHIFT) & AHORRO_MASK;

  if (this->timer_hours_ > 0) {
    s[4] |= TIMER_ACTIVE;
    s[10] |= this->timer_hours_ & TIMER_HOURS_MASK;
  }

  if (display_toggle)
    s[5] |= DISPLAY_TOGGLE;

  if (!powered_on)
    s[5] = POWER_OFF;

  remote_base::MirageData out;
  out.data.assign(s, s + STATE_LENGTH);

  this->last_transmit_time_ = millis();
  auto transmit = this->transmitter_->transmit();
  remote_base::MirageProtocol().encode(transmit.get_data(), out);
  transmit.perform();
}

bool MirageClimate::on_receive(remote_base::RemoteReceiveData data) {
  // Ignore our own transmission bouncing back into the receiver.
  if (millis() - this->last_transmit_time_ < 500)
    return false;

  auto decoded = remote_base::MirageProtocol().decode(data);
  if (!decoded.has_value() || decoded->data.size() != STATE_LENGTH || decoded->data[0] != HEADER)
    return false;
  const auto &s = decoded->data;

  // A display toggle press carries no state change worth publishing.
  if ((s[5] & POWER_OFF) != POWER_OFF && (s[5] & DISPLAY_TOGGLE))
    ESP_LOGD(TAG, "Display toggled from remote");

  climate::ClimateMode running_mode;
  switch (s[4] & MODE_MASK) {
    case MODE_HEAT:
      running_mode = climate::CLIMATE_MODE_HEAT;
      break;
    case MODE_DRY:
      running_mode = climate::CLIMATE_MODE_DRY;
      break;
    case MODE_AUTO:
      running_mode = climate::CLIMATE_MODE_HEAT_COOL;
      break;
    case MODE_FAN:
      running_mode = climate::CLIMATE_MODE_FAN_ONLY;
      break;
    case MODE_COOL:
    default:
      running_mode = climate::CLIMATE_MODE_COOL;
      break;
  }
  this->last_on_mode_ = running_mode;
  this->mode = (s[5] & POWER_OFF) == POWER_OFF ? climate::CLIMATE_MODE_OFF : running_mode;

  int temp = s[1] - TEMP_OFFSET;
  if (temp >= MIRAGE_TEMP_MIN && temp <= MIRAGE_TEMP_MAX)
    this->target_temperature = temp;

  uint8_t base = s[4] & FAN_BASE_MASK;
  bool half = s[10] & FAN_HALF_STEP;
  uint8_t speed = 0;
  for (uint8_t i = 1; i <= 5; i++) {
    if (FAN_BASE[i] == base && FAN_HALF[i] == half) {
      speed = i;
      break;
    }
  }
  this->set_fan_speed_(speed);

  if ((s[5] & POWER_OFF) != POWER_OFF)
    this->swing_mode = (s[5] & SWING_ON) ? climate::CLIMATE_SWING_VERTICAL : climate::CLIMATE_SWING_OFF;

  if (s[11] & ECO_B11) {
    this->set_preset_(climate::CLIMATE_PRESET_ECO);
  } else if (s[8] & TURBO) {
    this->set_preset_(climate::CLIMATE_PRESET_BOOST);
  } else {
    this->set_preset_(climate::CLIMATE_PRESET_NONE);
  }

  this->ahorro_level_ = (s[10] & AHORRO_MASK) >> AHORRO_SHIFT;
  this->timer_hours_ = (s[4] & TIMER_ACTIVE) ? (s[10] & TIMER_HOURS_MASK) : 0;
  this->schedule_timer_();

  ESP_LOGD(TAG, "Remote: mode=%u temp=%d fan=%u swing=%u eco=%u turbo=%u ahorro=%u timer=%uh", (unsigned) this->mode, temp,
           speed, (s[5] & SWING_ON) != 0, (s[11] & ECO_B11) != 0, (s[8] & TURBO) != 0, this->ahorro_level_,
           this->timer_hours_);

  this->publish_state();
  return true;
}

}  // namespace mirage
}  // namespace esphome
