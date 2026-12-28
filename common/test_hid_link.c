/* Host test for common/hid_link.h.
 * Build and run:
 *   gcc -std=c11 -Wall -Wextra -Werror -Icommon common/test_hid_link.c -o /tmp/test_hid_link
 *   /tmp/test_hid_link
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "hid_link.h"

/* Feed one downlink message the way the console does: every character is
 * repeated in several rumble reports, with idle zeros between messages. */
static void feed_downlink(hidlink_line_t *line, hidlink_repeat_t *filter,
                          const char *message, unsigned hold_reports) {
  for (const char *p = message; *p; ++p) {
    for (unsigned i = 0; i < hold_reports; ++i) {
      const uint8_t byte = (uint8_t)*p;
      const uint8_t left = (uint8_t)((byte >> 4) * 17u);
      const uint8_t right = (uint8_t)((byte & 0x0Fu) * 17u);
      const uint8_t got = hidlink_byte_from_levels(left, right);
      if (hidlink_repeat_accept(filter, got)) {
        hidlink_line_push(line, got);
      }
    }
  }
  /* Stop vibration: both motor levels are zero. */
  if (hidlink_repeat_accept(filter, hidlink_byte_from_levels(0, 0))) {
    assert(0);
  }
}

/* Feed one uplink stream the way the homebrew app does: react to each change
 * of the 9-bit pad state (buttons + toggle). */
static void feed_uplink(hidlink_line_t *line, const char *text) {
  uint16_t last_state = 0;
  size_t index = 0;
  for (const char *p = text; *p; ++p, ++index) {
    const uint16_t state = hidlink_uplink_state((uint8_t)*p, (uint8_t)(index & 1u));
    if (state != last_state) {
      last_state = state;
      hidlink_line_push(line, (uint8_t)(state & 0xFFu));
    }
  }
  /* Idle: all buttons released. */
  last_state = 0;
  (void)last_state;
}

static void test_nibble_round_trip(void) {
  for (unsigned b = 0; b < 256; ++b) {
    const uint8_t hi = (uint8_t)(b >> 4);
    const uint8_t lo = (uint8_t)(b & 0x0Fu);
    assert(hidlink_byte_from_levels((uint8_t)(hi * 17u), (uint8_t)(lo * 17u)) == (uint8_t)b);
    assert(hidlink_byte_from_levels(0, 0) == 0);
    assert(hidlink_byte_from_levels(255, 255) == 0xFF);
  }
  /* The middle of each level range maps back to the same nibble. */
  for (unsigned n = 0; n < 16; ++n) {
    const uint8_t low = (uint8_t)(n * 17u > 8 ? n * 17u - 8 : 0);
    const uint8_t high = (uint8_t)(n * 17u + 8 < 255 ? n * 17u + 8 : 255);
    assert(hidlink_level_to_nibble(low) == n);
    assert(hidlink_level_to_nibble(high) == n);
  }
  /* Amp mapping. */
  assert(hidlink_nibble_to_amp(0) == 0.0f);
  assert(hidlink_nibble_to_amp(15) == 1.0f);
}

static void test_downlink_repeated_reports(void) {
  hidlink_line_t line;
  hidlink_repeat_t filter = {0};
  hidlink_line_init(&line);

  feed_downlink(&line, &filter, "ping\n", 5);
  assert(strcmp(line.buf, "ping") == 0);
  hidlink_line_init(&line);

  /* A second message after idle zeros still works. */
  feed_downlink(&line, &filter, "stat\n", 3);
  assert(strcmp(line.buf, "stat") == 0);
  hidlink_line_init(&line);

  /* Repeated characters are a known downlink limit and are dropped. */
  feed_downlink(&line, &filter, "hello\n", 4);
  assert(strcmp(line.buf, "helo") == 0);
}

static void test_uplink(void) {
  hidlink_line_t line;
  hidlink_line_init(&line);

  feed_uplink(&line, "pong 3\n");
  assert(strcmp(line.buf, "pong 3") == 0);
  hidlink_line_init(&line);

  /* The toggle bit lets the uplink send repeated characters. */
  feed_uplink(&line, "aab\n");
  assert(strcmp(line.buf, "aab") == 0);

  /* Toggle gives different states for two equal bytes in a row. */
  assert(hidlink_uplink_state('a', 0) != hidlink_uplink_state('a', 1));
  assert((hidlink_uplink_state('a', 1) & 0xFFu) == 'a');
}

static void test_line_rules(void) {
  hidlink_line_t line;
  hidlink_line_init(&line);

  /* CR is ignored, NUL is ignored. */
  hidlink_line_push(&line, 'o');
  hidlink_line_push(&line, 0);
  hidlink_line_push(&line, 'k');
  hidlink_line_push(&line, '\r');
  assert(hidlink_line_push(&line, '\n'));
  assert(strcmp(line.buf, "ok") == 0);

  /* Long input is cut at HIDLINK_LINE_MAX. */
  hidlink_line_init(&line);
  for (size_t i = 0; i < HIDLINK_LINE_MAX + 10; ++i) {
    hidlink_line_push(&line, 'x');
  }
  assert(hidlink_line_push(&line, '\n'));
  assert(strlen(line.buf) == HIDLINK_LINE_MAX);
}

int main(void) {
  test_nibble_round_trip();
  test_downlink_repeated_reports();
  test_uplink();
  test_line_rules();
  puts("all hid_link host tests passed");
  return 0;
}
