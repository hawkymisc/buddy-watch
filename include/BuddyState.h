// SPDX-License-Identifier: MIT
// Claude Hardware Buddy protocol state. Pure logic over ArduinoJson so the
// host-side simulator test can exercise it without the BLE stack.
// Wire protocol: https://github.com/anthropics/claude-desktop-buddy/blob/main/REFERENCE.md
#pragma once

#include <ArduinoJson.h>

#include <cstdint>
#include <cstdio>
#include <cstring>

namespace buddy_state {

constexpr uint32_t kConnectionTimeoutMs = 30000;
constexpr int kMaxEntries = 4;
constexpr size_t kJsonCapacity = 8192;  // turn events are capped at 4 KB

struct Prompt {
  bool active = false;
  char id[48] = "";
  char tool[24] = "";
  char hint[96] = "";
};

struct Snapshot {
  uint8_t total = 0;
  uint8_t running = 0;
  uint8_t waiting = 0;
  uint32_t tokens = 0;
  uint32_t tokensToday = 0;
  char msg[64] = "";
  char entries[kMaxEntries][72] = {};
  uint8_t entryCount = 0;
  Prompt prompt;
  uint32_t lastSnapshotMs = 0;  // 0 = nothing received yet
  bool timeSynced = false;
  int64_t localEpochAtSync = 0;  // epoch + tz offset
  uint32_t syncedAtMs = 0;
  char owner[32] = "";
  char name[24] = "Buddy";
};

enum class Kind : uint8_t {
  Invalid,
  Snapshot,
  Time,
  Turn,
  Command,
  Ignored,
};

// What the caller must do after applyLine(). Commands that the pure layer
// cannot satisfy (status needs battery, unpair needs the BLE stack) are
// surfaced here; the caller sends the ack.
struct Outcome {
  Kind kind = Kind::Invalid;
  char cmd[16] = "";
  bool needsAck = false;    // caller must send an ack for `cmd`
  bool ackOk = false;       // ack value when the pure layer decided it
  bool wantsStatus = false; // cmd == "status": caller builds the status ack
  bool wantsUnpair = false; // cmd == "unpair": caller clears bonds, then acks
  bool promptArrived = false;  // a new prompt id appeared in this snapshot
  bool promptCleared = false;  // the prompt disappeared in this snapshot
};

inline void copyStr(char* dst, size_t cap, const char* src) {
  if (!src) {
    dst[0] = 0;
    return;
  }
  size_t j = 0;
  for (size_t i = 0; src[i] && j + 1 < cap; ++i) {
    const char c = src[i];
    // Names are echoed into hand-built JSON; strip what would break it.
    if (c == '"' || c == '\\' || (c >= 0 && c < 0x20)) continue;
    dst[j++] = c;
  }
  dst[j] = 0;
}

inline Outcome applyLine(const char* line, Snapshot& s, uint32_t nowMs,
                         JsonDocument& doc) {
  Outcome out;
  doc.clear();
  if (deserializeJson(doc, line) != DeserializationError::Ok) return out;
  JsonObject root = doc.as<JsonObject>();
  if (root.isNull()) return out;

  const char* cmd = root["cmd"];
  if (cmd) {
    out.kind = Kind::Command;
    copyStr(out.cmd, sizeof(out.cmd), cmd);
    s.lastSnapshotMs = nowMs;
    if (strcmp(cmd, "status") == 0) {
      out.wantsStatus = true;
    } else if (strcmp(cmd, "name") == 0) {
      const char* n = root["name"];
      if (n) copyStr(s.name, sizeof(s.name), n);
      out.needsAck = true;
      out.ackOk = n != nullptr;
    } else if (strcmp(cmd, "owner") == 0) {
      const char* n = root["name"];
      if (n) copyStr(s.owner, sizeof(s.owner), n);
      out.needsAck = true;
      out.ackOk = n != nullptr;
    } else if (strcmp(cmd, "unpair") == 0) {
      out.wantsUnpair = true;
    } else if (strcmp(cmd, "char_begin") == 0) {
      // Folder push is not supported on this port. Per REFERENCE.md, not
      // acking char_begin makes the desktop report the failure cleanly.
      out.kind = Kind::Ignored;
    } else if (strcmp(cmd, "permission") == 0) {
      out.kind = Kind::Ignored;  // device -> desktop only
    } else {
      out.needsAck = true;
      out.ackOk = false;
    }
    return out;
  }

  JsonArray t = root["time"];
  if (!t.isNull() && t.size() == 2) {
    out.kind = Kind::Time;
    s.timeSynced = true;
    s.localEpochAtSync = static_cast<int64_t>(t[0].as<uint32_t>()) +
                         static_cast<int64_t>(t[1].as<int32_t>());
    s.syncedAtMs = nowMs;
    s.lastSnapshotMs = nowMs;
    return out;
  }

  const char* evt = root["evt"];
  if (evt) {
    out.kind = Kind::Turn;
    s.lastSnapshotMs = nowMs;
    return out;
  }

  if (!root.containsKey("total") && !root.containsKey("msg")) {
    out.kind = Kind::Ignored;
    return out;
  }

  out.kind = Kind::Snapshot;
  s.total = root["total"] | s.total;
  s.running = root["running"] | s.running;
  s.waiting = root["waiting"] | s.waiting;
  s.tokens = root["tokens"] | s.tokens;
  s.tokensToday = root["tokens_today"] | s.tokensToday;
  const char* m = root["msg"];
  if (m) copyStr(s.msg, sizeof(s.msg), m);
  JsonArray entries = root["entries"];
  if (!entries.isNull()) {
    uint8_t n = 0;
    for (JsonVariant v : entries) {
      if (n >= kMaxEntries) break;
      copyStr(s.entries[n], sizeof(s.entries[n]), v.as<const char*>());
      ++n;
    }
    s.entryCount = n;
  }
  JsonObject pr = root["prompt"];
  if (!pr.isNull()) {
    const char* id = pr["id"];
    const bool isNew = !s.prompt.active || !id || strcmp(s.prompt.id, id) != 0;
    copyStr(s.prompt.id, sizeof(s.prompt.id), id);
    copyStr(s.prompt.tool, sizeof(s.prompt.tool), pr["tool"]);
    copyStr(s.prompt.hint, sizeof(s.prompt.hint), pr["hint"]);
    s.prompt.active = s.prompt.id[0] != 0;
    out.promptArrived = s.prompt.active && isNew;
  } else if (s.prompt.active) {
    s.prompt = Prompt{};
    out.promptCleared = true;
  }
  s.lastSnapshotMs = nowMs;
  return out;
}

inline bool connected(const Snapshot& s, uint32_t nowMs) {
  return s.lastSnapshotMs != 0 && nowMs - s.lastSnapshotMs <= kConnectionTimeoutMs;
}

enum class Persona : uint8_t { Sleep, Idle, Busy, Attention };

inline Persona derive(const Snapshot& s, uint32_t nowMs) {
  if (!connected(s, nowMs)) return Persona::Sleep;
  if (s.prompt.active) return Persona::Attention;
  if (s.running > 0) return Persona::Busy;
  return Persona::Idle;
}

inline const char* personaName(Persona p) {
  switch (p) {
    case Persona::Sleep:
      return "sleep";
    case Persona::Idle:
      return "idle";
    case Persona::Busy:
      return "busy";
    case Persona::Attention:
      return "attention";
  }
  return "sleep";
}

// Local wall-clock seconds since midnight, or -1 when never synced.
inline int32_t localSecondsOfDay(const Snapshot& s, uint32_t nowMs) {
  if (!s.timeSynced) return -1;
  const int64_t local = s.localEpochAtSync + (nowMs - s.syncedAtMs) / 1000;
  return static_cast<int32_t>(((local % 86400) + 86400) % 86400);
}

inline int buildAck(char* out, size_t cap, const char* cmd, bool ok,
                    uint32_t n = 0, const char* error = nullptr) {
  if (error) {
    return snprintf(out, cap, "{\"ack\":\"%s\",\"ok\":%s,\"n\":%lu,\"error\":\"%s\"}\n",
                    cmd, ok ? "true" : "false", static_cast<unsigned long>(n),
                    error);
  }
  return snprintf(out, cap, "{\"ack\":\"%s\",\"ok\":%s,\"n\":%lu}\n", cmd,
                  ok ? "true" : "false", static_cast<unsigned long>(n));
}

inline int buildPermission(char* out, size_t cap, const char* id, bool approve) {
  return snprintf(out, cap, "{\"cmd\":\"permission\",\"id\":\"%s\",\"decision\":\"%s\"}\n",
                  id, approve ? "once" : "deny");
}

struct StatusInput {
  const char* name;
  const char* owner;
  bool secure;
  int batteryPct;
  int batteryMv;
  int batteryMa;  // negative = charging (REFERENCE.md convention)
  bool usb;
  uint32_t uptimeS;
  uint32_t freeHeap;
  uint16_t approvals;
  uint16_t denials;
};

inline int buildStatus(char* out, size_t cap, const StatusInput& in) {
  return snprintf(
      out, cap,
      "{\"ack\":\"status\",\"ok\":true,\"n\":0,\"data\":{"
      "\"name\":\"%s\",\"owner\":\"%s\",\"sec\":%s,"
      "\"bat\":{\"pct\":%d,\"mV\":%d,\"mA\":%d,\"usb\":%s},"
      "\"sys\":{\"up\":%lu,\"heap\":%lu},"
      "\"stats\":{\"appr\":%u,\"deny\":%u}}}\n",
      in.name, in.owner, in.secure ? "true" : "false", in.batteryPct,
      in.batteryMv, in.batteryMa, in.usb ? "true" : "false",
      static_cast<unsigned long>(in.uptimeS),
      static_cast<unsigned long>(in.freeHeap), in.approvals, in.denials);
}

}  // namespace buddy_state
