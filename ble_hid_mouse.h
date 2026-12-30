#pragma once

// M5Stack Arduino ESP32 3.3.10 (NimBLE), one host at a time.
// Standard 3-button relative mouse: buttons, dx, dy, wheel. Report ID 1.

#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEHIDDevice.h>
#include <BLESecurity.h>
#include <BLEServer.h>
#include <atomic>
#include <host/ble_gatt.h>
#include <host/ble_hs_mbuf.h>
#include <services/gap/ble_svc_gap.h>

static constexpr uint8_t kMouseReportId = 1;
static constexpr uint8_t kMouseBtnLeft = 0x01;
static constexpr uint8_t kMouseBtnRight = 0x02;
static constexpr uint8_t kMouseBtnMiddle = 0x04;

// Report protocol only. ID 1 lives in the Report Reference, not in the payload.
static constexpr uint8_t kMouseReportMap[] = {
    0x05, 0x01,        // Usage Page (Generic Desktop)
    0x09, 0x02,        // Usage (Mouse)
    0xA1, 0x01,        // Collection (Application)
    0x85, kMouseReportId,
    0x09, 0x01,        //   Usage (Pointer)
    0xA1, 0x00,        //   Collection (Physical)
    0x05, 0x09,        //     Usage Page (Button)
    0x19, 0x01,        //     Usage Minimum (1)
    0x29, 0x03,        //     Usage Maximum (3)
    0x15, 0x00,        //     Logical Minimum (0)
    0x25, 0x01,        //     Logical Maximum (1)
    0x95, 0x03,        //     Report Count (3)
    0x75, 0x01,        //     Report Size (1)
    0x81, 0x02,        //     Input (Data,Var,Abs)
    0x95, 0x01,        //     Report Count (1)
    0x75, 0x05,        //     Report Size (5)
    0x81, 0x01,        //     Input (Const) padding
    0x05, 0x01,        //     Usage Page (Generic Desktop)
    0x09, 0x30,        //     Usage (X)
    0x09, 0x31,        //     Usage (Y)
    0x09, 0x38,        //     Usage (Wheel)
    0x15, 0x81,        //     Logical Minimum (-127)
    0x25, 0x7F,        //     Logical Maximum (127)
    0x75, 0x08,        //     Report Size (8)
    0x95, 0x03,        //     Report Count (3)
    0x81, 0x06,        //     Input (Data,Var,Rel)
    0xC0,              //   End Collection
    0xC0               // End Collection
};

namespace ble_mouse_detail {

struct Report {
  uint8_t data[4];

  static constexpr uint8_t axis(int8_t value) {
    return static_cast<uint8_t>(value == -128 ? -127 : value);
  }

  constexpr Report(uint8_t buttons = 0, int8_t dx = 0, int8_t dy = 0, int8_t wheel = 0)
      : data{static_cast<uint8_t>(buttons & 0x07), axis(dx), axis(dy), axis(wheel)} {}
};

struct Link {
  uint16_t handle = BLE_HS_CONN_HANDLE_NONE;
  uint32_t connectedAt = 0;
  uint32_t generation = 0;
  bool encrypted = false;
  bool authFailed = false;
  bool subscribed = false;
  bool batterySubscribed = false;
  bool ready = false;
  uint8_t buttons = 0;

  constexpr bool connected() const { return handle != BLE_HS_CONN_HANDLE_NONE; }
  constexpr bool canNotify() const { return connected() && encrypted && subscribed; }
  constexpr bool shouldDisconnect(uint32_t now) const {
    return connected() && !encrypted && (authFailed || now - connectedAt >= 30000);
  }

  constexpr void reset(uint16_t id = BLE_HS_CONN_HANDLE_NONE, uint32_t now = 0) {
    *this = Link{id, now, generation + 1};
  }

  constexpr void invalidateReport() {
    ++generation;
    ready = false;
    buttons = 0;
  }

  constexpr void authenticate(bool ok) {
    encrypted = ok;
    authFailed = !ok;
    if (!ok) invalidateReport();
  }

  constexpr void subscribe(bool enabled) {
    subscribed = enabled;
    if (!enabled) invalidateReport();
  }

  // A disconnect or CCCD change can race with the call into NimBLE.
  constexpr void queued(uint32_t sentGeneration, uint8_t mask) {
    if (generation == sentGeneration && canNotify()) {
      ready = true;
      buttons = mask;
    }
  }
};

}  // namespace ble_mouse_detail

class BleHidMouse : private BLEServerCallbacks,
                    private BLESecurityCallbacks,
                    private BLECharacteristicCallbacks {
  using Link = ble_mouse_detail::Link;
  using Report = ble_mouse_detail::Report;

 public:
  void begin(const char* deviceName) {
    if (server_ || !BLEDevice::init(deviceName)) return;

    // Just Works with bonding. BLEServer initiates security on every connection.
    BLESecurity::setCapability(ESP_IO_CAP_NONE);
    BLESecurity::setInitEncryptionKey();
    BLESecurity::setRespEncryptionKey();
    BLESecurity::setAuthenticationMode(true, false, true);
    BLESecurity::setForceAuthentication(true);
    BLEDevice::setSecurityCallbacks(this);

    server_ = BLEDevice::createServer();
    if (!server_) return;
    server_->setCallbacks(this);

    hid_ = new BLEHIDDevice(server_);
    hid_->manufacturer()->setValue("M5Stack");
    // 3.3.10 pnp() writes the high byte first; PnP ID fields are little-endian.
    hid_->pnp(0x02, __builtin_bswap16(0x303A), __builtin_bswap16(0xC160), __builtin_bswap16(0x0100));
    hid_->hidInfo(0x00, 0x02);
    hid_->reportMap(const_cast<uint8_t*>(kMouseReportMap), sizeof(kMouseReportMap));
    input_ = hid_->inputReport(kMouseReportId);
    const Report neutral;
    input_->setValue(neutral.data, sizeof(neutral.data));
    input_->setCallbacks(this);
    battery_ = hid_->batteryService()->getCharacteristic(BLEUUID(uint16_t(0x2A19)));
    if (battery_) battery_->setCallbacks(this);
    hid_->setBatteryLevel(batteryLevel_.load());
    hid_->startServices();
    if (!server_->isStarted()) return;
    ble_svc_gap_device_appearance_set(HID_MOUSE);

    // Flags + appearance + preferred interval + 16-bit HID UUID = 17 bytes.
    // NimBLE moves the full 19-byte name to the scan response (31-byte limit).
    advertising_ = BLEDevice::getAdvertising();
    if (!advertising_) return;
    advertising_->setName(deviceName);
    advertising_->setAppearance(HID_MOUSE);
    advertising_->addServiceUUID(hid_->hidService()->getUUID());
    advertising_->setScanResponse(true);
    advertising_->setMinPreferred(0x06);
    advertising_->setMaxPreferred(0x12);
    restartAdvertising();
  }

  bool isConnected() const { return snapshot().connected(); }
  bool isReady() const { return snapshot().ready; }
  bool isAdvertising() const {
    return advertising_ && !isConnected() && advertising_->isAdvertising();
  }

  // Call from loop(), including during calibration. Never restart advertising
  // inside onDisconnect: the core still has to reset its security state there.
  void update() {
    if (!advertising_) return;
    const Link state = snapshot();
    if (state.connected()) wasInactive_ = false;
    if (state.ready) return;
    const uint32_t now = millis();
    if (state.canNotify()) {
      // Drop pre-pairing input. Synchronize with a release before accepting
      // gestures, including after a bonded host restores its CCCD from NVS.
      if (now - lastSyncMs_ >= 10) {
        lastSyncMs_ = now;
        sendReport(state, Report{});
      }
      return;
    }
    if (now - lastCheckMs_ < 250) return;
    lastCheckMs_ = now;
    if (state.shouldDisconnect(now)) {
      server_->disconnect(state.handle);
    } else if (!state.connected()) {
      // Confirm inactivity twice: the controller stops advertising just before
      // the host task delivers onConnect. Also retries a failed start().
      if (advertising_->isAdvertising()) {
        wasInactive_ = false;
      } else if (wasInactive_) {
        restartAdvertising();
      } else {
        wasInactive_ = true;
      }
    }
  }

  void setBatteryLevel(uint8_t level) {
    if (level > 100) level = 100;
    if (batteryLevel_.exchange(level) == level || !battery_) return;
    const Link state = snapshot();
    if (state.encrypted && state.batterySubscribed) {
      notify(state.handle, battery_, &level, 1);
    }
  }

  void send(uint8_t buttons, int8_t dx, int8_t dy, int8_t wheel) {
    const Link state = snapshot();
    if (state.ready) sendReport(state, Report{buttons, dx, dy, wheel});
  }

  void sendButtons(uint8_t buttons) { send(buttons, 0, 0, 0); }

  uint8_t buttons() const { return snapshot().buttons; }

  void restartAdvertising() {
    if (advertising_ && !isConnected() && !advertising_->isAdvertising()) {
      wasInactive_ = !advertising_->start();
    }
  }

 private:
  // The host task and Arduino loop run on different cores. Only copy or
  // modify plain state under the spinlock; no BLE calls, allocation or I/O.
  Link snapshot() const {
    portENTER_CRITICAL(&mux_);
    const Link state = link_;
    portEXIT_CRITICAL(&mux_);
    return state;
  }

  static bool notify(uint16_t handle, BLECharacteristic* chr, const uint8_t* data, uint16_t len) {
    // BLECharacteristic::notify() returns void and iterates a subscription
    // vector mutated by the host task. Target the subscribed handle directly;
    // NimBLE consumes the mbuf even on error. A null mbuf must not be sent.
    os_mbuf* packet = ble_hs_mbuf_from_flat(data, len);
    return packet && ble_gatts_notify_custom(handle, chr->getHandle(), packet) == 0;
  }

  void sendReport(const Link& state, const Report& report) {
    if (!notify(state.handle, input_, report.data, sizeof(report.data))) return;
    portENTER_CRITICAL(&mux_);
    link_.queued(state.generation, report.data[0]);
    portEXIT_CRITICAL(&mux_);
  }

  void onConnect(BLEServer*, ble_gap_conn_desc* desc) override {
    const uint32_t now = millis();
    portENTER_CRITICAL(&mux_);
    link_.reset(desc->conn_handle, now);
    link_.encrypted = desc->sec_state.encrypted;
    portEXIT_CRITICAL(&mux_);
  }

  void onDisconnect(BLEServer*, ble_gap_conn_desc* desc) override {
    portENTER_CRITICAL(&mux_);
    if (desc->conn_handle == link_.handle) link_.reset();
    portEXIT_CRITICAL(&mux_);
  }

  void onAuthenticationComplete(ble_gap_conn_desc* desc) override {
    portENTER_CRITICAL(&mux_);
    if (desc && desc->conn_handle == link_.handle) link_.authenticate(desc->sec_state.encrypted);
    portEXIT_CRITICAL(&mux_);
  }

  void onSubscribe(BLECharacteristic* chr, ble_gap_conn_desc* desc, uint16_t cccd) override {
    const bool enabled = (cccd & 1) != 0;
    portENTER_CRITICAL(&mux_);
    if (desc->conn_handle == link_.handle) {
      if (desc->sec_state.encrypted) link_.authenticate(true);
      if (chr == input_) link_.subscribe(enabled);
      if (chr == battery_) link_.batterySubscribed = enabled;
    }
    portEXIT_CRITICAL(&mux_);
  }

  // Only the GATT task writes readable values after startup. A read must
  // never replay relative motion or expose buttons from a previous session.
  void onRead(BLECharacteristic* chr, ble_gap_conn_desc* desc) override {
    if (chr == input_) {
      const Link state = snapshot();
      const Report report(desc->conn_handle == state.handle && desc->sec_state.encrypted ? state.buttons : 0);
      chr->setValue(report.data, sizeof(report.data));
    } else if (chr == battery_) {
      const uint8_t level = batteryLevel_.load();
      chr->setValue(&level, 1);
    }
  }

  // The default security callbacks print to USB from the BLE task.
  bool onSecurityRequest() override { return true; }
  uint32_t onPassKeyRequest() override { return 0; }
  void onPassKeyNotify(uint32_t) override {}
  bool onConfirmPIN(uint32_t) override { return false; }  // No numeric comparison UI.
  bool onAuthorizationRequest(uint16_t, uint16_t, bool) override { return false; }

  BLEHIDDevice* hid_ = nullptr;
  BLECharacteristic* input_ = nullptr;
  BLECharacteristic* battery_ = nullptr;
  BLEServer* server_ = nullptr;
  BLEAdvertising* advertising_ = nullptr;
  mutable portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
  Link link_;
  std::atomic<uint8_t> batteryLevel_{100};
  uint32_t lastCheckMs_ = 0;
  uint32_t lastSyncMs_ = 0;
  bool wasInactive_ = false;
};
