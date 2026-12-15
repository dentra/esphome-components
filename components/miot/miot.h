#pragma once

#include <functional>
#include <vector>
#include <cinttypes>

#include "esphome/core/component.h"
#include "esphome/components/ble_device_base/ble_device.h"
#include "esphome/components/sensor/sensor.h"

#include "miot_spec.h"
#include "miot_object.h"
#include "miot_utils.h"

#ifndef ESP_BD_ADDR_STR
#define ESP_BD_ADDR_STR "%02x:%02x:%02x:%02x:%02x:%02x"
#endif

namespace esphome {
namespace miot {

#define MIOT_ADDR_STR ESP_BD_ADDR_STR
#define MIOT_ADDR_HEX_REVERSE(addr) addr[5], addr[4], addr[3], addr[2], addr[1], addr[0]

#define _MIOT_LOG(log_fn, tag, format, mac_addr, ...) log_fn(tag, "%12" PRIX64 " " format, mac_addr, ##__VA_ARGS__)
#define MIOT_LOGV(tag, format, mac_addr, ...) _MIOT_LOG(ESP_LOGV, tag, format, mac_addr, ##__VA_ARGS__)
#define MIOT_LOGD(tag, format, mac_addr, ...) _MIOT_LOG(ESP_LOGD, tag, format, mac_addr, ##__VA_ARGS__)
#define MIOT_LOGW(tag, format, mac_addr, ...) _MIOT_LOG(ESP_LOGW, tag, format, mac_addr, ##__VA_ARGS__)

using bindkey_t = uint8_t[16];

struct MiBeacon {
  MiBeacon() {}
  MiBeacon(const RawMiBeaconHeader *hdr)
      : frame_control(hdr->frame_control), product_id(hdr->product_id), frame_counter(hdr->frame_counter) {}
  FrameControl frame_control{};
  uint16_t product_id{};
  uint8_t frame_counter{};
  uint64_t mac_address{};
  Capability capability{};
  IOCapability io_capability{};
  BLEObject object{};
  uint32_t random_number{};
  uint32_t message_integrity_check{};
  uint8_t version() const { return frame_control.version; }
  bool has_object() const { return frame_control.object_include; }
  bool has_address() const { return frame_control.mac_include; }
  bool has_capability() const { return frame_control.capability_include; }
  bool has_io_capability() const { return has_capability() && capability.io; }
  bool is_mesh() const { return frame_control.mesh; }
  bool is_registered() const { return frame_control.registered; }
  bool is_encrypted() const { return frame_control.is_encrypted; }
};

class MiotListener;

class MiBeaconTracker : public ble_device_base::ESPBTDeviceListener, public Component {
 public:
  bool parse_device(const ble_device_base::ESPBTDevice &device) override;
  void register_listener(MiotListener *listener) { this->listeners_.push_back(listener); }

 protected:
  std::vector<MiotListener *> listeners_{};

  bool parse_mibeacon_(const ble_device_base::ESPBTDevice &device, const std::vector<uint8_t> &data) const;
};

class MiotListener {
 public:
  const uint64_t &get_address() const { return this->address_; }
  void set_address(uint64_t address) { this->address_ = address; };

  const uint8_t *get_bindkey() const { return this->bindkey_; }
  void set_bindkey(const bindkey_t bindkey) { memcpy(this->bindkey_, bindkey, sizeof(bindkey_t)); }
  bool has_bindkey() const;

  uint16_t get_product_id() const { return this->product_id_; }

  virtual bool process_mibeacon(const MiBeacon &mib);

 protected:
  uint64_t address_{};
  bindkey_t bindkey_{};
  uint8_t frame_counter_{};
  uint16_t product_id_{};

  bool process_unhandled_(const miot::BLEObject &obj);
  virtual bool process_object_(const BLEObject &obj) = 0;
};

class MiotComponent : public Component, public MiotListener {
 public:
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_battery_level(sensor::Sensor *battery_level) { this->battery_level_ = battery_level; }
  void set_battery_voltage(sensor::Sensor *battery_voltage) { this->battery_voltage_ = battery_voltage; }

 protected:
  sensor::Sensor *battery_level_{};
  sensor::Sensor *battery_voltage_{};

  void dump_config_(const char *TAG, const char *product_code) const;

  bool process_default_(const miot::BLEObject &obj);
  void publish_battery_level_(const optional<uint8_t> &battery_level);
};

}  // namespace miot
}  // namespace esphome
