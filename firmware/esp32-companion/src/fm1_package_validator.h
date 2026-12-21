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
 char sha256[65]={0};
 const char* reason="NOT CHECKED";
};
struct Entry {
 uint16_t type=0;
 uint16_t crc=0;
 uint32_t offset=0;
 uint32_t size=0;
 uint32_t stored=0;
 uint32_t encrypted=0;
 char name[17]={0};
};
// Read-only structural and internal-CRC validation. Leaves the source file unchanged.
bool validate(File& file, ValidationResult& result);
// Read the de-interleaved image address space used by the FM-1 updater.
bool logicalRead(File& file,const ValidationResult& package,uint32_t at,uint8_t* out,size_t n);
// Find one validated package entry by type and optional exact name.
bool findEntry(File& file,const ValidationResult& package,uint16_t type,const char* name,Entry& entry);
// Read and decrypt bytes from an encrypted entry. Offset and length must be 32-byte aligned.
bool decodedEntryRead(File& file,const ValidationResult& package,const Entry& entry,
                      uint32_t offset,uint8_t* out,size_t n);
} // namespace fm1pkg
} // namespace nexus
