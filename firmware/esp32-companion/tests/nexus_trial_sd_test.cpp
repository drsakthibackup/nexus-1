#include "nexus_trial_sd.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
using namespace nexus::trial;
struct Entry{bool directory=false;std::vector<uint8_t> data;};
struct File{
 Entry* e=nullptr;size_t at=0;bool writeBlocked=false;
 explicit operator bool()const{return e!=nullptr;}
 bool isDirectory()const{return e->directory;}
 size_t size()const{return e->data.size();}
 size_t read(uint8_t* p,size_t n){
  n=std::min({n,e->data.size()-at,size_t(137)});
  if(n)memcpy(p,e->data.data()+at,n);
  at+=n;return n;
 }
 size_t write(const uint8_t* p,size_t n){
  if(writeBlocked)return 0;
  n=std::min(n,size_t(127));e->data.insert(e->data.end(),p,p+n);at+=n;return n;
 }
 void flush(){}
 void close(){e=nullptr;}
};
struct Store{
 std::map<std::string,Entry> files;
 bool renameWorks=true,writeBlocked=false;
 unsigned removed=0,renamed=0,writes=0;
 bool exists(const char*p){return files.count(p);}
 bool mkdir(const char*p){return files.emplace(p,Entry{true,{}}).second;}
 bool remove(const char*p){++removed;return files.erase(p)!=0;}
 bool rename(const char*old,const char*next){
  ++renamed;if(!renameWorks||exists(next)||!exists(old))return false;
  files[next]=files[old];files.erase(old);return true;
 }
 File open(const char*p,const char*mode){
  if(!strcmp(mode,"w")){++writes;files[p]=Entry{};return File{&files[p],0,writeBlocked};}
  auto i=files.find(p);return i==files.end()?File{}:File{&i->second};
 }
};
static Entry exact(){return Entry{false,std::vector<uint8_t>(bytes,bytes+kSize)};}
static uint8_t buf[kSize];
int main(){
 Store sd;
 assert(prepareSd(sd,false,buf)==SdResult::Missing);
 assert(prepareSd(sd,true,buf)==SdResult::Verified);
 assert(sd.exists(kPath)&&!sd.exists(kTempPath)&&sd.writes==1&&sd.removed==0);
 assert(memcmp(buf,bytes,kSize)==0);
 // Valid leftover recovers without rewriting.
 Store valid;valid.files[kTempPath]=exact();
 assert(prepareSd(valid,false,buf)==SdResult::VerifiedStaged);
 assert(prepareSd(valid,true,buf)==SdResult::Verified);
 assert(valid.writes==0&&valid.removed==0);
 // Invalid leftover rewritten only by explicit Prepare; other files unchanged.
 Store partial;partial.files[kTempPath]={false,{1,2,3}};
 partial.files["/fm1/example.fwsc"]={false,{9,8,7}};
 assert(prepareSd(partial,false,buf)==SdResult::InvalidStage&&partial.removed==0);
 assert(prepareSd(partial,true,buf)==SdResult::Verified&&partial.removed==1);
 assert((partial.files["/fm1/example.fwsc"].data==std::vector<uint8_t>{9,8,7}));
 // FAT rename fails: valid staging copy remains usable, exact bytes read again.
 Store noRename;noRename.renameWorks=false;noRename.files[kTempPath]=exact();
 assert(prepareSd(noRename,true,buf)==SdResult::VerifiedStaged);
 assert(!noRename.exists(kPath)&&noRename.writes==0&&noRename.removed==0);
 assert(prepareSd(noRename,false,buf)==SdResult::VerifiedStaged);
 // Never overwrite a pre-existing final or delete a directory.
 Store conflict;conflict.files[kPath]={false,{5,6}};
 assert(prepareSd(conflict,true,buf)==SdResult::VerifiedStaged);
 assert((conflict.files[kPath].data==std::vector<uint8_t>{5,6}));
 assert(conflict.renamed==0);
 Store blocked;blocked.files[kTempPath]={true,{}};
 assert(prepareSd(blocked,true,buf)==SdResult::StageBlocked&&blocked.removed==0);
 // A partial copy is not eligible for a transfer. Retry recovers.
 Store failed;failed.writeBlocked=true;
 assert(prepareSd(failed,true,buf)==SdResult::CopyIncomplete);
 assert(prepareSd(failed,false,buf)==SdResult::InvalidStage);
 failed.writeBlocked=false;
 assert(prepareSd(failed,true,buf)==SdResult::Verified);
 puts("SD staging recovery tests passed");
}
