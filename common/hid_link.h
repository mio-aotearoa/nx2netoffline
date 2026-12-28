/*
 * Two-way USB HID control link: Switch homebrew <-> ESP32-S3
 *
 * The ESP32-S3 emulates a wired Nintendo Switch Pro Controller (USB HID,
 * VID 0x057E / PID 0x2009). The console's HID stack is the only USB path
 * that a Switch 2 allows today, and it is two-way:
 *
 *   ESP32-S3 -> homebrew (uplink)
 *     The input report buttons carry one character. The pad is held for
 *     several reports per character, so bit 8 is a toggle that changes for
 *     every new character. The homebrew reads the pad state and takes a byte
 *     each time the 9-bit state changes.
 *
 *       bit 0  A      bit 4  L
 *       bit 1  B      bit 5  R
 *       bit 2  X      bit 6  ZL
 *       bit 3  Y      bit 7  ZR
 *       bit 8  Plus (toggle, not data)
 *
 *   homebrew -> ESP32-S3 (downlink)
 *     Homebrew sends a vibration value for the left and the right motor.
 *     The console turns it into a rumble output report for the controller.
 *     One report carries one byte:
 *
 *       left motor level  (0..255) -> high nibble
 *       right motor level (0..255) -> low nibble
 *
 *     The console repeats the same rumble value, so the ESP32 drops
 *     consecutive equal bytes (hidlink_repeat_accept).
 *
 * Both directions send plain text lines, each ending in '\n'.
 *
 * PoC limits:
 *   - Downlink drops consecutive equal characters ("ll" in "hello") because
 *     the ESP32 cannot tell a new report from a repeated one.
 *   - About 20 characters per second in each direction (50 ms per character).
 *   - No checksum or retry. This is a control channel, not a data link.
 */
#ifndef HID_LINK_H
#define HID_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HIDLINK_LINE_MAX 48

/* Downlink: convert a motor level (0..255) to one 4-bit nibble. */
static inline uint8_t hidlink_level_to_nibble(uint8_t level) {
  return (uint8_t)((level * 15u + 127u) / 255u);
}

/* Downlink: rebuild one byte from the left and right motor levels. */
static inline uint8_t hidlink_byte_from_levels(uint8_t left, uint8_t right) {
  const uint8_t hi = hidlink_level_to_nibble(left);
  const uint8_t lo = hidlink_level_to_nibble(right);
  return (uint8_t)((hi << 4) | lo);
}

/* Downlink: amplitude (0.0 .. 1.0) for the homebrew vibration value. */
static inline float hidlink_nibble_to_amp(uint8_t nibble) {
  return (float)(nibble & 0x0Fu) / 15.0f;
}

/* Uplink: the 9 button bits (8 data bits + 1 toggle bit) for one character. */
static inline uint16_t hidlink_uplink_state(uint8_t byte, uint8_t toggle) {
  return (uint16_t)((uint16_t)byte | ((uint16_t)(toggle & 1u) << 8));
}

/* Downlink repeat filter: accept a new byte, drop repeats and idle zeros. */
typedef struct {
  uint8_t last;
  bool have;
} hidlink_repeat_t;

static inline bool hidlink_repeat_accept(hidlink_repeat_t *filter, uint8_t ch) {
  if (ch == 0u) {
    filter->have = false;
    return false;
  }
  if (filter->have && ch == filter->last) {
    return false;
  }
  filter->last = ch;
  filter->have = true;
  return true;
}

/* Line assembler. Returns true when a line is complete. */
typedef struct {
  char buf[HIDLINK_LINE_MAX + 1];
  size_t len;
} hidlink_line_t;

static inline void hidlink_line_init(hidlink_line_t *line) {
  line->len = 0;
  line->buf[0] = '\0';
}

static inline bool hidlink_line_push(hidlink_line_t *line, uint8_t ch) {
  if (ch == '\r' || ch == 0u) {
    return false;
  }
  if (ch == '\n') {
    line->buf[line->len] = '\0';
    return true;
  }
  if (line->len < HIDLINK_LINE_MAX) {
    line->buf[line->len++] = (char)ch;
  }
  return false;
}

#endif /* HID_LINK_H */
