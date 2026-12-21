#pragma once
#include <Arduino.h>
#include <FS.h>

namespace nexus {
namespace fm1pkg {
struct ValidationResult {
 bool headerValid=false;
 bool integrityValid=false;
 uint32_t fileSize=0;
 uint32_t imageSize=0;
 uint32_t interleaveBlocks=0;
 char product[32]={0};
 const char* reason="NOT CHECKED";
};
// Read-only structural and internal-CRC validation. Leaves the source file unchanged.
bool validate(File& file, ValidationResult& result);
} // namespace fm1pkg
} // namespace nexus
