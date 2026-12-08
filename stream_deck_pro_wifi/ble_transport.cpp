#include "ble_transport.h"
#include "ui_lvgl.h"
#include "inputs.h"

#define HAS_NIMBLE 1
#include <NimBLEDevice.h>
#if __has_include(<NimBLEConnInfo.h>)
  #define NIMBLE_V2 1
#endif
#if __has_include(<NimBLEHIDDevice.h>)
  #define HAS_NIMBLE_HID 1
  #include <NimBLEHIDDevice.h>
#endif

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace {

constexpr const char* BLE_DEVICE_NAME  = "StreamDeckProS3";
constexpr const char* NUS_SERVICE_UUID = "6E400001-B5A3-F393-E0A9-E50E24DCCA9E";
constexpr const char* NUS_RX_UUID      = "6E400002-B5A3-F393-E0A9-E50E24DCCA9E";
constexpr const char* NUS_TX_UUID      = "6E400003-B5A3-F393-E0A9-E50E24DCCA9E";

BLEServer* ble_server = nullptr;
BLECharacteristic* tx_char = nullptr;
#if defined(HAS_NIMBLE_HID)
NimBLEHIDDevice* hid_device = nullptr;
NimBLECharacteristic* hid_input = nullptr;
const uint8_t HID_REPORT_MAP[] = {
    0x05, 0x0C,       // Usage Page (Consumer)
    0x09, 0x01,       // Usage (Consumer Control)
    0xA1, 0x01,       // Collection (Application)
    0x85, 0x01,       //   Report ID (1)
    0x15, 0x00,       //   Logical Minimum (0)
    0x26, 0xFF, 0x03, //   Logical Maximum (0x03FF)
    0x19, 0x00,       //   Usage Minimum (0)
    0x2A, 0xFF, 0x03, //   Usage Maximum (0x03FF)
    0x75, 0x10,       //   Report Size (16)
    0x95, 0x01,       //   Report Count (1)
    0x81, 0x00,       //   Input (Data, Array, Abs)
    0xC0              // End Collection
};
#endif

volatile bool ble_connected = false;
bool need_hello = false;

SemaphoreHandle_t rx_mutex = nullptr;
String pending_rx;
bool rx_overflowed = false;
uint32_t last_overflow_log_ms = 0;

class DeckServerCallbacks : public BLEServerCallbacks {
#if defined(NIMBLE_V2)
    void onConnect(BLEServer*, NimBLEConnInfo&) override {
#else
    void onConnect(BLEServer*) override {
#endif
        ble_connected = true;
        need_hello = true;
        Serial.println("[BLE] Central connected");
    }

#if defined(NIMBLE_V2)
    void onDisconnect(BLEServer* server, NimBLEConnInfo&, int) override {
#else
    void onDisconnect(BLEServer* server) override {
#endif
        ble_connected = false;
        Serial.println("[BLE] Central disconnected, restarting advertising");
        server->startAdvertising();
    }
};

class DeckRxCallbacks : public BLECharacteristicCallbacks {
#if defined(NIMBLE_V2)
    void onWrite(BLECharacteristic* pChar, NimBLEConnInfo&) override {
#else
    void onWrite(BLECharacteristic* pChar) override {
#endif
        String val = String(pChar->getValue().c_str());
        if (val.length() == 0) return;

        if (rx_mutex && xSemaphoreTake(rx_mutex, pdMS_TO_TICKS(20)) == pdTRUE) {
            if (pending_rx.length() + val.length() > BLE_RX_MAX_BYTES) {
                pending_rx = "";
                rx_overflowed = true;
            } else {
                pending_rx += val;
            }
            xSemaphoreGive(rx_mutex);
        }
    }
};

} // namespace

void ble_transport_init(DeckState&) {
    rx_mutex = xSemaphoreCreateMutex();

    BLEDevice::init(BLE_DEVICE_NAME);
    BLEDevice::setMTU(256);
#if defined(HAS_NIMBLE)
    // Enable bonding so macOS System Settings -> Bluetooth pairs and stays connected
    BLEDevice::setSecurityAuth(true, false, true);
#endif

    ble_server = BLEDevice::createServer();
    ble_server->setCallbacks(new DeckServerCallbacks());

#if defined(HAS_NIMBLE_HID)
    hid_device = new NimBLEHIDDevice(ble_server);
    hid_device->setManufacturer("DIY");
    hid_device->setPnp(0x02, 0xe502, 0xa111, 0x0210);
    hid_device->setHidInfo(0x00, 0x01);
    hid_device->setReportMap(const_cast<uint8_t*>(HID_REPORT_MAP), sizeof(HID_REPORT_MAP));
#if defined(NIMBLE_V2)
    hid_input = hid_device->getInputReport(1);
#else
    hid_input = hid_device->inputReport(1);
#endif
    hid_device->startServices();
#endif

    BLEService* service = ble_server->createService(NUS_SERVICE_UUID);

#if defined(HAS_NIMBLE)
    tx_char = service->createCharacteristic(NUS_TX_UUID, NIMBLE_PROPERTY::NOTIFY);
    BLECharacteristic* rx_char = service->createCharacteristic(
        NUS_RX_UUID,
        NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR
    );
#else
    tx_char = service->createCharacteristic(NUS_TX_UUID, BLECharacteristic::PROPERTY_NOTIFY);
    tx_char->addDescriptor(new BLE2902());
    BLECharacteristic* rx_char = service->createCharacteristic(
        NUS_RX_UUID,
        BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR
    );
#endif

    rx_char->setCallbacks(new DeckRxCallbacks());
    service->start();

    BLEAdvertising* advertising = BLEDevice::getAdvertising();
#if defined(HAS_NIMBLE_HID)
    // Keep primary adv packet <= 31 bytes: 16-bit HID UUID + Appearance in primary,
    // full name + 128-bit NUS UUID in scan response.
#if defined(NIMBLE_V2)
    advertising->setAppearance(0x03C1);
    advertising->addServiceUUID(hid_device->getHidService()->getUUID());
    advertising->setName(BLE_DEVICE_NAME);
    advertising->enableScanResponse(true);
    NimBLEAdvertisementData scan_resp;
    scan_resp.setCompleteServices(NimBLEUUID(NUS_SERVICE_UUID));
    advertising->setScanResponseData(scan_resp);
#else
    advertising->setAppearance(HID_KEYBOARD);
    advertising->addServiceUUID(hid_device->hidService()->getUUID());
    advertising->setScanResponse(true);
#endif
#else
    advertising->addServiceUUID(NUS_SERVICE_UUID);
#if defined(NIMBLE_V2)
    advertising->setName(BLE_DEVICE_NAME);
    advertising->enableScanResponse(true);
#else
    advertising->setScanResponse(true);
#endif
#endif
    bool adv_ok = BLEDevice::startAdvertising();
    Serial.printf("[BLE] Advertising as %s (started=%d)\n", BLE_DEVICE_NAME, adv_ok ? 1 : 0);
}

void ble_transport_loop(DeckState& state, NvsDirtyState& dirty, const DeviceHooks& hooks) {
    uint32_t now_ms = millis();
    device_sync_connection_flags(state, ble_connected, now_ms, hooks);

    if (ble_connected && need_hello) {
        need_hello = false;
        ble_transport_send(build_hello_json("stream-deck-pro-s3", FW_VERSION, ESP.getFreeHeap()));
    }

    String lines;
    bool overflowed = false;
    if (rx_mutex && xSemaphoreTake(rx_mutex, 0) == pdTRUE) {
        if (rx_overflowed) {
            overflowed = true;
            rx_overflowed = false;
        }
        int nl = pending_rx.lastIndexOf('\n');
        if (nl >= 0) {
            lines = pending_rx.substring(0, nl + 1);
            pending_rx = pending_rx.substring(nl + 1);
        }
        xSemaphoreGive(rx_mutex);
    }

    if (overflowed && static_cast<uint32_t>(now_ms - last_overflow_log_ms) >= 5000) {
        last_overflow_log_ms = now_ms;
        Serial.println("[log][BLE] RX buffer overflow (>2048B); cleared");
    }

    int start = 0;
    while (start < static_cast<int>(lines.length())) {
        int end = lines.indexOf('\n', start);
        if (end < 0) end = lines.length();
        String msg = lines.substring(start, end);
        msg.trim();
        start = end + 1;
        if (msg.length() == 0) continue;

        handle_inbound(
            state,
            dirty,
            reinterpret_cast<const uint8_t*>(msg.c_str()),
            msg.length(),
            InboundSource::Ble,
            now_ms,
            hooks
        );
    }
}

bool ble_transport_is_connected() {
    return ble_connected;
}

bool ble_transport_send(const String& json) {
    if (!ble_connected || !tx_char) return false;
    String framed = json + "\n";
    const size_t chunk_sz = 180;
    for (size_t i = 0; i < framed.length(); i += chunk_sz) {
        size_t len = min(chunk_sz, framed.length() - i);
        tx_char->setValue(reinterpret_cast<const uint8_t*>(framed.c_str() + i), len);
        tx_char->notify();
    }
    return true;
}

void ble_hid_send_consumer(uint16_t usage) {
#if defined(HAS_NIMBLE_HID)
    if (!ble_connected || !hid_input) return;
    uint8_t down[2] = { static_cast<uint8_t>(usage & 0xFF), static_cast<uint8_t>((usage >> 8) & 0xFF) };
    uint8_t up[2]   = { 0, 0 };
    hid_input->setValue(down, sizeof(down));
    hid_input->notify();
    delay(8);
    hid_input->setValue(up, sizeof(up));
    hid_input->notify();
#else
    (void)usage;
#endif
}
