#pragma once
#include <Arduino.h>
#include <FS.h>
#include <SD_MMC.h>

namespace nexus::install {
enum class Status : uint8_t { NoPackage, InvalidPath, OpenFailed, Empty, TooLarge, SizeMismatch, ReadyForProtocol, TransportUnavailable };
struct Inspection {
  Status status = Status::NoPackage;
  uint32_t bytes = 0;
  uint32_t crc32 = 0;
  String message = "Select a package";
  bool canFlash() const { return false; } // Intentionally fail-closed until stock FM1 protocol is verified.
};
inline uint32_t crcStep(uint32_t crc, uint8_t b) {
  crc ^= b;
  for (int i=0;i<8;i++) crc=(crc>>1) ^ (0xEDB88320UL & (0U-(crc&1U)));
  return crc;
}
inline Inspection inspect(const String& path, uint32_t expectedBytes=0) {
  Inspection result;
  if (!path.startsWith("/") || path.indexOf("..")>=0 || !(path.endsWith(".fwsc") || path.endsWith(".bin"))) {
    result.status=Status::InvalidPath; result.message="Invalid firmware path"; return result;
  }
  File file=SD_MMC.open(path,FILE_READ);
  if (!file || file.isDirectory()) { result.status=Status::OpenFailed; result.message="Cannot open SD package"; return result; }
  const size_t length=file.size();
  if (!length) { result.status=Status::Empty; result.message="Empty package"; return result; }
  if (length>8UL*1024UL*1024UL) { result.status=Status::TooLarge; result.message="Package exceeds staging limit"; return result; }
  result.bytes=(uint32_t)length;
  if (expectedBytes && expectedBytes!=result.bytes) {
    result.status=Status::SizeMismatch; result.message="Package size changed; rescan SD"; return result;
  }
  uint8_t buffer[512];
  uint32_t crc=0xFFFFFFFFUL;
  size_t consumed=0;
  while(file.available()) {
    const size_t n=file.read(buffer,sizeof(buffer));
    if(!n) break;
    consumed+=n;
    for(size_t i=0;i<n;i++) crc=crcStep(crc,buffer[i]);
  }
  if(consumed!=length) { result.status=Status::SizeMismatch; result.message="Incomplete SD read"; return result; }
  result.crc32=crc ^ 0xFFFFFFFFUL;
  result.status=Status::ReadyForProtocol;
  result.message="SD integrity checked; FM1 protocol not verified";
  return result;
}
} // namespace nexus::install
