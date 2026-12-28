// Two-way USB HID control link PoC: ESP32-S3 side.
//
// The ESP32-S3 emulates a wired Nintendo Switch Pro Controller (USB HID).
//   - It sends text lines to homebrew with the input-report buttons.
//   - It receives text lines from homebrew in the rumble output report.
//
// Expected flow: homebrew sends "ping\n" every 2 seconds. The firmware logs
// the command on UART0 and answers with "pong <hex digit>\n".
//
// Emulation note: the VID/PID/strings are Nintendo's Pro Controller values.
// Use this only with a console that you own, for testing.

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "hid_link.h"
#include "logger.hpp"
#include "switch_pro.hpp"
#include "usb_device.hpp"

using namespace std::chrono_literals;

namespace {

struct OutReport {
  uint8_t id;
  std::vector<uint8_t> data;
};

std::string make_reply(const std::string &command, uint8_t &counter) {
  if (command == "ping") {
    static constexpr char hex[] = "0123456789ABCDEF";
    counter = static_cast<uint8_t>((counter + 1u) & 0x0Fu);
    return std::string("pong ") + hex[counter] + "\n";
  }
  return "ok\n";
}

} // namespace

extern "C" void app_main(void) {
  espp::Logger logger({.tag = "hid_link", .level = espp::Logger::Verbosity::INFO});
  logger.info("starting two-way HID link PoC");

  // The rumble callback runs on the TinyUSB task. It only stores the newest
  // decoded byte; the main loop below does the parsing and logging.
  std::atomic<uint8_t> downlink_byte{0};
  std::atomic<bool> downlink_new{false};

  espp::SwitchPro controller({
      .on_rumble =
          [&](const hid_rp::SwitchRumble &rumble) {
            downlink_byte.store(hidlink_byte_from_levels(rumble.left, rumble.right),
                                std::memory_order_relaxed);
            downlink_new.store(true, std::memory_order_release);
          },
      .log_level = espp::Logger::Verbosity::WARN,
  });

  // Outgoing HID reports come from the TinyUSB task (handshake replies) and
  // from the sender thread (input reports). One queue feeds one sender so
  // write_hid_report() never blocks inside the TinyUSB callback.
  std::deque<OutReport> tx_queue;
  std::mutex tx_mutex;
  std::condition_variable tx_cv;
  auto enqueue = [&](espp::SwitchPro::ReportData rd) {
    {
      std::lock_guard<std::mutex> lock(tx_mutex);
      if (tx_queue.size() < 16) {
        tx_queue.push_back({rd.first, std::move(rd.second)});
      }
    }
    tx_cv.notify_one();
  };

  espp::UsbDevice::Config usb_cfg;
  usb_cfg.vid = espp::SwitchPro::vid;
  usb_cfg.pid = espp::SwitchPro::pid;
  usb_cfg.manufacturer = espp::SwitchPro::manufacturer_name;
  usb_cfg.product = espp::SwitchPro::product_name;
  usb_cfg.bcd_device = espp::SwitchPro::bcd_device;
  usb_cfg.max_power_ma = espp::SwitchPro::max_power_ma;
  usb_cfg.remote_wakeup = espp::SwitchPro::remote_wakeup;
  usb_cfg.log_level = espp::Logger::Verbosity::WARN;
  espp::UsbDevice::HidFunction hid;
  hid.interface_name = "Switch Pro Controller";
  hid.report_descriptor = controller.get_report_descriptor();
  hid.has_out_endpoint = true; // needed to receive rumble output reports
  hid.poll_interval_ms = 8;    // same as a real wired Pro Controller
  hid.on_receive = [&](std::span<const uint8_t> data) {
    if (data.empty()) {
      return;
    }
    if (auto reply = controller.on_hid_report(data[0], data.data(), data.size())) {
      enqueue(std::move(*reply));
    }
  };
  usb_cfg.hid = hid;

  espp::UsbDevice usb(usb_cfg);
  usb.set_mount_callback([&]() {
    if (auto init = controller.on_attach()) {
      enqueue(std::move(*init));
    }
  });

  std::error_code ec;
  if (!usb.initialize(ec)) {
    logger.error("USB device init failed: {}", ec.message());
    return;
  }
  logger.info("USB Pro Controller ready; waiting for the console");

  std::atomic<bool> running{true};
  std::thread sender([&]() {
    while (running.load()) {
      OutReport rep;
      bool have = false;
      {
        std::unique_lock<std::mutex> lock(tx_mutex);
        tx_cv.wait_for(lock, 8ms, [&]() { return !tx_queue.empty() || !running.load(); });
        if (!tx_queue.empty()) {
          rep = std::move(tx_queue.front());
          tx_queue.pop_front();
          have = true;
        }
      }
      if (have) {
        std::error_code send_ec;
        for (int i = 0; i < 20 && !usb.write_hid_report(rep.id, rep.data, send_ec); ++i) {
          std::this_thread::sleep_for(1ms);
        }
      } else if (controller.is_ready()) {
        // Stream the input report so the homebrew sees the button state.
        auto std_report = controller.get_input_report();
        if (!std_report.empty()) {
          std::error_code send_ec;
          usb.write_hid_report(controller.input_report_id(), std_report, send_ec);
        }
      }
    }
  });

  hidlink_line_t line;
  hidlink_line_init(&line);
  hidlink_repeat_t repeat = {0};
  uint8_t pong_counter = 0;

  std::deque<std::string> replies;
  std::string tx;
  size_t tx_pos = 0;
  unsigned tx_ticks = 0;
  bool tx_active = false;

  while (true) {
    // ---- downlink: homebrew -> ESP32 (rumble bytes) ----
    if (downlink_new.exchange(false, std::memory_order_acq_rel)) {
      const uint8_t byte = downlink_byte.load(std::memory_order_relaxed);
      if (hidlink_repeat_accept(&repeat, byte)) {
        if (hidlink_line_push(&line, byte)) {
          const std::string command(line.buf);
          hidlink_line_init(&line);
          logger.info("got command: \"{}\"", command);
          replies.push_back(make_reply(command, pong_counter));
        }
      }
    }

    // ---- uplink: ESP32 -> homebrew (button bits) ----
    if (!tx_active && !replies.empty() && controller.is_ready()) {
      tx = replies.front();
      replies.pop_front();
      tx_pos = 0;
      tx_ticks = 0;
      tx_active = true;
    }

    if (tx_active) {
      if (tx_ticks == 0) {
        const uint16_t state = hidlink_uplink_state(static_cast<uint8_t>(tx[tx_pos]),
                                                    static_cast<uint8_t>(tx_pos & 1u));
        controller.update_input_report([state](espp::SwitchPro::InputReport &r) {
          r.reset();
          r.set_button_a((state >> 0) & 1u);
          r.set_button_b((state >> 1) & 1u);
          r.set_button_x((state >> 2) & 1u);
          r.set_button_y((state >> 3) & 1u);
          r.set_button_l((state >> 4) & 1u);
          r.set_button_r((state >> 5) & 1u);
          r.set_button_zl((state >> 6) & 1u);
          r.set_button_zr((state >> 7) & 1u);
          r.set_button_plus((state >> 8) & 1u);
        });
      }
      tx_ticks++;
      if (tx_ticks >= 5) { // 5 * 10 ms = 50 ms held per character
        tx_ticks = 0;
        tx_pos++;
        if (tx_pos >= tx.size()) {
          tx_active = false;
          controller.update_input_report([](espp::SwitchPro::InputReport &r) { r.reset(); });
        }
      }
    }

    std::this_thread::sleep_for(10ms);
  }
}
