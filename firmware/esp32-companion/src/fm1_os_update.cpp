// SPDX-License-Identifier: GPL-3.0-only
#include "fm1_os_update.h"
#include "fm1_os_protocol.h"
#include "fm1dock_session.h"
#include <Arduino.h>
#include <tusb.h>
#include <mutex>

namespace nexus::fm1os {
namespace {
constexpr uint8_t kNone=255;
constexpr uint16_t kVendor=0x1209, kAppPid=1, kLoaderPid=2;
constexpr unsigned kMaxMidi=4;
struct Endpoint {
  uint16_t vid=0,pid=0;
  Port path{};
  bool present=false;
};
struct Link {
  uint32_t epoch;
  uint8_t count,index;
  Endpoint ep;
  bool is(uint16_t pid) const { return count==1 && ep.vid==kVendor && ep.pid==pid; }
};
std::mutex lock;
Endpoint devices[kMaxMidi]{};
uint32_t epoch=0;
uint8_t queue[64][4]{};
unsigned head=0,queued=0;
bool overflow=false;
uint8_t listener=kNone;
Link current() {
  std::lock_guard<std::mutex> guard(lock);
  Link l{epoch,0,kNone,{}};
  for (uint8_t i=0;i<kMaxMidi;++i) {
    if (!devices[i].present) continue;
    ++l.count; l.index=i; l.ep=devices[i];
  }
  return l;
}
void listen(uint8_t index) {
  std::lock_guard<std::mutex> guard(lock);
  listener=index;
  head=queued=0;
  overflow=false;
}
void changed() {
  ++epoch; listener=kNone; head=queued=0; overflow=false;
}

Step state=Step::Idle;
const char* detail="CHECK FM1 AND RELEASE";
Link bound{};
uint32_t since=0, lastFrame=0, lastQuery=0;
uint32_t inventory=0;
unsigned modules=0, percent=0, currentMinor=0, queries=0;
char version[17]{};
bool resume=false, started=false;
Release remote{};
uint8_t* image=nullptr;
channel::Progress repaint=nullptr;
wire::Decoder decoder;
wire::Ranges ranges;
uint8_t reply[wire::kMaxReply]{};

void move(Step next, const char* text) {
  state=next; detail=text; since=millis(); percent=0;
}
void discard() {
  listen(kNone);
  if (image) channel::releaseImage(image);
  image=nullptr;
}
void stop(const char* reason) {
  discard();
  move(started ? Step::Unconfirmed : Step::Error,reason);
}
bool send(const uint8_t* p, size_t n) {
  std::lock_guard<std::mutex> guard(lock);
  if (!n || epoch!=bound.epoch || listener!=bound.index || overflow ||
      !tuh_midi_mounted(bound.index)) return false;
  const uint32_t written=tuh_midi_stream_write(bound.index,0,p,n);
  tuh_midi_write_flush(bound.index);
  return written==n;
}

bool inventoryOf(uint32_t& fingerprint) {
  if (!dock::readyForOsCheck(bound.index) || strcmp(dock::boardName(),"FM-1") ||
      strcmp(dock::modelName(),"FM-1") || dock::flashIdValue()!=0x856014 ||
      dock::protocolVersion()!=1 || dock::abiVersion()!=2 || dock::moduleCount()<2)
    return false;
  // Only use on a known resident with the original SINE/KEYS and healthy
  // deployed synths in the separate plain add-on area. No automatic removal.
  fingerprint=2166136261u;
  auto mix=[&](uint32_t v){fingerprint=(fingerprint^v)*16777619u;};
  for (uint8_t i=0;i<dock::moduleCount();++i) {
    dock::Module m{};
    if (!dock::moduleAt(i,m) || m.index!=i || m.state) return false;
    if (i==0 && (m.kind!=0 || strcmp(m.name,"SINE"))) return false;
    if (i==1 && (m.kind!=1 || strcmp(m.name,"KEYS"))) return false;
    mix(i); mix(m.kind);
    for (char c:m.name) mix(uint8_t(c));
    if (i<2) continue;
    if (m.kind!=2 || m.address<0x01ffc000u) return false;
    const uint32_t off=m.address-0x01ffc000u;
    if (off<0x96000 || off>=0xe0000 || off%4096 || !m.size || m.size>0xe0000-off)
      return false;
    mix(m.address); mix(m.size); mix(m.version);
  }
  return true;
}
unsigned residentVersion() {
  const char* v=dock::firmwareVersion();
  const char* b=dock::firmwareBuild();
  if (!strcmp(v,"NEXUS OS 0.1") && !strcmp(b,"2358f4f+")) return 1;
  if (strncmp(v,"NEXUS OS 0.",11) || strlen(v)<12 || strlen(v)>13) return 0;
  unsigned minor=0;
  for (const char* p=v+11;*p;++p) {
    if (*p<'0' || *p>'9') return 0;
    minor=minor*10+unsigned(*p-'0');
  }
  if (minor<2 || v[11]=='0') return 0;
  char prefix[9];
  snprintf(prefix,sizeof(prefix),"NX%02u-P",minor);
  if (strncmp(b,prefix,6) || !b[6] || strspn(b+6,"0123456789")!=strlen(b+6)) return 0;
  return minor;
}
void query(Step next, const char* text) {
  move(next,text);
  decoder={}; queries=0;
  listen(bound.index);
}
void inspected() {
  uint32_t fingerprint=0;
  if (!inventoryOf(fingerprint)) {
    stop(dock::flashIdValue()!=0x856014 ? "UNSUPPORTED FLASH" : "CHECK FM1 MODULES OR MODEL");
    return;
  }
  if (state==Step::Readback) {
    if (strcmp(remote.version,dock::firmwareVersion()) || strcmp(remote.id,dock::firmwareBuild())) {
      stop("OS VERSION NOT CONFIRMED"); return;
    }
    if (fingerprint!=inventory || modules!=dock::moduleCount()) {
      stop("OS UPDATED - CHECK SYNTH LIST"); return;
    }
    strlcpy(version,remote.version,sizeof(version));
    journal::clear();
    discard();
    move(Step::Verified,"OS AND SYNTH LIST VERIFIED");
    return;
  }
  if (state==Step::Recheck) {
    if (inventory!=fingerprint || modules!=dock::moduleCount() || residentVersion()!=currentMinor ||
        strcmp(version,dock::firmwareVersion())) {
      stop("FM1 CHANGED - CHECK AGAIN"); return;
    }
    query(Step::Reidentify,"RECHECKING USB ID");
    return;
  }
  currentMinor=residentVersion();
  if (!currentMinor) { stop("UNSUPPORTED NEXUS OS BUILD"); return; }
  strlcpy(version,dock::firmwareVersion(),sizeof(version));
  modules=dock::moduleCount(); inventory=fingerprint;
  query(Step::Identify,"CHECKING FM1 UPDATER");
}
void answerIdentity(const wire::Message& m) {
  bool loader=state==Step::FindLoader || (resume && state!=Step::FindApp);
  if (!queries || strcmp(m.identity,loader ? kLoader : kProduct)) {
    stop("WRONG FM1 UPDATE ID"); return;
  }
  if (state==Step::Identify) {
    listen(kNone);
    if (!resume) {
      Release r{};
      if (const char* error=channel::latest(r)) { stop(error); return; }
      if (current().epoch!=bound.epoch) { stop("LINK CHANGED - CHECK AGAIN"); return; }
      remote=r;
      if (remote.minor<=currentMinor) {
        if (remote.minor==currentMinor && strcmp(remote.id,dock::firmwareBuild())) {
          stop("UNRECOGNIZED FM1 BUILD"); return;
        }
        move(Step::Current,"NO NEWER FM1 RELEASE"); return;
      }
    }
    move(Step::Available,resume ? "PENDING UPDATE FOUND" : "FM1 VERIFIED - UPDATE FOUND");
    return;
  }
  if (state==Step::FindApp) {
    listen(kNone);
    dock::begin(bound.index);
    move(Step::Readback,"READING VERSION AND SYNTHS");
    return;
  }
  if (!image || (state!=Step::Reidentify && state!=Step::FindLoader)) {
    stop("UPDATE STATE ERROR"); return;
  }
  started=true;
  ranges={0,loader};
  if (!send(wire::kUpgrade,sizeof(wire::kUpgrade))) { stop("USB START FAILED"); return; }
  move(loader?Step::Write:Step::Stage,loader?"WRITING FM1 OS":"STAGING FM1 LOADER");
  lastFrame=since;
}
void answerRead(const wire::Message& m) {
  using wire::Answer;
  const auto action=ranges.accept(m.address,m.length);
  if (!image || action==Answer::Reject) { stop("INVALID FM1 REQUEST"); return; }
  static const uint8_t success[8]={'s','u','c','c','e','s','s',0}, zeros[8]={};
  const uint8_t* source=action==Answer::Bytes ? image+m.address :
                        action==Answer::Finish ? success : zeros;
  if (action==Answer::Finish && !ranges.writing) {
    // Save the exact release and expected port before the loader takes over.
    // Its separate identity alone must never authorize an arbitrary resume.
    if (!journal::save({remote,bound.ep.path,inventory,modules})) {
      stop("CANNOT SAVE RESUME RECORD"); return;
    }
  }
  const size_t n=wire::response(m.address,source,m.length,reply);
  if (!send(reply,n)) { stop("USB SEND INCOMPLETE"); return; }
  lastFrame=millis();
  percent=unsigned(ranges.delivered*100/ranges.total());
  if (action==Answer::Conflict) { stop("FM1 REFUSED - ADD-ON CONFLICT"); return; }
  if (action==Answer::Finish) {
    listen(kNone);
    if (ranges.writing) move(Step::WaitApp,"WAITING FOR FM1 RESTART");
    else move(Step::WaitLoader,"WAITING FOR UPDATE LOADER");
  }
}
void reenumerate(Link link) {
  const bool loader=state==Step::WaitLoader;
  if (millis()-since>45000u) { stop("FM1 RECONNECT TIMEOUT"); return; }
  const uint32_t changes=link.epoch-bound.epoch;
  if (!changes || (changes==1 && !link.count)) return;
  if (changes!=2 || !link.is(loader?kLoaderPid:kAppPid) || !(link.ep.path==bound.ep.path)) {
    stop("USB DEVICE OR PORT CHANGED"); return;
  }
  bound=link;
  if (loader) query(Step::FindLoader,"CHECKING LOADER ID");
  else query(Step::FindApp,"CHECKING RESTARTED FM1");
}
void showProgress(unsigned p) {
  if (p>=percent+5 || p==100) { percent=p; if (repaint) repaint(p); }
}
} // namespace

void attach(uint8_t i, uint16_t vid, uint16_t pid, Port path) {
  std::lock_guard<std::mutex> guard(lock);
  if (i<kMaxMidi) { devices[i]={vid,pid,path,true}; changed(); }
}
void detach(uint8_t i) {
  std::lock_guard<std::mutex> guard(lock);
  if (i<kMaxMidi && devices[i].present) { devices[i]={}; changed(); }
}
bool receive(uint8_t i,const uint8_t* data,uint32_t n) {
  std::lock_guard<std::mutex> guard(lock);
  if (listener!=i || !data) return false;
  for (uint32_t k=0;k+4<=n;k+=4) {
    if (data[k]<4 || data[k]>7) continue;
    if (queued==64) { overflow=true; return true; }
    memcpy(queue[(head+queued)%64],data+k,4); ++queued;
  }
  return true;
}

Step step(){return state;}
const char* status(){return detail;}
unsigned progress(){return percent;}
unsigned synthCount(){return modules;}
const char* installed(){return version;}
const char* target(){return remote.version;}
bool resuming(){return resume;}
void setProgressCallback(channel::Progress cb){repaint=cb;}
bool busy() {
  return state==Step::Inspect || state==Step::Identify || state==Step::Download ||
         (state>=Step::Recheck && state<=Step::Readback);
}
bool ownsMidi() {
  // The range server must continue receiving packets while the FM1 is
  // staging the loader and writing the resident image.
  return state>=Step::Identify && state<=Step::FindApp;
}
void close() {
  if (busy()) return;
  discard(); remote={}; version[0]=0; modules=0; resume=false; started=false;
  move(Step::Idle,"CHECK FM1 AND RELEASE");
}
bool startCheck() {
  if (busy() || dock::trialActive()) return false;
  close(); bound=current();
  if (bound.is(kLoaderPid)) {
    Pending pending{};
    Release r{};
    if (!journal::read(pending) || !(bound.ep.path==pending.port) ||
        !pending.count || pending.count>32 || pending.release.digest[64] ||
        !r.configure(pending.release.minor,pending.release.build,pending.release.digest)) {
      stop("NO MATCHING RESUME RECORD"); return false;
    }
    remote=r; resume=true; inventory=pending.signature; modules=pending.count;
    strlcpy(version,"FM1 LOADER",sizeof(version));
    query(Step::Identify,"CHECKING PENDING UPDATE"); return true;
  }
  if (!bound.is(kAppPid)) { stop("CONNECT ONE NEXUS FM1 ONLY"); return false; }
  if (!dock::requestList()) { stop("WAIT FOR FM1 AND CHECK AGAIN"); return false; }
  move(Step::Inspect,"READING FM1 AND SYNTHS"); return true;
}
bool download() {
  if (state!=Step::Available) return false;
  if (current().epoch!=bound.epoch) { stop("LINK CHANGED - CHECK AGAIN"); return false; }
  move(Step::Download,"DOWNLOADING AND VERIFYING");
  if (repaint) repaint(0);
  if (const char* error=channel::fetch(remote,image,showProgress)) { stop(error); return false; }
  if (!image || current().epoch!=bound.epoch) { stop("LINK CHANGED - CHECK AGAIN"); return false; }
  move(Step::Ready,"PACKAGE VERIFIED IN RAM");
  return true;
}
bool acknowledgeBackup() {
  if (state!=Step::Ready || !image || current().epoch!=bound.epoch) return false;
  move(Step::Armed,"CONFIRM WITHIN 15 SECONDS");
  return true;
}
bool confirm() {
  if (state!=Step::Armed || !image || millis()-since>=15000 ||
      current().epoch!=bound.epoch || dock::trialActive()) return false;
  if (resume) query(Step::Reidentify,"RECHECKING FM1 LOADER");
  else {
    if (!dock::requestList()) { stop("CHECK FM1 AGAIN"); return false; }
    move(Step::Recheck,"RECHECKING FM1 AND SYNTHS");
  }
  return true;
}
void poll() {
  if (state==Step::Idle || state>=Step::Error) return;
  const Link link=current();
  if (state==Step::WaitApp || state==Step::WaitLoader) { reenumerate(link); return; }
  if (link.epoch!=bound.epoch) { stop("USB LINK CHANGED"); return; }
  const uint32_t elapsed=millis()-since;
  if (state==Step::Armed && elapsed>=15000) move(Step::Ready,"CONFIRMATION EXPIRED");
  if (state==Step::Inspect || state==Step::Recheck || state==Step::Readback) {
    if (dock::listComplete()) inspected();
    else if (elapsed>12000) stop("FM1 INFO TIMEOUT");
    return;
  }
  if (!ownsMidi()) return;
  const bool serving=state==Step::Stage || state==Step::Write;
  if (serving) {
    if (millis()-lastFrame>18000u || elapsed>240000u) { stop("FM1 TRANSFER TIMEOUT"); return; }
  } else {
    if (elapsed>12000u) { stop("FM1 ID TIMEOUT"); return; }
    // Give the returning FM1 its full two-second logo before the ID request.
    // The first TinyUSB write can still be busy immediately after enumeration;
    // treat that as a retryable condition instead of aborting the update check.
    const uint32_t settle=state==Step::Identify ? 250u :
                          state==Step::FindApp ? 2400u :
                          state==Step::FindLoader ? 450u : 40u;
    if ((!queries && elapsed>=settle) || (queries && millis()-lastQuery>=1200u && queries<5)) {
      lastQuery=millis();
      ++queries;
      if (!send(wire::kQuery,sizeof(wire::kQuery)) && queries>=5) {
        stop("ID REQUEST FAILED"); return;
      }
    }
  }
  for (unsigned i=0;i<64;++i) {
    uint8_t packet[4];
    bool bad=false;
    {
      std::lock_guard<std::mutex> guard(lock);
      bad=overflow;
      if (!bad) {
        if (!queued) return;
        memcpy(packet,queue[head],4); head=(head+1)%64; --queued;
      }
    }
    if (bad) { stop("FM1 RECEIVE OVERFLOW"); return; }
    wire::Message m{};
    if (!decoder.packet(packet,m)) continue;
    if (!serving && m.cmd==0x11) { answerIdentity(m); return; }
    if (serving && m.cmd==0x30) { answerRead(m); return; }
  }
}
} // namespace nexus::fm1os

