#include "fm1_package_validator.h"
#include <algorithm>
#include <cstring>
#include <memory>
#include <new>
#ifdef ARDUINO
#include <mbedtls/sha256.h>
#endif

namespace nexus {
namespace fm1pkg {
namespace {
inline void serviceYield(){
#ifdef ARDUINO
 ::yield();
#endif
}
constexpr uint32_t kBaseBlocks=20;
constexpr uint32_t kMaxBlocks=64;
constexpr uint32_t kBlockBytes=0x30;
constexpr uint32_t kKeptBytes=0x2F;
constexpr uint32_t kMaxPackageBytes=16UL*1024UL*1024UL;

// A small read-through cache keeps validation from issuing thousands of
// tiny SD seeks when CRC-checking large payloads.
struct ReadCache {
 File* owner=nullptr;
 uint32_t start=0,length=0;
 uint8_t bytes[4096];
};
bool readAt(File& f,ReadCache& cache,uint32_t at,uint8_t* out,size_t n){
 const uint32_t size=static_cast<uint32_t>(f.size());
 if(at>size||n>size-at)return false;
 while(n){
  if(cache.owner!=&f||at<cache.start||at>=cache.start+cache.length){
   cache.owner=&f;
   cache.start=at&~static_cast<uint32_t>(sizeof(cache.bytes)-1);
   cache.length=0;
   if(cache.start>=size)return false;
   const size_t wanted=std::min<uint32_t>(sizeof(cache.bytes),size-cache.start);
   if(!f.seek(cache.start))return false;
   cache.length=f.read(cache.bytes,wanted);
   if(!cache.length||at>=cache.start+cache.length)return false;
  }
  const size_t offset=at-cache.start;
  const size_t take=std::min<size_t>(n,cache.length-offset);
  memcpy(out,cache.bytes+offset,take);
  at+=take;out+=take;n-=take;
 }
 return true;
}
int marker(const uint8_t* raw,uint32_t n,uint32_t k){
 return (k+1)*kBlockBytes<=n?raw[k*kBlockBytes+kKeptBytes]:-1;
}
bool idChar(uint8_t m,uint32_t i){
 const uint8_t c=static_cast<uint8_t>(m-i-1);
 return c>=0x20&&c<0x7F;
}
uint32_t idBlocks(const uint8_t* raw,uint32_t n){
 uint32_t k=kBaseBlocks;
 while(k<kMaxBlocks){
  const int m=marker(raw,n,k);
  if(m<0||m==0x7D||!idChar(static_cast<uint8_t>(m),k))break;
  ++k;
 }
 return k>kBaseBlocks&&marker(raw,n,k)==0x7D?k:kBaseBlocks;
}
uint32_t blockCount(const uint8_t* raw,uint32_t n){
 uint32_t k=idBlocks(raw,n);
 while(k<kMaxBlocks&&marker(raw,n,k)==0x7D)++k;
 return k;
}
bool decodeProduct(const uint8_t* raw,uint32_t ids,char* out,size_t cap){
 size_t n=0;
 for(uint32_t i=0;i<ids;i++){
  const uint8_t m=raw[i*kBlockBytes+kKeptBytes];
  if(m==0x7D)continue;
  if(!idChar(m,i)||n+1>=cap)return false;
  out[n++]=static_cast<char>(static_cast<uint8_t>(m-i-1));
 }
 out[n]=0;
 return n>0;
}
bool logicalRead(File& f,ReadCache& cache,uint32_t fileSize,uint32_t blocks,uint32_t imageSize,uint32_t at,uint8_t* out,size_t n){
 if(at>imageSize||n>imageSize-at)return false;
 while(n){
  uint32_t rawAt=0;
  size_t take=0;
  if(at<blocks*kKeptBytes){
   rawAt=(at/kKeptBytes)*kBlockBytes+(at%kKeptBytes);
   take=std::min<size_t>(n,kKeptBytes-(at%kKeptBytes));
  }else{
   rawAt=at-blocks*kKeptBytes+blocks*kBlockBytes;
   take=n;
  }
  if(rawAt>fileSize||take>fileSize-rawAt||!readAt(f,cache,rawAt,out,take))return false;
  at+=take;out+=take;n-=take;
 }
 return true;
}
uint16_t crc16(const uint8_t* p,size_t n,uint16_t crc=0){
 while(n--){
  crc^=static_cast<uint16_t>(*p++)<<8;
  for(uint8_t b=0;b<8;b++)crc=(crc&0x8000)?static_cast<uint16_t>((crc<<1)^0x1021):static_cast<uint16_t>(crc<<1);
 }
 return crc;
}
void decrypt(uint8_t* p,size_t n){
 uint16_t key=0xFFFF;
 for(size_t i=0;i<n;i++){
  p[i]^=static_cast<uint8_t>(key&0xFF);
  key=static_cast<uint16_t>(key<<1)^(key&0x8000?0x1021:0);
 }
}
void decryptBlock(uint8_t* p,size_t n,uint16_t key){
 for(size_t i=0;i<n;i++){
  p[i]^=static_cast<uint8_t>(key&0xFF);
  key=static_cast<uint16_t>(key<<1)^(key&0x8000?0x1021:0);
 }
}
uint16_t le16(const uint8_t* p){return static_cast<uint16_t>(p[0]|(static_cast<uint16_t>(p[1])<<8));}
uint32_t le32(const uint8_t* p){return static_cast<uint32_t>(p[0])|(static_cast<uint32_t>(p[1])<<8)|(static_cast<uint32_t>(p[2])<<16)|(static_cast<uint32_t>(p[3])<<24);}
bool imageCrc(File& f,ReadCache& cache,uint32_t fileSize,uint32_t blocks,uint32_t imageSize,uint32_t at,uint32_t n,uint16_t& result){
 if(at>imageSize||n>imageSize-at)return false;
 uint8_t buf[512];uint16_t crc=0;
 while(n){
  const size_t chunk=std::min<uint32_t>(n,sizeof(buf));
  if(!logicalRead(f,cache,fileSize,blocks,imageSize,at,buf,chunk))return false;
  crc=crc16(buf,chunk,crc);at+=chunk;n-=chunk;
  serviceYield();
 }
 result=crc;return true;
}
bool decodedImageCrc(File& f,ReadCache& cache,uint32_t fileSize,uint32_t blocks,uint32_t imageSize,
                     uint32_t at,uint32_t size,uint32_t stored,uint16_t& result){
 if((at&31u)||stored<size||(stored&31u)||at>imageSize||stored>imageSize-at)return false;
 uint8_t buf[512];uint16_t crc=0;uint32_t done=0;
 while(done<stored){
  const size_t chunk=std::min<uint32_t>(stored-done,sizeof(buf));
  if(!logicalRead(f,cache,fileSize,blocks,imageSize,at+done,buf,chunk))return false;
  for(size_t i=0;i<chunk;i+=32)
   decryptBlock(buf+i,std::min<size_t>(32,chunk-i),static_cast<uint16_t>(0x980F^((at+done+i)>>2)));
  const size_t useful=done<size?std::min<uint32_t>(chunk,size-done):0;
  crc=crc16(buf,useful,crc);done+=chunk;serviceYield();
 }
 result=crc;return true;
}
bool hashFile(File& file,char out[65]){
#ifdef ARDUINO
 mbedtls_sha256_context sha;
 mbedtls_sha256_init(&sha);
 if(mbedtls_sha256_starts(&sha,0)!=0){mbedtls_sha256_free(&sha);return false;}
 if(!file.seek(0)){mbedtls_sha256_free(&sha);return false;}
 uint8_t buf[4096];uint32_t remaining=static_cast<uint32_t>(file.size());
 while(remaining){
  const size_t wanted=std::min<uint32_t>(remaining,sizeof(buf));
  const size_t got=file.read(buf,wanted);
  if(got!=wanted||mbedtls_sha256_update(&sha,buf,got)!=0){mbedtls_sha256_free(&sha);return false;}
  remaining-=got;serviceYield();
 }
 uint8_t digest[32];
 const bool ok=mbedtls_sha256_finish(&sha,digest)==0;
 mbedtls_sha256_free(&sha);
 if(!ok)return false;
 for(unsigned i=0;i<32;i++)snprintf(out+i*2,3,"%02x",digest[i]);
 out[64]=0;return true;
#else
 // Host-side structural tests use the lightweight fake File implementation.
 // The ESP32 build above is the only path that authorizes stock installation.
 (void)file;out[0]=0;return true;
#endif
}
bool intact(File& f,ReadCache& cache,uint32_t fileSize,uint32_t blocks,uint32_t imageSize){
 uint8_t header[0x40];
 if(!logicalRead(f,cache,fileSize,blocks,imageSize,0,header,sizeof(header)))return false;
 decrypt(header,sizeof(header));
 const uint32_t count=le16(header+8);
 uint16_t crc=0;
 if(crc16(header+2,0x3E)!=le16(header)||count<1||count>12||
    imageSize<0x40+0x50*count||
    !imageCrc(f,cache,fileSize,blocks,imageSize,0x40,0x50*count,crc)||crc!=le16(header+2))return false;
 for(uint32_t i=0;i<count;i++){
  uint8_t entry[0x50];
  if(!logicalRead(f,cache,fileSize,blocks,imageSize,0x40+i*0x50,entry,sizeof(entry)))return false;
  decrypt(entry,sizeof(entry));
  const uint32_t type=le16(entry);
  const uint32_t offset=le32(entry+8),length=le32(entry+12),stored=le32(entry+16),encrypted=le32(entry+24);
  if(offset>imageSize||length>imageSize-offset||stored<length||stored>imageSize-offset||
     (encrypted&&encrypted!=stored)||((type==0||type==100)&&encrypted))return false;
  const bool crcOk=encrypted ? decodedImageCrc(f,cache,fileSize,blocks,imageSize,offset,length,stored,crc) :
                               imageCrc(f,cache,fileSize,blocks,imageSize,offset,length,crc);
  if(!crcOk||crc!=le16(entry+4))return false;
 }
 return true;
}
} // namespace

bool validate(File& file,ValidationResult& result){
 result=ValidationResult{};
 if(!file){result.reason="CANNOT OPEN FILE";return false;}
 const uint32_t initial=static_cast<uint32_t>(file.size());
 result.fileSize=initial;
 if(initial<kBaseBlocks*kBlockBytes||initial>kMaxPackageBytes){result.reason="INVALID FILE SIZE";return false;}
 // Keep large validation buffers off the ESP32 loop-task stack.
 std::unique_ptr<ReadCache> cache(new(std::nothrow) ReadCache{});
 std::unique_ptr<uint8_t[]> head(new(std::nothrow) uint8_t[(kMaxBlocks+1)*kBlockBytes]);
 if(!cache||!head){result.reason="VALIDATION MEMORY UNAVAILABLE";return false;}
 const size_t headBytes=std::min<uint32_t>(initial,(kMaxBlocks+1)*kBlockBytes);
 if(!readAt(file,*cache,0,head.get(),headBytes)){result.reason="HEADER READ FAILED";return false;}
 const uint32_t ids=idBlocks(head.get(),headBytes);
 if(!decodeProduct(head.get(),ids,result.product,sizeof(result.product))){result.reason="INVALID IDENTITY";return false;}
 result.headerValid=true;
 const uint32_t blocks=blockCount(head.get(),headBytes);
 const uint32_t imageSize=initial-blocks;
 const bool extendedLayout = blocks != kBaseBlocks;
 const bool extendedOk = intact(file,*cache,initial,blocks,imageSize);
 const uint32_t fallbackSize = initial-kBaseBlocks;
 const bool standardOk = extendedLayout &&
                         intact(file,*cache,initial,kBaseBlocks,fallbackSize);
 if(static_cast<uint32_t>(file.size())!=initial){result.reason="FILE CHANGED DURING CHECK";return false;}

 // A 0x7D byte can occur naturally at the first byte of the un-interleaved
 // tail. If both reconstructions pass, the marker sequence is ambiguous;
 // do not guess which image the user intended to install.
 if(extendedLayout && extendedOk && standardOk){
  result.reason="AMBIGUOUS INTERLEAVE LAYOUT";
  return false;
 }
 const bool ok = extendedOk || standardOk;
 if(standardOk){
  result.interleaveBlocks=kBaseBlocks;
  result.imageSize=fallbackSize;
 }else if(extendedOk){
  result.interleaveBlocks=blocks;
  result.imageSize=imageSize;
 }
 result.integrityValid=ok;
 if(ok&&!hashFile(file,result.sha256)){result.reason="SHA-256 READ FAILED";result.integrityValid=false;return false;}
 result.reason=ok?"INTEGRITY VERIFIED":"IMAGE CRC / STRUCTURE FAILED";
 return ok;
}

bool logicalRead(File& file,const ValidationResult& package,uint32_t at,uint8_t* out,size_t n){
 if(!file||!package.integrityValid||!out||at>package.imageSize||n>package.imageSize-at)return false;
 const uint32_t head=package.interleaveBlocks*kKeptBytes;
 while(n){
  uint32_t raw=0;size_t take=0;
  if(at<head){raw=(at/kKeptBytes)*kBlockBytes+(at%kKeptBytes);take=std::min<size_t>(n,kKeptBytes-(at%kKeptBytes));}
  else{raw=at+package.interleaveBlocks;take=n;}
  if(!file.seek(raw)||file.read(out,take)!=take)return false;
  at+=take;out+=take;n-=take;
 }
 return true;
}

bool findEntry(File& file,const ValidationResult& package,uint16_t type,const char* name,Entry& out){
 uint8_t header[64];
 if(!logicalRead(file,package,0,header,sizeof(header)))return false;
 decrypt(header,sizeof(header));
 const uint16_t count=le16(header+8);
 for(uint16_t i=0;i<count;i++){
  uint8_t raw[80];
  if(!logicalRead(file,package,64+i*80,raw,sizeof(raw)))return false;
  decrypt(raw,sizeof(raw));
  if(le16(raw)!=type)continue;
  char entryName[17]{};memcpy(entryName,raw+64,16);
  if(name&&strcmp(name,entryName))continue;
  out={};out.type=type;out.crc=le16(raw+4);out.offset=le32(raw+8);out.size=le32(raw+12);
  out.stored=le32(raw+16);out.encrypted=le32(raw+24);memcpy(out.name,entryName,sizeof(out.name));
  return true;
 }
 return false;
}

bool decodedEntryRead(File& file,const ValidationResult& package,const Entry& entry,
                      uint32_t offset,uint8_t* out,size_t n){
 if(!out||(offset&31u)||(n&31u)||offset>entry.stored||n>entry.stored-offset||!entry.encrypted)return false;
 if(!logicalRead(file,package,entry.offset+offset,out,n))return false;
 for(size_t i=0;i<n;i+=32)
  decryptBlock(out+i,32,static_cast<uint16_t>(0x980F^((entry.offset+offset+i)>>2)));
 return true;
}
} // namespace fm1pkg
} // namespace nexus

#include "fm1_os_image.h"

namespace nexus::fm1os {
bool unpackResident(uint8_t* raw, size_t size) {
  using namespace nexus::fm1pkg;
  if (!raw || size != kPackageBytes) return false;
  char product[24]{};
  if (!decodeProduct(raw, kBaseBlocks, product, sizeof(product)) ||
      strcmp(product, kProduct) != 0) return false;
  for (unsigned i = 0; i < kBaseBlocks; ++i)
    memmove(raw + i * kKeptBytes, raw + i * kBlockBytes, kKeptBytes);
  memmove(raw + kBaseBlocks * kKeptBytes, raw + kBaseBlocks * kBlockBytes,
          size - kBaseBlocks * kBlockBytes);

  // Reuse the existing FWSC validator primitives, with stricter limits
  // for the resident update than for an ordinary Hub entry.
  uint8_t head[64], entry[80];
  memcpy(head, raw, sizeof(head));
  decrypt(head, sizeof(head));
  if (le16(head + 8) != 2 || le16(head) != crc16(head + 2, sizeof(head)-2) ||
      le16(head + 2) != crc16(raw + sizeof(head), 2 * sizeof(entry))) return false;
  for (unsigned i = 0; i < 2; ++i) {
    memcpy(entry, raw + sizeof(head) + i * sizeof(entry), sizeof(entry));
    decrypt(entry, sizeof(entry));
    const uint32_t at = i ? kLoaderStart : kFlashStart;
    const uint32_t n = i ? kLoaderBytes : kFlashBytes;
    if (le16(entry) != (i ? 100 : 0) || le32(entry + 8) != at ||
        le32(entry + 12) != n ||
        strncmp(reinterpret_cast<const char*>(entry + 64), i ? "ota.bin" : "flash.bin", 16) ||
        crc16(raw + at, n) != le16(entry + 4)) return false;
  }
  return true;
}
} // namespace nexus::fm1os
