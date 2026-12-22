#pragma once
#include <string>
#include "esphome/core/automation.h"
#include "esphome/core/component.h"
#include "esphome/components/uart/uart.h"
#include "esphome/components/update/update_entity.h"

namespace esphome::openblt {

class OpenBLTUpdate : public update::UpdateEntity, public Component, public uart::UARTDevice {
 public:
  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::LATE; }

  void perform(bool force) override;
  void check() override { this->publish_state(); }

  void set_image(const uint8_t *data, uint32_t len, uint32_t address, const char *version) {
    this->image_ = data; this->len_ = len; this->address_ = address; this->update_info_.latest_version = version;
  }
  void set_bootloader_baud_rate(uint32_t baud) { this->boot_baud_ = baud; }
  void set_timeout(uint32_t ms) { this->timeout_ms_ = ms; }
  Trigger<> *get_enter_bootloader_trigger() { return &this->enter_; }

  /// While active, nothing else may use the UART.
  bool is_active() const { return this->step_ != IDLE; }
  /// Call this with the version that the other side reports.
  void set_current_version(const std::string &version);
  /// Call this when the other side stays silent: installs the firmware if it is waiting in the bootloader.
  /// At most twice per start of this device, so that firmware that does not run is not written forever.
  void recover();

 protected:
  enum Step : uint8_t { IDLE, CONNECT, ERASE, WRITE, VERIFY, START };
  void begin_(uint32_t timeout_ms);
  void set_baud_(uint32_t baud);
  void again_(const char *what);
  void finish_(bool ok);
  void progress_(float done);

  const uint8_t *image_{nullptr};
  uint32_t len_{0}, address_{0}, boot_baud_{115200}, normal_baud_{0}, timeout_ms_{20000};
  uint32_t pos_{0}, started_{0}, begin_at_{0}, deadline_{0};
  Trigger<> enter_;
  Step step_{IDLE};
  uint8_t tries_{0}, recoveries_{0};
  int shown_{-1};
  bool recovering_{false};
};

}  // namespace esphome::openblt
