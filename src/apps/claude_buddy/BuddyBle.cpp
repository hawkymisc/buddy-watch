// SPDX-License-Identifier: MIT
// Copyright 2026 Anthropic, PBC. (adapted from anthropics/claude-desktop-buddy ble_bridge.cpp)
// StopWatch port changes copyright (c) 2026 buddy-watch contributors

#include "apps/BuddyBle.h"

#include <Arduino.h>
#include <BLE2902.h>
#include <BLEDevice.h>
#include <BLESecurity.h>
#include <BLEServer.h>
#include <BLEUtils.h>

#include <cstring>

namespace buddy_ble {
namespace {

constexpr char kServiceUuid[] = "6e400001-b5a3-f393-e0a9-e50e24dcca9e";
constexpr char kRxUuid[] = "6e400002-b5a3-f393-e0a9-e50e24dcca9e";
constexpr char kTxUuid[] = "6e400003-b5a3-f393-e0a9-e50e24dcca9e";

// Turn events can reach 4 KB; leave room for a snapshot queued behind one.
constexpr size_t kRxCapacity = 8192;
uint8_t rxBuf[kRxCapacity];
volatile size_t rxHead = 0;
volatile size_t rxTail = 0;
volatile uint32_t rxDropped = 0;

BLEServer* server = nullptr;
BLECharacteristic* txChar = nullptr;
volatile bool isConnected = false;
volatile bool isSecure = false;
volatile uint32_t currentPasskey = 0;
volatile uint16_t mtu = 23;

void rxPush(const uint8_t* p, size_t n) {
  for (size_t i = 0; i < n; i++) {
    const size_t next = (rxHead + 1) % kRxCapacity;
    if (next == rxTail) {
      rxDropped++;
      return;
    }
    rxBuf[rxHead] = p[i];
    rxHead = next;
  }
}

class RxCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* c) override {
    // Arduino core 2.x returns std::string, 3.x returns String; both expose
    // c_str()/length().
    const auto v = c->getValue();
    if (v.length() > 0) {
      rxPush(reinterpret_cast<const uint8_t*>(v.c_str()), v.length());
    }
  }
};

class ServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer*, esp_ble_gatts_cb_param_t* param) override {
    isConnected = true;
    Serial.println("BUDDY ble connected");
    // Start MITM link encryption ourselves: Arduino core 3.x removed
    // BLEDevice::setEncryptionLevel(), which used to make BLEServer do this.
    // Failure is fail-closed (characteristics stay encrypted-only), but log it.
    const esp_err_t err =
        esp_ble_set_encryption(param->connect.remote_bda, ESP_BLE_SEC_ENCRYPT_MITM);
    if (err != ESP_OK) {
      Serial.printf("BUDDY ble set_encryption err=%d\n", static_cast<int>(err));
    }
  }
  void onDisconnect(BLEServer*) override {
    isConnected = false;
    isSecure = false;
    currentPasskey = 0;
    mtu = 23;
    Serial.println("BUDDY ble disconnected");
    BLEDevice::startAdvertising();
  }
  void onMtuChanged(BLEServer*, esp_ble_gatts_cb_param_t* param) override {
    mtu = param->mtu.mtu;
    Serial.printf("BUDDY ble mtu=%u\n", mtu);
  }
};

// LE Secure Connections, passkey entry: the watch is DisplayOnly, the desktop
// types the 6-digit key. The app polls passkey() to render it.
class SecCallbacks : public BLESecurityCallbacks {
  uint32_t onPassKeyRequest() override { return 0; }
  bool onConfirmPIN(uint32_t) override { return false; }
  bool onSecurityRequest() override { return true; }
  void onPassKeyNotify(uint32_t pk) override {
    currentPasskey = pk;
    Serial.printf("BUDDY ble passkey=%06lu\n", static_cast<unsigned long>(pk));
  }
  void onAuthenticationComplete(esp_ble_auth_cmpl_t cmpl) override {
    currentPasskey = 0;
    isSecure = cmpl.success;
    Serial.printf("BUDDY ble auth=%s\n", cmpl.success ? "ok" : "fail");
    if (!cmpl.success && server) server->disconnect(server->getConnId());
  }
};

}  // namespace

void attach(void* bleServer) {
  auto* srv = static_cast<BLEServer*>(bleServer);
  BLEService* svc = srv->createService(BLEUUID(kServiceUuid), 8);

  txChar = svc->createCharacteristic(kTxUuid, BLECharacteristic::PROPERTY_NOTIFY);
  txChar->setAccessPermissions(ESP_GATT_PERM_READ_ENCRYPTED);
  auto* cccd = new BLE2902();
  cccd->setAccessPermissions(ESP_GATT_PERM_READ_ENCRYPTED |
                             ESP_GATT_PERM_WRITE_ENCRYPTED);
  txChar->addDescriptor(cccd);

  BLECharacteristic* rxChar = svc->createCharacteristic(
      kRxUuid, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  rxChar->setAccessPermissions(ESP_GATT_PERM_WRITE_ENCRYPTED);
  rxChar->setCallbacks(new RxCallbacks());

  svc->start();
  // Link encryption (not MITM) is the bar in co-hosted mode; report it as
  // "secure" once data flows over an encrypted link.
  isSecure = true;
  Serial.println("BUDDY nus attached");
}

void noteLink(bool connected) {
  isConnected = connected;
  if (!connected) mtu = 23;
  Serial.printf("BUDDY ble link=%d\n", connected ? 1 : 0);
}

void noteMtu(uint16_t value) {
  mtu = value;
  Serial.printf("BUDDY ble mtu=%u\n", mtu);
}

void begin(const char* deviceName) {
  BLEDevice::init(deviceName);
  BLEDevice::setMTU(517);
  BLEDevice::setSecurityCallbacks(new SecCallbacks());

  server = BLEDevice::createServer();
  server->setCallbacks(new ServerCallbacks());

  BLEService* svc = server->createService(kServiceUuid);

  txChar = svc->createCharacteristic(kTxUuid, BLECharacteristic::PROPERTY_NOTIFY);
  txChar->setAccessPermissions(ESP_GATT_PERM_READ_ENCRYPTED);
  auto* cccd = new BLE2902();
  cccd->setAccessPermissions(ESP_GATT_PERM_READ_ENCRYPTED |
                             ESP_GATT_PERM_WRITE_ENCRYPTED);
  txChar->addDescriptor(cccd);

  BLECharacteristic* rxChar = svc->createCharacteristic(
      kRxUuid, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_WRITE_NR);
  rxChar->setAccessPermissions(ESP_GATT_PERM_WRITE_ENCRYPTED);
  rxChar->setCallbacks(new RxCallbacks());

  svc->start();

  auto* sec = new BLESecurity();
  sec->setAuthenticationMode(ESP_LE_AUTH_REQ_SC_MITM_BOND);
  sec->setCapability(ESP_IO_CAP_OUT);
  sec->setKeySize(16);
  sec->setInitEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);
  sec->setRespEncryptionKey(ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK);

  BLEAdvertising* adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(kServiceUuid);
  adv->setScanResponse(true);
  adv->setMinPreferred(0x06);
  adv->setMaxPreferred(0x12);
  BLEDevice::startAdvertising();
  Serial.printf("BUDDY ble advertising name=%s\n", deviceName);
}

bool connected() { return isConnected; }
bool secure() { return isSecure; }
uint32_t passkey() { return currentPasskey; }

void clearBonds() {
  int n = esp_ble_get_bond_device_num();
  if (n <= 0) {
    Serial.println("BUDDY ble no bonds to clear");
    return;
  }
  auto* list = static_cast<esp_ble_bond_dev_t*>(malloc(n * sizeof(esp_ble_bond_dev_t)));
  if (!list) {
    Serial.println("BUDDY ble bond list allocation failed");
    return;
  }
  esp_ble_get_bond_device_list(&n, list);
  for (int i = 0; i < n; i++) esp_ble_remove_bond_device(list[i].bd_addr);
  free(list);
  Serial.printf("BUDDY ble cleared bonds=%d\n", n);
}

size_t available() { return (rxHead + kRxCapacity - rxTail) % kRxCapacity; }

int read() {
  if (rxHead == rxTail) return -1;
  const int b = rxBuf[rxTail];
  rxTail = (rxTail + 1) % kRxCapacity;
  return b;
}

size_t write(const uint8_t* data, size_t len) {
  if (!isConnected || !txChar) return 0;
  size_t chunk = mtu > 3 ? mtu - 3 : 20;
  if (chunk > 180) chunk = 180;
  size_t sent = 0;
  while (sent < len) {
    size_t n = len - sent;
    if (n > chunk) n = chunk;
    txChar->setValue(const_cast<uint8_t*>(data + sent), n);
    txChar->notify();
    sent += n;
    delay(4);  // let the stack flush before the next notify
  }
  return sent;
}

}  // namespace buddy_ble
