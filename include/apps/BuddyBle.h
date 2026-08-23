// SPDX-License-Identifier: MIT
// Copyright 2026 Anthropic, PBC. (adapted from anthropics/claude-desktop-buddy ble_bridge.cpp)
// StopWatch port changes copyright (c) 2026 buddy-watch contributors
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

// Standalone: init the BT stack, create a server, require LE Secure
// Connections with a displayed passkey, and advertise.
void begin(const char* deviceName);
// Co-hosted: add the NUS service to an existing server created by another
// protocol (unified mode). Characteristics require link encryption but not
// MITM so the host's existing Just Works bond is accepted. The owner must
// forward connection/MTU events via noteLink()/noteMtu().
void attach(void* bleServer);
void noteLink(bool connected);
void noteMtu(uint16_t mtu);
bool connected();
bool secure();          // LE Secure Connections bonding completed
uint32_t passkey();     // non-zero while a 6-digit passkey should be shown
void clearBonds();
size_t available();
int read();
size_t write(const uint8_t* data, size_t len);

}  // namespace buddy_ble
