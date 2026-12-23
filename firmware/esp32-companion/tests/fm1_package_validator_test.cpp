#include "fm1_package_validator.h"
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace {
constexpr size_t kBlocks=20, kBlock=48, kKeep=47;
constexpr size_t kLogicalSize=1024, kPrefix=kBlocks*kKeep;

uint16_t crc16(const uint8_t* p, size_t n, uint16_t crc=0) {
  while (n--) {
    crc ^= static_cast<uint16_t>(*p++) << 8;
    for (uint8_t b=0; b<8; ++b)
      crc = (crc & 0x8000) ? static_cast<uint16_t>((crc << 1) ^ 0x1021)
                           : static_cast<uint16_t>(crc << 1);
  }
  return crc;
}
void crypt(uint8_t* p, size_t n) {
  uint16_t key=0xFFFF;
  for (size_t i=0; i<n; ++i) {
    p[i] ^= static_cast<uint8_t>(key & 0xFF);
    key = static_cast<uint16_t>(key << 1) ^ (key & 0x8000 ? 0x1021 : 0);
  }
}
void put16(uint8_t* p, uint16_t v) { p[0]=v&0xFF; p[1]=v>>8; }
void put32(uint8_t* p, uint32_t v) {
  p[0]=v&0xFF; p[1]=(v>>8)&0xFF; p[2]=(v>>16)&0xFF; p[3]=(v>>24)&0xFF;
}
size_t rawOffset(size_t logicalAt) {
  return logicalAt<kPrefix ? (logicalAt/kKeep)*kBlock+(logicalAt%kKeep)
                           : logicalAt-kPrefix+kBlocks*kBlock;
}
std::vector<uint8_t> makePackage(bool outOfBounds=false) {
  std::vector<uint8_t> logical(kLogicalSize, 0);
  uint8_t* entry=logical.data()+0x40;
  put16(entry, 0); // payload-bearing entry
  put16(entry+4, crc16(logical.data()+0x100, 16));
  put32(entry+8, outOfBounds ? 0xFFFFFFF0UL : 0x100);
  put32(entry+12, 16);
  crypt(entry, 0x50);

  uint8_t* header=logical.data();
  put16(header+8, 1);
  put16(header+2, crc16(entry, 0x50));
  put16(header, crc16(header+2, 0x3E));
  crypt(header, 0x40);

  std::vector<uint8_t> raw(kLogicalSize+kBlocks, 0);
  for (size_t i=0; i<kPrefix; ++i)
    raw[(i/kKeep)*kBlock+(i%kKeep)] = logical[i];
  for (size_t i=0; i<kBlocks; ++i) raw[i*kBlock+kKeep] = 0x7D;
  const char product[]="FM-1";
  for (size_t i=0; i<sizeof(product)-1; ++i)
    raw[i*kBlock+kKeep] = static_cast<uint8_t>(product[i]+i+1);
  std::copy(logical.begin()+kPrefix, logical.end(), raw.begin()+kBlocks*kBlock);
  return raw;
}
bool accepted(const std::vector<uint8_t>& bytes) {
  File file(bytes);
  nexus::fm1pkg::ValidationResult result;
  return nexus::fm1pkg::validate(file, result);
}
void expectRejected(const std::vector<uint8_t>& bytes, const char* label) {
  if (accepted(bytes)) std::fprintf(stderr, "Unexpectedly accepted: %s\n", label);
  assert(!accepted(bytes));
}
}
int main() {
  const auto good=makePackage();
  {
    File file(good);
    nexus::fm1pkg::ValidationResult result;
    assert(nexus::fm1pkg::validate(file, result));
    assert(result.headerValid);
    assert(result.integrityValid);
    assert(result.fileSize==good.size());
    assert(result.interleaveBlocks==kBlocks);
    assert(result.imageSize==kLogicalSize);
    assert(std::string(result.product)=="FM-1");
    assert(std::string(result.reason)=="INTEGRITY VERIFIED");
  }

  expectRejected(std::vector<uint8_t>(good.begin(), good.begin()+959), "truncated package");

  auto corruptHeader=good;
  corruptHeader[0] ^= 0x01;
  expectRejected(corruptHeader, "corrupted encrypted header");

  auto badIdentity=good;
  badIdentity[47] = 0x00;
  expectRejected(badIdentity, "invalid product identity");

  expectRejected(makePackage(true), "out-of-bounds payload entry");

  auto ambiguousMarker=good;
  // In the standard 20-block layout this is an ordinary tail byte. It
  // collides with the next marker position and makes both reconstructions
  // appear structurally plausible unless ambiguity is explicitly rejected.
  ambiguousMarker[20 * 48 + 47] = 0x7D;
  {
    File file(ambiguousMarker);
    nexus::fm1pkg::ValidationResult result;
    assert(!nexus::fm1pkg::validate(file, result));
    assert(std::string(result.reason)=="AMBIGUOUS INTERLEAVE LAYOUT");
  }

  auto corruptTable=good;
  corruptTable[rawOffset(0x40)] ^= 0x01;
  expectRejected(corruptTable, "corrupted file-entry table CRC");

  auto corruptPayload=good;
  corruptPayload[rawOffset(0x100)] ^= 0x01;
  expectRejected(corruptPayload, "corrupted payload CRC");

  std::puts("FM1 package validator tests passed (valid, truncated, header, identity, bounds, table CRC, payload CRC).");
  return 0;
}
