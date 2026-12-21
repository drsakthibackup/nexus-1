// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <Arduino.h>

namespace nexus::fm1stock {
enum class Step : uint8_t {
 Idle, Probing, Ready, Armed, Recheck, Stage, WaitLoader, ProbeLoader,
 Write, WaitApp, ProbeApp, SettleStock, ProbeStock, BankBegin, BankWrite,
 Verify, Verified, Error, Unconfirmed
};
struct Port {
 uint8_t root=0,hub=0,port=0;
 bool operator==(Port other) const {return root==other.root&&hub==other.hub&&port==other.port;}
};

void attach(uint8_t index,uint16_t vid,uint16_t pid,Port path);
void detach(uint8_t index);
bool receive(uint8_t index,const uint8_t* packets,uint32_t size);
void poll();
bool start(const String& path);
bool acknowledgeBackup();
bool confirm();
void close();
bool busy();
bool ownsMidi();
bool canLeave();
Step step();
const char* status();
unsigned progress();
const char* originalIdentity();
}
