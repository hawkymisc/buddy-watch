// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Anthropic (claude-desktop-buddy ble_bridge)
// StopWatch port changes copyright (c) 2026 m5stopwatch contributors
#pragma once

#include <cstddef>
#include <cstdint>

// Nordic UART Service bridge for the Claude Hardware Buddy protocol, on the
// same Bluedroid stack the Codex Micro mode uses. Modes never run at once.
//
// Service 6e400001-b5a3-f393-e0a9-e50e24dcca9e
// RX      6e400002-... (desktop -> device, WRITE)
// TX      6e400003-... (device -> desktop, NOTIFY)
namespace buddy_ble {

void begin(const char* deviceName);
bool connected();
bool secure();          // LE Secure Connections bonding completed
uint32_t passkey();     // non-zero while a 6-digit passkey should be shown
void clearBonds();
size_t available();
int read();
size_t write(const uint8_t* data, size_t len);

}  // namespace buddy_ble
