#include "openblt.h"
#include <algorithm>
#include "esphome/core/application.h"
#include "esphome/core/hal.h"
#include "esphome/core/log.h"
#include "microtbx.h"
#include "port.h"
#include "session.h"
#include "xcploader.h"

namespace esphome::openblt {

static const char *const TAG = "openblt";
static const uint32_t PAGE = 2048, CHUNK = 256;
static const uint32_t HELD_BACK = 512;   // OpenBLT writes the first and the last block only at the very end
static const uint8_t TRIES = 3;
static OpenBLTUpdate *link;              // LibMicroBLT has one session, with plain function pointers

// Packets on the wire: length, data, sum of both (BOOT_COM_RS232_CS_TYPE 1).
static uint8_t transmit(tPortXcpPacket const *p) {
  uint8_t sum = p->len;
  for (int i = 0; i < p->len; i++) sum += p->data[i];
  uint8_t c;
  while (link->available()) link->read_byte(&c);   // left over from an answer that came too late
  link->write_byte(p->len);
  link->write_array(p->data, p->len);
  link->write_byte(sum);
  return TBX_OK;
}
static uint8_t receive(tPortXcpPacket *p) {
  static uint16_t n = 0;
  static uint32_t last = 0;
  if (n && millis() - last > 100) n = 0;
  while (link->available()) {
    uint8_t c;
    if (!link->read_byte(&c)) break;
    last = millis();
    if (n == 0) {
      if (c == 0) continue;
      p->len = c;
    } else if (n <= p->len) {
      p->data[n - 1] = c;
    } else {
      n = 0;
      uint8_t sum = p->len;
      for (int i = 0; i < p->len; i++) sum += p->data[i];
      if (sum == c) return TBX_TRUE;
      continue;
    }
    n++;
  }
  delay(1);                              // Wi-Fi keeps running while the library waits
  App.feed_wdt();
  return TBX_FALSE;
}
static uint32_t now_ms() { return millis(); }
static uint8_t no_key(uint8_t, uint8_t const *, uint8_t *, uint8_t *) { return TBX_ERROR; }

static void new_session() {              // forgets the old one without telling the other side
  static const tXcpLoaderSettings SETTINGS = {1000, 2000, 10000, 1000, 50, 2000, 0};
  static const tPort PORT = {now_ms, transmit, receive, no_key};
  PortInit(&PORT);
  SessionInit(XcpLoaderGetProtocol(), &SETTINGS);
}

void OpenBLTUpdate::setup() {
  link = this;
  this->normal_baud_ = this->parent_->get_baud_rate();
  char name[ENTITY_NAME_BUF_SIZE];
  auto title = this->get_name_to(name);
  this->update_info_.title.assign(title.c_str(), title.size());
  this->publish_state();
}
void OpenBLTUpdate::dump_config() {
  ESP_LOGCONFIG(TAG, "OpenBLT update: version %s, %u bytes at 0x%08X", this->update_info_.latest_version.c_str(),
                (unsigned) this->len_, (unsigned) this->address_);
}

void OpenBLTUpdate::set_baud_(uint32_t baud) {
  this->flush();
  this->parent_->set_baud_rate(baud);
  this->parent_->load_settings(false);
}

void OpenBLTUpdate::set_current_version(const std::string &version) {
  if (this->is_active()) return;
  this->recoveries_ = 0;
  auto state = version == this->update_info_.latest_version ? update::UPDATE_STATE_NO_UPDATE
                                                            : update::UPDATE_STATE_AVAILABLE;
  if (state == this->state_ && version == this->update_info_.current_version) return;
  this->update_info_.current_version = version;
  ESP_LOGI(TAG, "The other side runs %s", version.c_str());
  this->state_ = state;
  this->publish_state();
}

void OpenBLTUpdate::perform(bool force) {
  if (this->is_active()) return;
  if (this->state_ == update::UPDATE_STATE_NO_UPDATE && !force) return;
  this->recovering_ = false;
  this->enter_.trigger();
  this->begin_(this->timeout_ms_);
  this->state_ = update::UPDATE_STATE_INSTALLING;
  this->progress_(0);
}
void OpenBLTUpdate::recover() {
  if (this->is_active() || this->recoveries_ >= 2) return;
  this->recovering_ = true;
  this->begin_(10000);                   // longer than the watchdog takes to restart firmware that hangs
}

void OpenBLTUpdate::begin_(uint32_t timeout_ms) {
  this->set_baud_(this->boot_baud_);
  new_session();
  this->tries_ = 0;
  this->shown_ = -1;
  this->begin_at_ = this->started_ = millis();
  this->deadline_ = timeout_ms;
  this->step_ = CONNECT;
}
void OpenBLTUpdate::progress_(float done) {
  int p = (int) (done * 50) * 2;         // in steps of 2 %
  if (p == this->shown_) return;
  this->shown_ = p;
  this->update_info_.has_progress = true;
  this->update_info_.progress = p;
  this->publish_state();
}
void OpenBLTUpdate::again_(const char *what) {
  ESP_LOGW(TAG, "%s failed at %u of %u bytes", what, (unsigned) this->pos_, (unsigned) this->len_);
  if (++this->tries_ >= TRIES) { this->finish_(false); return; }
  new_session();
  this->started_ = millis();
  this->deadline_ = this->timeout_ms_;
  this->step_ = CONNECT;
}
void OpenBLTUpdate::finish_(bool ok) {
  this->set_baud_(this->normal_baud_);
  this->step_ = IDLE;
  this->update_info_.has_progress = false;
  if (ok) {
    // LibMicroBLT does not say whether the last block arrived. The version that is reported next does.
    ESP_LOGI(TAG, "Sent %s in %u s, waiting for it to start", this->update_info_.latest_version.c_str(),
             (unsigned) ((millis() - this->begin_at_) / 1000));
  } else {
    ESP_LOGE(TAG, "Not installed. The old firmware is only still there if nothing was erased yet.");
  }
  // The version that the other side reports next decides what is shown.
  this->state_ = update::UPDATE_STATE_AVAILABLE;
  this->publish_state();
}

void OpenBLTUpdate::loop() {
  uint8_t buf[CHUNK];
  switch (this->step_) {
    case IDLE:
      return;
    case CONNECT:
      if (SessionStart() == TBX_OK) {
        ESP_LOGI(TAG, "Bootloader found, installing %s", this->update_info_.latest_version.c_str());
        if (this->recovering_) { this->recovering_ = false; this->recoveries_++; }
        this->state_ = update::UPDATE_STATE_INSTALLING;
        this->pos_ = 0;
        this->step_ = ERASE;
      } else if (millis() - this->started_ > this->deadline_) {
        if (this->recovering_) {         // it is off or busy, not waiting for firmware
          this->recovering_ = false;
          this->set_baud_(this->normal_baud_);
          this->step_ = IDLE;
          return;
        }
        ESP_LOGW(TAG, "No answer from the bootloader");
        this->finish_(false);
      } else {
        new_session();
      }
      return;
    case ERASE: {                        // the first page first: from here on the old firmware will not start
      uint32_t n = std::min(PAGE, this->len_ - this->pos_);
      if (SessionClearMemory(this->address_ + this->pos_, n) != TBX_OK) { this->again_("Erasing"); return; }
      this->pos_ += n;
      if (this->pos_ >= this->len_) { this->pos_ = 0; this->step_ = WRITE; }
      this->progress_(0.05f * this->pos_ / this->len_);
      return;
    }
    case WRITE: {
      uint32_t n = std::min(CHUNK, this->len_ - this->pos_);
      progmem_memcpy(buf, this->image_ + this->pos_, n);
      if (SessionWriteData(this->address_ + this->pos_, n, buf) != TBX_OK) { this->again_("Writing"); return; }
      this->pos_ += n;
      this->progress_(0.05f + 0.6f * this->pos_ / this->len_);
      if (this->pos_ >= this->len_) { this->pos_ = HELD_BACK; this->step_ = VERIFY; }
      return;
    }
    case VERIFY: {                       // OpenBLT itself checks the blocks it still holds when it writes them
      uint32_t end = (this->len_ - 1) / HELD_BACK * HELD_BACK;
      if (this->pos_ >= end) { this->step_ = START; return; }
      uint32_t n = std::min(CHUNK, end - this->pos_);
      if (SessionReadData(this->address_ + this->pos_, n, buf) != TBX_OK) { this->again_("Reading back"); return; }
      for (uint32_t i = 0; i < n; i++) {
        if (buf[i] != progmem_read_byte(this->image_ + this->pos_ + i)) { this->again_("Verifying"); return; }
      }
      this->pos_ += n;
      this->progress_(0.65f + 0.35f * this->pos_ / this->len_);
      return;
    }
    case START:                          // writes the first block, which makes it valid, and starts the firmware
      SessionStop();
      this->finish_(true);
      return;
  }
}

}  // namespace esphome::openblt
