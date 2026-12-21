#pragma once
#include <cstdint>
#include <cstddef>
#include <cstring>
uint32_t millis();
inline size_t strlcpy(char* dst,const char* src,size_t n){
 auto len=std::strlen(src); if(n){auto k=len<n-1?len:n-1;std::memcpy(dst,src,k);dst[k]=0;}return len;
}
