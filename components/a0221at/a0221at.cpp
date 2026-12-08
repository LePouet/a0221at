// DYP A02YYT(W) / "A0221AT" - UART controlled ultrasonic distance sensor.
//
// This is the controlled sibling of the A02YYUW; for the auto-output variant
// use the built-in esphome/components/a02yyuw integration instead.
// Manufacturer interface specification:
// https://www.dypcn.com/uploads/A02-Output-Interfaces.pdf
//
//   - UART 9600 baud, 8 data bits, no parity, 1 stop bit, TTL level
//   - A measurement starts when the RX pin sees a falling edge pulse or any
//     single byte of serial data; the trigger period must be > 70 ms
//   - After the measurement the module sends exactly one data frame:
//
//       [0] 0xFF   frame header
//       [1] DATA_H \ distance in millimetres, big endian
//       [2] DATA_L /
//       [3] SUM    checksum: ([0] + [1] + [2]) & 0xFF

#include "a0221at.h"

#include <cinttypes>
#include <cmath>
#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

// ESPHOME_LOG_TAG() is the standard tag declaration since ESPHome 2026.10.
// This fallback keeps the component usable with older releases, as documented
// in https://developers.esphome.io/architecture/logging/best_practices/
#ifndef ESPHOME_LOG_TAG
#define ESPHOME_LOG_TAG(name, tag) static const char *const name = tag
#endif

namespace esphome::a0221at {

ESPHOME_LOG_TAG(TAG, "a0221at.sensor");

static constexpr uint8_t FRAME_HEADER = 0xFF;            // Frame header byte
static constexpr uint16_t MIN_DISTANCE_MM = 30;          // Blind zone: <= 30 mm (3 cm)
static constexpr uint16_t MAX_DISTANCE_MM = 4500;        // Max datasheet range: 4.5 m
static constexpr uint32_t MIN_TRIGGER_INTERVAL_MS = 71;  // Datasheet requires > 70 ms
static constexpr uint32_t RECOMMENDED_INTERVAL_MS = 100;
static constexpr uint8_t MISSED_RESPONSES_FOR_NAN = 3;

void A0221ATComponent::setup() {
  const uint32_t interval = this->get_update_interval();
  if (interval < RECOMMENDED_INTERVAL_MS) {
    ESP_LOGW(TAG,
             "update_interval %" PRIu32
             " ms is below the recommended %" PRIu32
             " ms (datasheet minimum is > 70 ms between triggers)",
             interval, RECOMMENDED_INTERVAL_MS);
  }
}

void A0221ATComponent::update() {
  // Process any reply already waiting in the UART RX FIFO before checking for
  // a missed trigger, so a valid response arriving right before update() is
  // not falsely treated as a timeout and discarded.
  this->read_incoming_();

  const uint32_t now = millis();
  if (this->has_triggered_ && (now - this->last_trigger_ms_) < MIN_TRIGGER_INTERVAL_MS) {
    ESP_LOGV(TAG, "Skipping trigger: only %" PRIu32 " ms since last trigger (need > 70 ms)",
             now - this->last_trigger_ms_);
    return;
  }

  if (this->waiting_response_) {
    if (this->missed_responses_ < UINT8_MAX) {
      this->missed_responses_++;
    }
    if (this->missed_responses_ == 1) {
      ESP_LOGW(TAG, "Sensor did not respond to the last trigger, check wiring and baud rate");
      this->status_set_warning();
    } else if (this->missed_responses_ == MISSED_RESPONSES_FOR_NAN) {
      ESP_LOGW(TAG, "Sensor missed %u consecutive triggers, publishing NaN", this->missed_responses_);
      this->publish_state(NAN);
    } else {
      ESP_LOGV(TAG, "Sensor still not responding (%u consecutive missed triggers)", this->missed_responses_);
    }
  }
  this->waiting_response_ = true;

  // Drop any stale partial bytes so a late reply cannot corrupt the next frame.
  this->buffer_pos_ = 0;
  while (this->available() > 0) {
    uint8_t byte;
    if (!this->read_byte(&byte)) {
      break;
    }
  }

  // Any single byte starts a measurement; the frame header is used for
  // symmetry so the trigger is easy to spot in a logic analyser trace.
  this->write_byte(FRAME_HEADER);
  this->last_trigger_ms_ = now;
  this->has_triggered_ = true;
  ESP_LOGV(TAG, "Trigger sent");
}

void A0221ATComponent::loop() { this->read_incoming_(); }

void A0221ATComponent::read_incoming_() {
  // On ESPHome 2026.11+ this can also be written with read_available();
  // available() / read_byte() is kept here for compatibility with older releases.
  while (this->available() > 0) {
    uint8_t byte;
    if (!this->read_byte(&byte)) {
      return;
    }
    if (this->buffer_pos_ == 0 && byte != FRAME_HEADER) {
      continue;  // Resynchronise on the frame header
    }
    this->buffer_[this->buffer_pos_++] = byte;
    if (this->buffer_pos_ == FRAME_SIZE) {
      this->check_buffer_();
    }
  }
}

void A0221ATComponent::check_buffer_() {
  const uint8_t checksum = (this->buffer_[0] + this->buffer_[1] + this->buffer_[2]) & 0xFF;
  if (this->buffer_[3] == checksum) {
    this->waiting_response_ = false;
    this->missed_responses_ = 0;
    this->status_clear_warning();

    const uint16_t distance = (static_cast<uint16_t>(this->buffer_[1]) << 8) | this->buffer_[2];  // mm
    if (distance > MIN_DISTANCE_MM && distance <= MAX_DISTANCE_MM) {
      ESP_LOGV(TAG, "Distance from sensor: %u mm", distance);
      this->publish_state(distance);
    } else {
      // Reading inside the blind zone (<= 30 mm) or beyond max range (> 4500 mm).
      ESP_LOGW(TAG, "Invalid distance read from sensor: %u mm (valid range: %u-%u mm)",
               distance, MIN_DISTANCE_MM + 1, MAX_DISTANCE_MM);
    }
    this->buffer_pos_ = 0;
    return;
  }

  ESP_LOGW(TAG, "Checksum failed: expected %02X, got %02X", checksum, this->buffer_[3]);

  // Preserve any trailing frame header already in the buffer so a stray 0xFF
  // before a valid frame does not discard the real frame.
  for (size_t i = 1; i < FRAME_SIZE; i++) {
    if (this->buffer_[i] == FRAME_HEADER) {
      const size_t remaining = FRAME_SIZE - i;
      std::memmove(this->buffer_, this->buffer_ + i, remaining);
      this->buffer_pos_ = remaining;
      return;
    }
  }
  this->buffer_pos_ = 0;
}

void A0221ATComponent::dump_config() {
  LOG_SENSOR("", "A0221AT Sensor", this);
  LOG_UPDATE_INTERVAL(this);
}

}  // namespace esphome::a0221at
