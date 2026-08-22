// SPDX-License-Identifier: MIT
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "BuddyState.h"

using namespace buddy_state;

#define EXPECT(cond)                                                      \
  do {                                                                    \
    if (!(cond)) {                                                        \
      std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); \
      std::exit(1);                                                       \
    }                                                                     \
  } while (0)

int main() {
  DynamicJsonDocument doc(kJsonCapacity);
  Snapshot s;
  EXPECT(derive(s, 1000) == Persona::Sleep);

  // Heartbeat with a prompt.
  Outcome o = applyLine(
      "{\"total\":3,\"running\":1,\"waiting\":1,\"msg\":\"approve: Bash\","
      "\"entries\":[\"10:42 git push\",\"10:41 yarn test\"],\"tokens\":184502,"
      "\"tokens_today\":31200,\"prompt\":{\"id\":\"req_abc123\",\"tool\":\"Bash\","
      "\"hint\":\"rm -rf /tmp/foo\"}}",
      s, 5000, doc);
  EXPECT(o.kind == Kind::Snapshot);
  EXPECT(o.promptArrived);
  EXPECT(!o.promptCleared);
  EXPECT(s.total == 3 && s.running == 1 && s.waiting == 1);
  EXPECT(s.tokensToday == 31200);
  EXPECT(std::strcmp(s.msg, "approve: Bash") == 0);
  EXPECT(s.entryCount == 2);
  EXPECT(std::strcmp(s.entries[1], "10:41 yarn test") == 0);
  EXPECT(s.prompt.active && std::strcmp(s.prompt.id, "req_abc123") == 0);
  EXPECT(derive(s, 5000) == Persona::Attention);

  // Same prompt id again is not "new".
  o = applyLine("{\"total\":3,\"running\":1,\"waiting\":1,\"prompt\":{\"id\":\"req_abc123\",\"tool\":\"Bash\"}}",
                s, 6000, doc);
  EXPECT(o.kind == Kind::Snapshot && !o.promptArrived);

  // Prompt disappears → cleared, persona falls back to busy/idle.
  o = applyLine("{\"total\":2,\"running\":1,\"waiting\":0,\"msg\":\"working\"}", s, 7000, doc);
  EXPECT(o.promptCleared && !s.prompt.active);
  EXPECT(derive(s, 7000) == Persona::Busy);
  o = applyLine("{\"total\":2,\"running\":0,\"waiting\":0}", s, 8000, doc);
  EXPECT(derive(s, 8000) == Persona::Idle);
  EXPECT(derive(s, 8000 + kConnectionTimeoutMs + 1) == Persona::Sleep);

  // Prompt id changes while active -> arrives again; entries cap at 4;
  // oversized hint truncates; absent fields keep previous values.
  o = applyLine("{\"total\":3,\"prompt\":{\"id\":\"req_2\",\"tool\":\"Edit\"}}", s, 8100, doc);
  EXPECT(o.promptArrived && std::strcmp(s.prompt.id, "req_2") == 0);
  o = applyLine("{\"total\":3,\"prompt\":{\"id\":\"req_3\",\"tool\":\"Bash\"}}", s, 8200, doc);
  EXPECT(o.promptArrived && std::strcmp(s.prompt.id, "req_3") == 0);
  o = applyLine("{\"total\":3,\"msg\":\"six\",\"tokens_today\":500,\"entries\":[\"a\",\"b\",\"c\",\"d\",\"e\",\"f\"]}", s, 8300, doc);
  EXPECT(s.entryCount == kMaxEntries && std::strcmp(s.entries[3], "d") == 0);
  {
    std::string big = "{\"total\":1,\"prompt\":{\"id\":\"req_4\",\"hint\":\"";
    big += std::string(200, 'x');
    big += "\"}}";
    o = applyLine(big.c_str(), s, 8400, doc);
    EXPECT(std::strlen(s.prompt.hint) == sizeof(s.prompt.hint) - 1);
  }
  o = applyLine("{\"total\":1}", s, 8500, doc);
  EXPECT(std::strcmp(s.msg, "six") == 0 && s.tokensToday == 500);
  EXPECT(o.promptCleared);

  // Time sync: 2026-08-22T12:34:56Z (1787402096) with +9h offset.
  o = applyLine("{\"time\":[1787402096, 32400]}", s, 9000, doc);
  EXPECT(o.kind == Kind::Time && s.timeSynced);
  EXPECT(localSecondsOfDay(s, 9000) == 21 * 3600 + 34 * 60 + 56);
  EXPECT(localSecondsOfDay(s, 9000 + 60000) == 21 * 3600 + 35 * 60 + 56);
  o = applyLine("{\"time\":[1787402096, -32400]}", s, 9050, doc);  // UTC-9 -> 03:34:56
  EXPECT(localSecondsOfDay(s, 9050) == 3 * 3600 + 34 * 60 + 56);

  // Commands.
  o = applyLine("{\"cmd\":\"owner\",\"name\":\"Fe\\\"lix\"}", s, 9100, doc);
  EXPECT(o.kind == Kind::Command && o.needsAck && o.ackOk);
  EXPECT(std::strcmp(s.owner, "Felix") == 0);  // quote stripped
  o = applyLine("{\"cmd\":\"name\",\"name\":\"Clawd\"}", s, 9200, doc);
  EXPECT(o.needsAck && o.ackOk && std::strcmp(s.name, "Clawd") == 0);
  o = applyLine("{\"cmd\":\"status\"}", s, 9300, doc);
  EXPECT(o.wantsStatus && !o.needsAck);
  o = applyLine("{\"cmd\":\"unpair\"}", s, 9400, doc);
  EXPECT(o.wantsUnpair && !o.needsAck);
  o = applyLine("{\"cmd\":\"char_begin\",\"name\":\"bufo\",\"total\":1}", s, 9500, doc);
  EXPECT(o.kind == Kind::Ignored && !o.needsAck);
  o = applyLine("{\"cmd\":\"species\",\"idx\":3}", s, 9600, doc);
  EXPECT(o.needsAck && !o.ackOk);

  // Turn event and garbage.
  o = applyLine("{\"evt\":\"turn\",\"role\":\"assistant\",\"content\":[]}", s, 9700, doc);
  EXPECT(o.kind == Kind::Turn);
  o = applyLine("not json", s, 9800, doc);
  EXPECT(o.kind == Kind::Invalid);
  o = applyLine("[1,2]", s, 9900, doc);
  EXPECT(o.kind == Kind::Invalid);

  // Builders.
  char buf[512];
  buildAck(buf, sizeof(buf), "name", true);
  EXPECT(std::strcmp(buf, "{\"ack\":\"name\",\"ok\":true,\"n\":0}\n") == 0);
  buildPermission(buf, sizeof(buf), "req_1", true);
  EXPECT(std::strcmp(buf, "{\"cmd\":\"permission\",\"id\":\"req_1\",\"decision\":\"once\"}\n") == 0);
  buildPermission(buf, sizeof(buf), "req_1", false);
  EXPECT(std::strstr(buf, "\"decision\":\"deny\"") != nullptr);
  StatusInput in{"Clawd", "Felix", true, 87, 4012, -120, true, 8412, 84200, 42, 3};
  buildStatus(buf, sizeof(buf), in);
  doc.clear();
  EXPECT(deserializeJson(doc, buf) == DeserializationError::Ok);
  EXPECT(std::strcmp(doc["ack"], "status") == 0);
  EXPECT(doc["data"]["bat"]["mA"].as<int>() == -120);
  EXPECT(doc["data"]["sec"].as<bool>() == true);
  EXPECT(doc["data"]["stats"]["appr"].as<int>() == 42);

  std::puts("buddy_state_test OK");
  return 0;
}
