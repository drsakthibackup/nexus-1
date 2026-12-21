#pragma once
#include "nexus_trial_asset.h"
#include <string.h>
namespace nexus::trial {
// Only the app's own trial staging path is recoverable. Never replace a
// user-owned final .dock or inspect/delete any of the .fwsc library.
constexpr const char* kTempPath="/nexus/modules/ensemble.part";
enum class SdResult : uint8_t {
 Verified, VerifiedStaged, Missing, InvalidFinal, InvalidStage,
 FolderError, StageBlocked, CopyOpen, CopyIncomplete, CopyMismatch
};
inline bool sdVerified(SdResult r){return r==SdResult::Verified||r==SdResult::VerifiedStaged;}
template<class Store> bool readVerified(Store& sd,const char* path,uint8_t* buffer){
 auto file=sd.open(path,"r");
 if(!file)return false;
 bool ok=!file.isDirectory()&&file.size()==kSize;
 size_t offset=0;
 while(ok&&offset<kSize){
  const size_t wanted=kSize-offset>512u?512u:kSize-offset;
  const size_t n=file.read(buffer+offset,wanted);
  if(!n||n>wanted){ok=false;break;}
  offset+=n;
 }
 file.close();
 return ok&&offset==kSize&&memcmp(buffer,bytes,kSize)==0;
}
template<class Store> SdResult prepareSd(Store& sd,bool prepare,uint8_t* buffer){
 const bool hasFinal=sd.exists(kPath);
 if(hasFinal&&readVerified(sd,kPath,buffer))return SdResult::Verified;
 const bool hasStage=sd.exists(kTempPath);
 bool stageValid=hasStage&&readVerified(sd,kTempPath,buffer);
 if(!prepare){
  if(stageValid)return SdResult::VerifiedStaged;
  if(hasStage)return SdResult::InvalidStage;
  return hasFinal?SdResult::InvalidFinal:SdResult::Missing;
 }
 if(!stageValid){
  if((!sd.exists("/nexus")&&!sd.mkdir("/nexus"))||
     (!sd.exists("/nexus/modules")&&!sd.mkdir("/nexus/modules")))return SdResult::FolderError;
  if(hasStage){
   // Do not remove a directory or follow an unopenable staging path.
   auto old=sd.open(kTempPath,"r");
   if(!old)return SdResult::StageBlocked;
   const bool directory=old.isDirectory();old.close();
   if(directory||!sd.remove(kTempPath))return SdResult::StageBlocked;
  }
  auto f=sd.open(kTempPath,"w");
  if(!f)return SdResult::CopyOpen;
  size_t offset=0;
  while(offset<kSize){
   const size_t wanted=kSize-offset>512u?512u:kSize-offset;
   const size_t n=f.write(bytes+offset,wanted);
   if(!n||n>wanted){f.close();return SdResult::CopyIncomplete;}
   offset+=n;
  }
  f.flush();f.close();
  if(!readVerified(sd,kTempPath,buffer))return SdResult::CopyMismatch;
 }
 // Promotion is optional: if FAT rename is unavailable the byte-exact
 // staged file is safe to read for this trial. It is never executed or sent
 // based on its name alone. A pre-existing final file is not overwritten.
 if(!sd.exists(kPath))sd.rename(kTempPath,kPath);
 if(sd.exists(kPath)&&readVerified(sd,kPath,buffer))return SdResult::Verified;
 if(sd.exists(kTempPath)&&readVerified(sd,kTempPath,buffer))return SdResult::VerifiedStaged;
 return SdResult::CopyMismatch;
}
}
