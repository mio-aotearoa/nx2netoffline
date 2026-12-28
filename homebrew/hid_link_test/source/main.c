// Two-way USB HID control link PoC: homebrew (Switch / Switch 2) side.
//
// This app talks to the ESP32-S3 that emulates a wired Pro Controller:
//   - It reads bytes from the pad buttons (ESP32 -> homebrew).
//   - It sends characters with vibration values (homebrew -> ESP32).
//
// It sends "ping\n" every 2 seconds and shows the last line it received.
// The pad is used for the link. Press HOME to exit.
//
// Build: libnx for Switch 1 (make), or libounce for Switch 2 (make SWITCH2=1).

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <switch.h>

#include "hid_link.h"

// Send one byte as vibration values: high nibble on the left motor (handle 0),
// low nibble on the right motor (handle 1). Both frequency bands get the same
// amplitude, so either band gives the motor that level.
static Result send_vibration_byte(const HidVibrationDeviceHandle *handles, uint8_t byte) {
  HidVibrationValue vals[2];
  memset(vals, 0, sizeof(vals));

  const float high = hidlink_nibble_to_amp((uint8_t)(byte >> 4));
  const float low = hidlink_nibble_to_amp((uint8_t)(byte & 0x0Fu));

  vals[0].amp_low = high;
  vals[0].freq_low = 160.0f;
  vals[0].amp_high = high;
  vals[0].freq_high = 320.0f;

  vals[1].amp_low = low;
  vals[1].freq_low = 160.0f;
  vals[1].amp_high = low;
  vals[1].freq_high = 320.0f;

  return hidSendVibrationValues(handles, vals, 2);
}

// Read the 9 link buttons (8 data bits + 1 toggle bit) from the pad state.
static uint16_t read_link_state(u64 buttons) {
  uint16_t state = 0;
  if (buttons & HidNpadButton_A) state |= 1u << 0;
  if (buttons & HidNpadButton_B) state |= 1u << 1;
  if (buttons & HidNpadButton_X) state |= 1u << 2;
  if (buttons & HidNpadButton_Y) state |= 1u << 3;
  if (buttons & HidNpadButton_L) state |= 1u << 4;
  if (buttons & HidNpadButton_R) state |= 1u << 5;
  if (buttons & HidNpadButton_ZL) state |= 1u << 6;
  if (buttons & HidNpadButton_ZR) state |= 1u << 7;
  if (buttons & HidNpadButton_Plus) state |= 1u << 8;
  return state;
}

int main(int argc, char **argv) {
  (void)argc;
  (void)argv;

  consoleInit(NULL);

  padConfigureInput(1, HidNpadStyleSet_NpadStandard);
  PadState pad;
  padInitializeDefault(&pad);

  // A wired Pro Controller uses the FullKey style and has two vibration
  // handles: handle 0 = left motor, handle 1 = right motor.
  HidVibrationDeviceHandle vib[2];
  const Result vib_rc = hidInitializeVibrationDevices(vib, 2, HidNpadIdType_No1,
                                                      HidNpadStyleTag_NpadFullKey);
  const bool vib_ok = R_SUCCEEDED(vib_rc);
  bool vib_permitted = false;
  const Result vib_perm_rc = hidIsVibrationPermitted(&vib_permitted);
  Result vib_send_rc = 0;

  hidlink_line_t rx;
  hidlink_line_init(&rx);
  char rx_show[HIDLINK_LINE_MAX + 1];
  rx_show[0] = '\0';
  unsigned rx_chars = 0;

  const char *msg = "ping\n";
  const size_t msg_len = strlen(msg);
  size_t tx_pos = 0;
  unsigned tx_ticks = 0;
  bool tx_active = false;
  unsigned tx_sent = 0;

  unsigned tick = 0;
  const unsigned send_every = 200; // 200 * 10 ms = 2 seconds
  const unsigned hold_ticks = 5;   // 5 * 10 ms = 50 ms per character

  uint16_t last_state = 0;

  while (appletMainLoop()) {
    // ---- uplink: read pad button state (ESP32 -> homebrew) ----
    padUpdate(&pad);
    const uint16_t state = read_link_state(padGetButtons(&pad));
    if (state != last_state) {
      last_state = state;
      if (state != 0) {
        const uint8_t byte = (uint8_t)(state & 0xFFu);
        rx_chars++;
        if (hidlink_line_push(&rx, byte)) {
          strncpy(rx_show, rx.buf, HIDLINK_LINE_MAX);
          rx_show[HIDLINK_LINE_MAX] = '\0';
          hidlink_line_init(&rx);
        }
      }
    }

    // ---- downlink: send the test line by vibration (homebrew -> ESP32) ----
    if (!tx_active && vib_ok && (tick % send_every) == 0) {
      tx_active = true;
      tx_pos = 0;
      tx_ticks = 0;
    }

    if (tx_active) {
      if (tx_ticks == 0) {
        vib_send_rc = send_vibration_byte(vib, (uint8_t)msg[tx_pos]);
      }
      tx_ticks++;
      if (tx_ticks >= hold_ticks) {
        tx_ticks = 0;
        tx_pos++;
        if (tx_pos >= msg_len) {
          tx_active = false;
          vib_send_rc = send_vibration_byte(vib, 0); // stop vibration
          tx_sent++;
        }
      }
    }

    // ---- draw ----
    if ((tick % 5) == 0) {
      consoleClear();
      printf("hid_link PoC (two-way USB HID)\n\n");
      printf("vibration init : 0x%x %s\n", vib_rc, vib_ok ? "(ok)" : "(FAILED)");
      printf("vibration on   : %s (rc 0x%x)\n",
             vib_permitted ? "yes" : "NO - enable it in System Settings", vib_perm_rc);
      printf("last send rc   : 0x%x\n", vib_send_rc);
      printf("sent \"ping\"    : %u time(s)\n\n", tx_sent);
      printf("RX bytes       : %u\n", rx_chars);
      printf("last line      : %s\n\n", rx_show);
      printf("The pad is used for the link.\n");
      printf("Press HOME to exit.\n");
      consoleUpdate(NULL);
    }

    tick++;
    svcSleepThread(10000000ULL); // 10 ms
  }

  if (vib_ok) {
    send_vibration_byte(vib, 0);
  }
  consoleExit(NULL);
  return 0;
}
