#include <Arduino.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <mbedtls/platform.h>
#include <Wire.h>
#include <SPI.h>
#include <SD_MMC.h>
#include <TFT_eSPI.h>
#include "hub_wifi.h"
#include "usb_host.h"
#include "fm1dock_session.h"
#include "fm1_package_validator.h"
#include "hub_service.h"
#include "ota_update.h"
#include "fm1_os_update.h"
#include "fm1_stock_install.h"
#include "dock_module_service.h"
#include "nexus_duo.h"
#include "nexus_splash.h"
#include <WiFi.h>
#include <Preferences.h>
#include <algorithm>

#ifndef TOUCH_SDA
#define TOUCH_SDA 16
#define TOUCH_SCL 15
#define TOUCH_RST 18
#define TOUCH_INT 17
#endif
#ifndef SD_CLK
#define SD_CLK 38
#define SD_CMD 40
#define SD_D0 39
#define SD_D1 41
#define SD_D2 48
#define SD_D3 47
#endif

namespace {
constexpr uint8_t TOUCH_ADDR = 0x38;
constexpr int SW = 240, SH = 320, HEADER_H = 42, NAV_Y = 278, NAV_TOUCH_Y = 268;
uint16_t BG=0x0841, PANEL=0x10A2, PANEL2=0x18E3, ACCENT=0x07FF;
uint16_t GREEN=0x3DCA, AMBER=0xFDC0, WHITE=0xFFFF, MUTED=0x9CF3;
TFT_eSPI tft;
Preferences preferences;
bool landscapeMode=false;
uint8_t displayBrightness=220;
bool darkTheme=true;
uint8_t startupPage=0;
bool startupTapToEnter=false;
bool startupLogoActive=false, startupLogoSawRelease=false;
uint32_t startupLogoAt=0;
constexpr uint32_t STARTUP_LOGO_MS=3000;
void drawStartupLogo(){
 tft.fillScreen(TFT_BLACK);
 // Reuse the exact FM1 palette/RLE asset, streaming one native RGB565 row.
 const int left=(tft.width()-NEXUS_SPLASH_W)/2;
 const int top=(tft.height()-NEXUS_SPLASH_H)/2-32;
 uint16_t pixels[NEXUS_SPLASH_W];
 uint32_t pos=0;
 const bool oldSwap=tft.getSwapBytes();
 tft.setSwapBytes(true);
 for(uint8_t code:nexus_splash_rle){
  uint32_t run=(code>>4)+1u;
  while(run-- && pos<NEXUS_SPLASH_W*NEXUS_SPLASH_H){
   pixels[pos%NEXUS_SPLASH_W]=nexus_splash_palette[code&15u];
   ++pos;
   if(pos%NEXUS_SPLASH_W==0)
    tft.pushImage(left,top+pos/NEXUS_SPLASH_W-1,NEXUS_SPLASH_W,1,pixels);
  }
 }
 tft.setSwapBytes(oldSwap);
 tft.setTextSize(2);
 tft.setTextColor(0x07FF,TFT_BLACK);
 const char* model="NEXUS-1";
 tft.setCursor((tft.width()-tft.textWidth(model))/2,top+NEXUS_SPLASH_H+12);
 tft.print(model);
 const int barX=(tft.width()-168)/2,barY=top+NEXUS_SPLASH_H+39;
 tft.fillRoundRect(barX,barY,168,5,2,0x07FF);
 tft.fillRoundRect(barX+84,barY,84,5,2,0xA11F);
 tft.setTextSize(1);
 tft.setTextColor(0xAD55,TFT_BLACK);
 const char* hint=startupTapToEnter?"TAP TO ENTER":"TAP TO ENTER / AUTO START";
 tft.setCursor((tft.width()-tft.textWidth(hint))/2,barY+16);
 tft.print(hint);
}
void applyTheme(){
 if(darkTheme){BG=0x0841;PANEL=0x10A2;PANEL2=0x18E3;ACCENT=0x07FF;GREEN=0x3DCA;AMBER=0xFDC0;WHITE=0xFFFF;MUTED=0x9CF3;}
 else{BG=0xFFFF;PANEL=0xEF7D;PANEL2=0xD69A;ACCENT=0x03BF;GREEN=0x2685;AMBER=0xB2A0;WHITE=0x0000;MUTED=0x4208;}
}
void applyBrightness(){analogWrite(TFT_BL,displayBrightness);}
class UiDisplay {
 TFT_eSPI& d;
 bool wide=false;
 int sx(int v) const { return wide ? (v*4+1)/3 : v; }
 int sy(int v) const { return wide ? (v*3+2)/4 : v; }
 int sw(int v) const { return wide ? max(1,(v*4+1)/3) : v; }
 int sh(int v) const { return wide ? max(1,(v*3+2)/4) : v; }
public:
 explicit UiDisplay(TFT_eSPI& display):d(display){}
 void setLandscape(bool value){wide=value;}
 void setTextSize(uint8_t n){d.setTextSize(n);}
 void setTextColor(uint16_t fg,uint16_t bg){d.setTextColor(fg,bg);}
 void setCursor(int x,int y){d.setCursor(sx(x),sy(y));}
 int textWidth(const String& v){return d.textWidth(v)/ (wide?1:1);}
 int textWidth(const char* v){return d.textWidth(v)/ (wide?1:1);}
 template<typename T> void print(const T& v){d.print(v);}
 void fillRoundRect(int x,int y,int w,int h,int r,uint32_t c){d.fillRoundRect(sx(x),sy(y),sw(w),sh(h),max(1,(r*3+2)/4),c);}
 void drawRoundRect(int x,int y,int w,int h,int r,uint32_t c){d.drawRoundRect(sx(x),sy(y),sw(w),sh(h),max(1,(r*3+2)/4),c);}
 void fillRect(int x,int y,int w,int h,uint32_t c){d.fillRect(sx(x),sy(y),sw(w),sh(h),c);}
 void drawFastHLine(int x,int y,int w,uint32_t c){d.drawFastHLine(sx(x),sy(y),sw(w),c);}
 void drawFastVLine(int x,int y,int h,uint32_t c){d.drawFastVLine(sx(x),sy(y),sh(h),c);}
 void fillCircle(int x,int y,int r,uint32_t c){d.fillCircle(sx(x),sy(y),max(1,(r*3+2)/4),c);}
 void drawCircle(int x,int y,int r,uint32_t c){d.drawCircle(sx(x),sy(y),max(1,(r*3+2)/4),c);}
 void drawLine(int x1,int y1,int x2,int y2,uint32_t c){d.drawLine(sx(x1),sy(y1),sx(x2),sy(y2),c);}
 void fillScreen(uint32_t c){d.fillScreen(c);}
};
UiDisplay ui(tft);
nexus::hub::WifiService wifiService;
nexus::hub::FirmwareHubService firmwareHub;
nexus::ota::OtaUpdate otaUpdater;
nexus::modules::Service dockModuleService;
enum class Page:uint8_t { Home, Dock, NexusOS, SdModules, SwapSelect, Swap, Tests, SD, Hub, HubDetail, XY, Music, MidiSettings, Settings, Wifi, Display, Appearance, Startup, UsbSettings, Recovery, TouchCal, Update, Fm1Update, Network, TouchDiag };
uint8_t nexusModulePage=0;
bool trialFileChecked=false,trialInstallArmed=false;
uint32_t trialArmedAt=0;
bool useDuo=false;
uint8_t* trialFileBytes=nullptr;
uint32_t trialFileSize=0;
String trialFileName=nexus::modules::kFminiName;
String trialFileMessage="DOWNLOAD REAL DOCK MODULE";
enum class SwapFamily:uint8_t { Fm1, Smk37, Other };
SwapFamily swapFamily=SwapFamily::Fm1;
std::vector<String> swapFm1Files,swapSmk37Files,swapOtherFiles,swapFirmwareFiles;
Page detailReturnPage=Page::Hub;
enum class WifiField:uint8_t { SSID, Password };
WifiField wifiField=WifiField::SSID;
String wifiSsid="", wifiPassword="";
bool wifiShowPassword = false;
bool wifiUpper=false;
uint8_t wifiKeyboardMode=0; // 0=letters, 1=numbers, 2=symbols
bool wifiShowNetworks=true;
bool wifiScanRunning=false;
int wifiScanCount=-1;
uint32_t lastWifiPaint=0;
Page page=Page::Home;
bool wasDown=false;
// Hub list touch gesture state: distinguish a tap from a vertical swipe.
bool hubListGesture=false, hubListMoved=false;
bool swapListGesture=false, swapListMoved=false;
bool settingsListGesture=false, settingsListMoved=false;
int settingsTouchStartY=0, settingsTouchLastY=0;
int hubListTouchStartX=0, hubListTouchStartY=0, hubListTouchLastY=0;
int swapListTouchStartX=0, swapListTouchStartY=0, swapListTouchLastY=0;
uint32_t lastTap=0, touchReadyAt=0;
int px=120, py=185;
bool sdReady=false, sdTried=false, touchBusSeen=false;
uint8_t touchId=0;
uint32_t touchReads=0;
int lastRawTouchX=0,lastRawTouchY=0,lastMappedTouchX=0,lastMappedTouchY=0;
bool lastTouchContact=false;
void drawPage();
struct RawTouchPoint { int x=0; int y=0; };
RawTouchPoint touchCalRaw[4];
constexpr int TOUCH_CAL_X[4]={28,212,212,28};
constexpr int TOUCH_CAL_Y[4]={72,72,248,248};
uint8_t touchCalStep=0;
bool touchCalSaved=false;
bool touchCalValid=false;
bool touchCalForLandscape=false;
float touchCalA=1.0f,touchCalB=0.0f,touchCalC=0.0f;
float touchCalD=0.0f,touchCalE=1.0f,touchCalF=0.0f;
String touchCalMessage="Tap each target carefully.";
String sdMessage="Not checked";
uint64_t sdTotal=0, sdUsed=0;
uint16_t hubScrollIndex=0;
uint8_t settingsScrollIndex=0;
bool hubShowSd=false;
uint32_t lastHubAutoFetchAt=0;
bool hubAutoFetchAttempted=false;
std::vector<String> sdFirmwareFiles;
nexus::hub::FirmwareEntry selectedHubEntry;
String selectedSdFirmwarePath;
String selectedSdFirmwareProduct;
uint32_t selectedSdFirmwareSize=0;
bool selectedSdFirmwareValid=false;
bool selectedSdValidationAttempted=false;
nexus::fm1pkg::ValidationResult selectedSdValidation;
enum class Fm1InstallUi:uint8_t { Idle, NeedsFm1, EnteringRom, WaitingRom, RomReady, Failed };
Fm1InstallUi fm1InstallUi=Fm1InstallUi::Idle;
uint32_t fm1InstallStartedAt=0;
bool sdDeleteArmed=false;
bool sdFirmwareFolderFound=false;
bool sdRescanPending=false;
bool sdBatchValidationRunning=false;
uint16_t sdBatchValidationIndex=0,sdBatchValidCount=0,sdBatchRejectedCount=0;
uint32_t sdBatchLastStepAt=0;
void scanSdFirmwareFolder(const String& startFolder,uint8_t startDepth){
 // Walk the SD tree iteratively. Keeping only one directory handle open avoids
 // exhausting the ESP32 VFS file-descriptor limit on deeply nested folders.
 std::vector<String> pendingFolders;
 std::vector<uint8_t> pendingDepths;
 pendingFolders.push_back(startFolder);
 pendingDepths.push_back(startDepth);
 for(size_t folderIndex=0;folderIndex<pendingFolders.size();++folderIndex){
  const String folder=pendingFolders[folderIndex];
  const uint8_t depth=pendingDepths[folderIndex];
  if(depth>6)continue;
  File dir=SD_MMC.open(folder);
  if(!dir||!dir.isDirectory()){if(dir)dir.close();continue;}
  File file=dir.openNextFile();
  while(file){
   String entryName=String(file.name());
   const bool isDirectory=file.isDirectory();
   String fullPath=entryName.startsWith("/")?entryName:
     (folder=="/"?String("/") + entryName:(folder.endsWith("/")?folder+entryName:folder+"/"+entryName));
   file.close();
   if(isDirectory){
    if(depth<6){pendingFolders.push_back(fullPath);pendingDepths.push_back(depth+1);}
   }else{
    String lower=fullPath;lower.toLowerCase();
    if(lower.endsWith(".fwsc"))sdFirmwareFiles.push_back(fullPath);
   }
   file=dir.openNextFile();
  }
  dir.close();
  if((folderIndex&7)==0)yield();
 }
}

bool readSdPackageHeader(const String& path,String& product,uint32_t& fileSize){
 if(firmwareHub.state()==nexus::hub::HubState::Downloading)return false;
 File file=SD_MMC.open(path,FILE_READ);
 if(!file)return false;
 constexpr uint32_t MIN_PACKAGE_SIZE=0x30*20;
 constexpr uint32_t MAX_PACKAGE_SIZE=16UL*1024UL*1024UL;
 constexpr size_t BLOCK=0x30, KEEP=0x2F, BASE_BLOCKS=20, MAX_BLOCKS=64;
 const uint32_t initialSize=static_cast<uint32_t>(file.size());
 fileSize=initialSize;
 // Header inspection is read-only and bounded. A filename or a partial
 // header must never be enough to classify a package as identified.
 if(initialSize<MIN_PACKAGE_SIZE||initialSize>MAX_PACKAGE_SIZE){
  file.close();return false;
 }
 uint8_t head[MAX_BLOCKS*BLOCK];
 const size_t need=BASE_BLOCKS*BLOCK;
 const size_t got=file.read(head,need);
 const uint32_t finalSize=static_cast<uint32_t>(file.size());
 file.close();
 // Require the complete identity header and a stable file length for this
 // inspection pass. Full image integrity is validated by a later stage.
 if(got!=need||finalSize!=initialSize)return false;
 auto marker=[&](uint32_t k)->int{return (k+1)*BLOCK<=got?head[k*BLOCK+KEEP]:-1;};
 auto idChar=[](uint8_t m,uint32_t i)->bool{uint8_t ch=static_cast<uint8_t>(m-i-1);return ch>=0x20&&ch<0x7F;};
 uint32_t ids=BASE_BLOCKS;
 for(int m;ids<MAX_BLOCKS&&(m=marker(ids))>=0&&m!=0x7D&&idChar(static_cast<uint8_t>(m),ids);)ids++;
 if(ids>BASE_BLOCKS&&marker(ids)!=0x7D)ids=BASE_BLOCKS;
 product="";
 for(uint32_t i=0;i<ids;i++){
  const uint8_t m=head[i*BLOCK+KEEP];
  if(m==0x7D)continue;
  if(!idChar(m,i))return false;
  product+=static_cast<char>(static_cast<uint8_t>(m-i-1));
 }
 return !product.isEmpty();
}

const char* swapFamilyName(SwapFamily family){return family==SwapFamily::Fm1?"FM1":family==SwapFamily::Smk37?"SMK-37":"OTHER / UNKNOWN";}
SwapFamily classifyPackageProduct(String product){
 product.trim();if(product.startsWith("ota-")||product.startsWith("OTA-"))product=product.substring(4);
 if(product.startsWith("FM-1"))return SwapFamily::Fm1;
 if(product.startsWith("SMK-37")||product.startsWith("MKE-P37"))return SwapFamily::Smk37;
 return SwapFamily::Other;
}
void rebuildSwapLibraries(){
 swapFm1Files.clear();swapSmk37Files.clear();swapOtherFiles.clear();
 for(const String& path:sdFirmwareFiles){String product;uint32_t size=0;
  if(!readSdPackageHeader(path,product,size)){swapOtherFiles.push_back(path);continue;}
  const SwapFamily family=classifyPackageProduct(product);
  if(family==SwapFamily::Fm1)swapFm1Files.push_back(path);
  else if(family==SwapFamily::Smk37)swapSmk37Files.push_back(path);
  else swapOtherFiles.push_back(path);
 }
}
void selectSwapLibrary(SwapFamily family){
 swapFamily=family;
 swapFirmwareFiles=family==SwapFamily::Fm1?swapFm1Files:family==SwapFamily::Smk37?swapSmk37Files:swapOtherFiles;
 hubScrollIndex=0;sdBatchValidationRunning=false;sdBatchValidationIndex=0;sdBatchValidCount=0;sdBatchRejectedCount=0;
 page=Page::Swap;drawPage();
}


void scanSdFirmwareFiles(){
 // Catalogue fetches and package downloads share SD_MMC; defer enumeration
 // until the background Hub task releases the filesystem.
 if(firmwareHub.busy()){sdRescanPending=true;return;}
 sdRescanPending=false;
 sdFirmwareFiles.clear();sdFirmwareFolderFound=false;
 if(!sdReady)return;
 File root=SD_MMC.open("/");
 if(!root||!root.isDirectory()){if(root)root.close();return;}
 root.close();sdFirmwareFolderFound=true;
 // Index every .fwsc package on the card, not only files under /fm1.
 // This also discovers packages copied manually into other SD folders.
 scanSdFirmwareFolder("/",0);
 std::sort(sdFirmwareFiles.begin(),sdFirmwareFiles.end(),[](const String&a,const String&b){return a.compareTo(b)<0;});
 Serial.printf("[NEXUS][SD] Indexed %u FM1 package(s) across SD card\\n",
               static_cast<unsigned>(swapFirmwareFiles.size()));
}

const char* pageName(Page p) {
 switch(p){case Page::Home:return "HOME";case Page::Dock:return "SWAP FIRMWARE";case Page::NexusOS:return "NEXUS OS";case Page::SdModules:return "SD MODULES";case Page::SwapSelect:return "SELECT DEVICE LIBRARY";case Page::Swap:return "SWAP LIBRARY";case Page::Tests:return "HARDWARE TEST";case Page::SD:return "SD CARD";case Page::Hub:return "FIRMWARE HUB";case Page::HubDetail:return "FIRMWARE DETAILS";case Page::XY:return "XY CONTROL";case Page::Music:return "MUSIC";case Page::MidiSettings:return "MIDI CONTROL";case Page::Settings:return "SETTINGS";case Page::Wifi:return "WI-FI";case Page::Display:return "DISPLAY";case Page::Appearance:return "BRIGHTNESS & THEME";case Page::Startup:return "STARTUP & NAVIGATION";case Page::UsbSettings:return "USB & COMPUTER";case Page::Recovery:return "FM1 BACKUP & RECOVERY";case Page::TouchCal:return "TOUCH CALIBRATION";case Page::Update:return "FIRMWARE UPDATE";case Page::Fm1Update:return "FM1 OS UPDATE";case Page::Network:return "NETWORK";case Page::TouchDiag:return "TOUCH DIAGNOSTICS";}
 return "NEXUS-1";
}
void label(const String&s,int x,int y,uint8_t size,uint16_t color,uint16_t bg=PANEL){
 ui.setTextSize(size);ui.setTextColor(color,bg);ui.setCursor(x,y);ui.print(s);
}
void panel(int x,int y,int w,int h,uint16_t c=PANEL){ui.fillRoundRect(x,y,w,h,8,c);}
void header(){
 ui.fillRect(0,0,SW,HEADER_H,TFT_BLACK);
 label("NEXUS-1",12,8,2,ACCENT,TFT_BLACK);
 panel(177,8,53,25,nexus::usb::fm1Detected()?0x1A64:0x4200);
 label(nexus::usb::fm1Detected()?"FM1 +":"FM1 -",184,16,1,nexus::usb::fm1Detected()?GREEN:AMBER,nexus::usb::fm1Detected()?0x1A64:0x4200);
 ui.drawFastHLine(0,HEADER_H-1,SW,ACCENT);
}
void nav(){
 ui.fillRect(0,NAV_Y,SW,SH-NAV_Y,TFT_BLACK);
 const char* names[]={"HOME","SWAP","HUB","MUSIC","SET","NETWORK"};
 const Page pages[]={Page::Home,Page::Dock,Page::Hub,Page::Music,Page::Settings,Page::Network};
 for(int i=0;i<6;i++){
  const int x=i*40;const bool a=page==pages[i] || (i==1&&(page==Page::NexusOS||page==Page::SdModules||page==Page::Swap||page==Page::SwapSelect||page==Page::HubDetail)) || (i==3&&page==Page::XY) || (i==4&&(page==Page::Update||page==Page::Fm1Update));
  const uint16_t ink=a?ACCENT:MUTED;
  if(a)ui.fillRoundRect(x+1,NAV_Y+3,38,36,5,PANEL2);
  const int cx=x+20,cy=NAV_Y+13;
  if(i==0){ui.drawLine(cx-7,cy,cx,cy-6,ink);ui.drawLine(cx,cy-6,cx+7,cy,ink);ui.drawRoundRect(cx-5,cy-1,10,10,1,ink);ui.fillRect(cx-1,cy+4,3,5,ink);}
  else if(i==1){ui.drawFastVLine(cx-4,cy-7,14,ink);ui.drawFastVLine(cx+4,cy-7,14,ink);ui.drawLine(cx-8,cy-3,cx-4,cy-7,ink);ui.drawLine(cx-1,cy-3,cx-4,cy-7,ink);ui.drawLine(cx+1,cy+3,cx+4,cy+7,ink);ui.drawLine(cx+8,cy+3,cx+4,cy+7,ink);}
  else if(i==2){ui.drawCircle(cx-4,cy,4,ink);ui.drawCircle(cx+1,cy-3,5,ink);ui.drawCircle(cx+6,cy+1,3,ink);ui.drawFastHLine(cx-7,cy+5,15,ink);}
  else if(i==3){ui.drawFastVLine(cx+3,cy-8,15,ink);ui.drawFastHLine(cx-3,cy+7,7,ink);ui.fillCircle(cx-4,cy+7,3,ink);ui.drawLine(cx+3,cy-8,cx+8,cy-6,ink);}
  else if(i==4){ui.drawCircle(cx,cy,5,ink);ui.fillCircle(cx,cy,2,ink);ui.drawFastHLine(cx-8,cy,3,ink);ui.drawFastHLine(cx+6,cy,3,ink);ui.drawFastVLine(cx,cy-8,3,ink);ui.drawFastVLine(cx,cy+6,3,ink);}
  else{ui.drawCircle(cx-5,cy-4,3,ink);ui.drawCircle(cx+5,cy-4,3,ink);ui.drawCircle(cx,cy+6,3,ink);ui.drawLine(cx-3,cy-2,cx-1,cy+3,ink);ui.drawLine(cx+3,cy-2,cx+1,cy+3,ink);}
  ui.setTextSize(1);ui.setTextColor(a?ACCENT:MUTED,a?PANEL2:TFT_BLACK);
  const char* navLabel=(i==5)?"NET":names[i];
  ui.setCursor(x+(40-ui.textWidth(navLabel))/2,NAV_Y+27);ui.print(navLabel);
 }
}
void rowStatus(int y,const char* name,bool ok,const String& detail){
 panel(10,y,220,36);
 label(name,18,y+6,1,WHITE);
 label(ok?"OK":"CHECK",164,y+6,1,ok?GREEN:AMBER);
 label(detail,18,y+21,1,MUTED);
}
bool rawTouchRead(int& x,int& y){
 uint8_t r[13];
 Wire.beginTransmission(TOUCH_ADDR);Wire.write(0x02);
 if(Wire.endTransmission(false)!=0 || Wire.requestFrom(TOUCH_ADDR,(uint8_t)13)!=13)return false;
 for(uint8_t &b:r)b=Wire.read();
 if(!(r[0]&0x0F))return false;
 const uint8_t*p=r+1;
 if((p[0]>>6)==1)return false;
 x=((p[0]&0x0F)<<8)|p[1];
 y=((p[2]&0x0F)<<8)|p[3];
 touchId=p[2]>>4;touchReads++;
 return true;
}
bool touchRead(int& x,int& y){
 // FT6336 can report a noisy first frame at touch-down. Take three short
 // samples and accept the contact only when at least two agree that a finger
 // is present; use the median coordinates to reject a single bad frame.
 int samplesX[3],samplesY[3];uint8_t count=0;
 for(uint8_t i=0;i<3;i++){
  int rx=0,ry=0;
  if(rawTouchRead(rx,ry)){samplesX[count]=rx;samplesY[count]=ry;count++;}
  if(i<2)delay(2);
 }
 if(count<2){lastTouchContact=false;return false;}
 for(uint8_t i=0;i<count;i++)for(uint8_t j=i+1;j<count;j++){
  if(samplesX[j]<samplesX[i]){int t=samplesX[i];samplesX[i]=samplesX[j];samplesX[j]=t;}
  if(samplesY[j]<samplesY[i]){int t=samplesY[i];samplesY[i]=samplesY[j];samplesY[j]=t;}
 }
 const int rawX=samplesX[count/2],rawY=samplesY[count/2];
 lastRawTouchX=rawX;lastRawTouchY=rawY;lastTouchContact=true;
 if(touchCalValid){
  x=static_cast<int>(lroundf(touchCalA*rawX+touchCalB*rawY+touchCalC));
  y=static_cast<int>(lroundf(touchCalD*rawX+touchCalE*rawY+touchCalF));
 }else if(landscapeMode){
  // In landscape, FT6336 raw X increases from the physical bottom edge
  // toward the top edge. Reverse it so UI Y increases down the display.
  x=rawY*SW/320;
  y=(239-rawX)*SH/240;
 }else{x=rawX;y=rawY;}
 x=constrain(x,0,SW-1);y=constrain(y,0,SH-1);
 lastMappedTouchX=x;lastMappedTouchY=y;
 return true;
}
void loadTouchCalibration(){
 preferences.begin("nexus1",true);
 const char* suffix=landscapeMode?"W":"P";
 String validKey=String("tcValid")+suffix;
 String keyA=String("tcA")+suffix,keyB=String("tcB")+suffix,keyC=String("tcC")+suffix;
 String keyD=String("tcD")+suffix,keyE=String("tcE")+suffix,keyF=String("tcF")+suffix;
 touchCalValid=preferences.getBool(validKey.c_str(),false);
 touchCalForLandscape=landscapeMode;
 if(touchCalValid){
  touchCalA=preferences.getFloat(keyA.c_str(),1);touchCalB=preferences.getFloat(keyB.c_str(),0);touchCalC=preferences.getFloat(keyC.c_str(),0);
  touchCalD=preferences.getFloat(keyD.c_str(),0);touchCalE=preferences.getFloat(keyE.c_str(),1);touchCalF=preferences.getFloat(keyF.c_str(),0);
 }
 preferences.end();
}
bool solveTouchCalibration(){
 const float x0=touchCalRaw[0].x,y0=touchCalRaw[0].y;
 const float x1=touchCalRaw[1].x,y1=touchCalRaw[1].y;
 const float x3=touchCalRaw[3].x,y3=touchCalRaw[3].y;
 const float det=(x1-x0)*(y3-y0)-(x3-x0)*(y1-y0);
 if(fabsf(det)<100.0f)return false;
 const float u0=TOUCH_CAL_X[0],v0=TOUCH_CAL_Y[0];
 const float u1=TOUCH_CAL_X[1],v1=TOUCH_CAL_Y[1];
 const float u3=TOUCH_CAL_X[3],v3=TOUCH_CAL_Y[3];
 touchCalA=((u1-u0)*(y3-y0)-(u3-u0)*(y1-y0))/det;
 touchCalB=((u3-u0)*(x1-x0)-(u1-u0)*(x3-x0))/det;
 touchCalC=u0-touchCalA*x0-touchCalB*y0;
 touchCalD=((v1-v0)*(y3-y0)-(v3-v0)*(y1-y0))/det;
 touchCalE=((v3-v0)*(x1-x0)-(v1-v0)*(x3-x0))/det;
 touchCalF=v0-touchCalD*x0-touchCalE*y0;
 const float checkX=touchCalA*touchCalRaw[2].x+touchCalB*touchCalRaw[2].y+touchCalC;
 const float checkY=touchCalD*touchCalRaw[2].x+touchCalE*touchCalRaw[2].y+touchCalF;
 if(hypotf(checkX-TOUCH_CAL_X[2],checkY-TOUCH_CAL_Y[2])>42.0f)return false;
 preferences.begin("nexus1",false);
 const char* suffix=landscapeMode?"W":"P";
 String validKey=String("tcValid")+suffix;
 String keyA=String("tcA")+suffix,keyB=String("tcB")+suffix,keyC=String("tcC")+suffix;
 String keyD=String("tcD")+suffix,keyE=String("tcE")+suffix,keyF=String("tcF")+suffix;
 preferences.putBool(validKey.c_str(),true);
 preferences.putFloat(keyA.c_str(),touchCalA);preferences.putFloat(keyB.c_str(),touchCalB);preferences.putFloat(keyC.c_str(),touchCalC);
 preferences.putFloat(keyD.c_str(),touchCalD);preferences.putFloat(keyE.c_str(),touchCalE);preferences.putFloat(keyF.c_str(),touchCalF);
 preferences.end();
 touchCalForLandscape=landscapeMode;
 touchCalValid=true;
 return true;
}
void captureTouchCalibration(){
 if(touchCalStep>=4)return;
 // Sample several frames while the finger is held still. A single FT6336
 // frame can be noisy during touch-down, especially near the screen edges.
 int samplesX[5],samplesY[5];
 uint8_t count=0;
 for(uint8_t i=0;i<5;i++){
  int sx=0,sy=0;
  if(rawTouchRead(sx,sy)){samplesX[count]=sx;samplesY[count]=sy;count++;}
  delay(8);
 }
 if(count<4){
  touchCalMessage="Hold on the target and tap again.";
  drawPage();
  return;
 }
 for(uint8_t i=0;i<count;i++){
  for(uint8_t j=i+1;j<count;j++){
   if(samplesX[j]<samplesX[i]){int t=samplesX[i];samplesX[i]=samplesX[j];samplesX[j]=t;}
   if(samplesY[j]<samplesY[i]){int t=samplesY[i];samplesY[i]=samplesY[j];samplesY[j]=t;}
  }
 }
 touchCalRaw[touchCalStep].x=samplesX[count/2];
 touchCalRaw[touchCalStep].y=samplesY[count/2];
 touchCalStep++;
 if(touchCalStep==4){
  if(solveTouchCalibration()){touchCalSaved=true;touchCalMessage="Calibration saved successfully.";}
  else{touchCalStep=0;touchCalMessage="Points did not match. Try again.";}
 }else{
  touchCalMessage="Point captured. Move to the next target.";
 }
 drawPage();
}
void checkSD(){
 sdTried=true;
 // Keep a healthy mounted card alive; remounting on every screen visit can
 // interrupt the Hub cache and local firmware browser.
 if(sdReady && SD_MMC.cardType()!=CARD_NONE){
  sdTotal=SD_MMC.totalBytes();sdUsed=SD_MMC.usedBytes();
  sdMessage="Card mounted";
  return;
 }
 if(firmwareHub.busy()){
  sdMessage="Hub operation active; SD mount queued";
  sdRescanPending=true;
  return;
 }
 sdReady=false;sdMessage="Mounting card...";
 SD_MMC.setPins(SD_CLK,SD_CMD,SD_D0,SD_D1,SD_D2,SD_D3);
 sdReady=SD_MMC.begin("/sdcard",false);
 if(!sdReady){
  SD_MMC.setPins(SD_CLK,SD_CMD,SD_D0);
  sdReady=SD_MMC.begin("/sdcard",true);
 }
 if(sdReady){
  sdTotal=SD_MMC.totalBytes();sdUsed=SD_MMC.usedBytes();
  sdMessage=String(SD_MMC.cardType()==CARD_NONE?"No card":"Card mounted");
  firmwareHub.begin(true);
  dockModuleService.begin(true);
 }else sdMessage="Mount failed / no card";
 Serial.printf("[NEXUS] SD: %s\n",sdMessage.c_str());
}
void drawHome(){
 panel(10,54,220,66);ui.drawRoundRect(10,54,220,66,8,ACCENT);
 label("FM1 CONNECTION",20,64,1,MUTED);
 label(nexus::usb::state()==nexus::usb::State::Fm1RomFound?"ROM BOOTLOADER DETECTED":nexus::usb::fm1Detected()?"DEVICE DETECTED":"NOT CONNECTED",20,82,2,nexus::usb::fm1Detected()?GREEN:AMBER);
 label(nexus::usb::state()==nexus::usb::State::Fm1RomFound?"FM1 ROM BOOTLOADER":nexus::usb::fm1Connected()?"USB-MIDI NAME MATCH":"CONNECT FM1 TO CONTINUE",20,105,1,WHITE);
 panel(10,130,105,58);ui.drawRoundRect(10,130,105,58,8,ACCENT);label("FIRMWARE HUB",18,141,1,MUTED);label("OPEN LIBRARY",18,164,1,GREEN);
 panel(125,130,105,58);ui.drawRoundRect(125,130,105,58,8,ACCENT);label("SD CARD",135,141,1,MUTED);label(sdTried?(sdReady?"READY":"CHECK"):"NOT CHECKED",135,164,1,sdReady?GREEN:AMBER);
 panel(10,198,220,67);ui.drawRoundRect(10,198,220,67,8,ACCENT);label("SYSTEM STATUS",20,208,1,MUTED);
 label(String("Wi-Fi: ")+(wifiService.connected()?"CONNECTED":"OFFLINE"),20,228,1,wifiService.connected()?GREEN:AMBER);
 label(String("Touch: ")+(touchBusSeen?"READY":"CHECK")+"   XY PAD",20,246,1,touchBusSeen?GREEN:AMBER);
}
void drawDock(){
 // Take one state snapshot for the entire screen. USB callbacks run
 // asynchronously; querying state repeatedly during drawing can mix
 // pre- and post-enumeration values and show contradictory messages.
 const auto state=nexus::usb::state();
 const bool rom=state==nexus::usb::State::Fm1RomFound;
 const bool fm1Match=state==nexus::usb::State::Fm1Found;
 const bool hostActive=state==nexus::usb::State::HostReady ||
                       state==nexus::usb::State::DeviceFound ||
                       state==nexus::usb::State::MidiFound ||
                       state==nexus::usb::State::Fm1Found ||
                       state==nexus::usb::State::Fm1RomFound;
 panel(10,54,220,42);label("SWAP FIRMWARE",20,68,2,ACCENT);
 panel(10,104,220,55,PANEL2);
 label("DEVICE CONNECTION",18,115,1,MUTED,PANEL2);
 const char* connection=rom?"FM1 ROM DEVICE":fm1Match?"USB-MIDI MATCH":
   state==nexus::usb::State::MidiFound?"USB MIDI DEVICE":
   hostActive?"NO FM1 MATCH YET":
   state==nexus::usb::State::Starting?"STARTING USB HOST":
   state==nexus::usb::State::Error?"USB HOST ERROR":"USB HOST WAITING";
 label(connection,18,135,strlen(connection)>17?1:2,(rom||fm1Match)?GREEN:AMBER,PANEL2);
 panel(10,168,220,68);
 label("RESIDENT HOST",18,179,1,MUTED,PANEL2);
 if(rom){
  label("FM1 ROM MODE DETECTED",18,198,1,GREEN);
  label("NO FIRMWARE ACCESS ENABLED",18,216,1,AMBER);
 }else if(fm1Match){
  label(nexus::dock::statusText(),18,198,1,nexus::dock::helloValid()?GREEN:AMBER);
  if(nexus::dock::helloValid())
   label("ABI "+String(nexus::dock::abiVersion())+"  MODULES "+String(nexus::dock::moduleCount()),18,216,1,WHITE);
  else
   label("PRODUCT NAME MATCH ONLY",18,216,1,AMBER);
 }else if(state==nexus::usb::State::MidiFound){
  label("USB-MIDI ENUMERATED",18,198,1,GREEN);
  label("FM1 IDENTITY NOT CONFIRMED",18,216,1,AMBER);
 }else{
  label(hostActive?"USB HOST ACTIVE":"USB HOST NOT READY",18,198,1,hostActive?GREEN:AMBER);
  label("WAITING FOR FM1 IDENTIFICATION",18,216,1,MUTED);
 }
 // Two independent libraries: resident synth modules and full firmware packages.
 panel(10,242,106,24,ACCENT);
 label("NEXUS OS",29,249,1,TFT_BLACK,ACCENT);
 panel(122,242,108,24,PANEL2);
 label("FIRMWARE FILES",128,249,1,WHITE,PANEL2);
}

void drawNexusOS(){
 panel(10,50,220,34,PANEL2);
 label("< BACK",18,61,1,MUTED,PANEL2);
 panel(75,53,63,28,ACCENT);label("+ DUO",89,63,1,TFT_BLACK,ACCENT);
 panel(143,53,84,28,ACCENT);
 label("SD MODULES",151,63,1,TFT_BLACK,ACCENT);
 panel(10,90,220,32);
 label(nexus::dock::statusText(),18,101,1,nexus::dock::helloValid()?GREEN:AMBER);
 if(!nexus::dock::helloValid()){
  panel(10,130,220,105,PANEL2);
  label("CONNECT A COMPATIBLE FM1",20,151,1,WHITE,PANEL2);
  label("WITH NEXUS OS HOST RUNNING",20,173,1,MUTED,PANEL2);
  label("NO FLASH OR INSTALL ACTIONS",20,199,1,AMBER,PANEL2);
 }else if(!nexus::dock::listComplete()){
  panel(10,130,220,105,PANEL2);
  label("READING MODULE LIBRARY...",20,151,1,WHITE,PANEL2);
  label("WAITING FOR LIST TERMINATOR",20,173,1,MUTED,PANEL2);
 }else{
  const uint8_t count=nexus::dock::listedModuleCount();
  if(nexusModulePage*5u>=count)nexusModulePage=count?static_cast<uint8_t>((count-1)/5u):0;
  const uint8_t first=static_cast<uint8_t>(nexusModulePage*5u);
  for(uint8_t row=0;row<5;row++){
   const uint8_t pos=static_cast<uint8_t>(first+row);
   panel(10,130+row*22,220,20,PANEL2);
   nexus::dock::Module mod{};
   if(pos<count&&nexus::dock::moduleAt(pos,mod)){
    const bool active=mod.index==nexus::dock::activeModuleIndex();
    const String prefix=active?"> ":"  ";
    label(prefix+String(mod.name),17,135+row*22,1,active?GREEN:(mod.state==0?WHITE:MUTED),PANEL2);
    if(active&&!strcmp(mod.name,"NEXUS DUO")&&mod.version==1){
     label("MINI",119,135+row*22,1,ACCENT,PANEL2);
     label("STRINGS",174,135+row*22,1,ACCENT,PANEL2);
    }else label(mod.state==0?"READY":"CHECK",181,135+row*22,1,mod.state==0?GREEN:AMBER,PANEL2);
   }else{
    label("--",18,135+row*22,1,MUTED,PANEL2);
   }
  }
  const char*result=nexus::dock::switchResult();
  if(result[0]) label(result,18,240,1,strcmp(result,"SWAP CONFIRMED")==0?GREEN:AMBER);
  else label("SYNTHS "+String(count)+" / HOST "+String(nexus::dock::moduleCount()),18,240,1,MUTED);
 }
 panel(10,250,68,18,PANEL2);label("PREV",27,254,1,WHITE,PANEL2);
 panel(84,250,72,18,ACCENT);label("REFRESH",96,254,1,TFT_BLACK,ACCENT);
 panel(162,250,68,18,PANEL2);label("NEXT",180,254,1,WHITE,PANEL2);
}
uint32_t dockReadU32(const uint8_t* p){
 return static_cast<uint32_t>(p[0])|(static_cast<uint32_t>(p[1])<<8)|
        (static_cast<uint32_t>(p[2])<<16)|(static_cast<uint32_t>(p[3])<<24);
}
void releaseTrialFile(){if(trialFileBytes){free(trialFileBytes);trialFileBytes=nullptr;}trialFileSize=0;}
// Load a verified genuine .dock file from SD. The session repeats all critical
// header checks before it can send BEGIN, and the FM1 host checks CRC again.
bool loadTrialModule(bool download){
 releaseTrialFile();
 trialFileChecked=false;
 if(firmwareHub.busy()||sdBatchValidationRunning||nexus::dock::trialActive()){
  trialFileMessage="WAIT: SD CARD BUSY";return false;
 }
 trialFileName=useDuo?"NEXUS DUO":nexus::modules::kFminiName;
 if(useDuo){
  trialFileSize=sizeof(nexusDuo);
  trialFileChecked=true;
  trialFileMessage="BUNDLED V1 / FMINI + ENSEMBLE";
  return true;
 }
 if(!sdReady)checkSD();
 if(!sdReady){trialFileMessage="SD CARD NOT READY";return false;}
 if(download&&!dockModuleService.available()){
  if(!dockModuleService.downloadFmini())trialFileMessage=dockModuleService.status();
  else trialFileMessage="DOWNLOADING REAL FMINI MODULE";
  return false;
 }
 if(!dockModuleService.available()){
  trialFileMessage=dockModuleService.status();return false;
 }
 File file=SD_MMC.open(nexus::modules::kFminiPath,FILE_READ);
 const uint32_t size=file?static_cast<uint32_t>(file.size()):0;
 if(!file||size<80||size>512u*1024u){if(file)file.close();trialFileMessage="MODULE FILE INVALID";return false;}
 uint8_t* bytes=static_cast<uint8_t*>(heap_caps_malloc(size,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
 if(!bytes)bytes=static_cast<uint8_t*>(heap_caps_malloc(size,MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
 if(!bytes){file.close();trialFileMessage="NOT ENOUGH MEMORY";return false;}
 const size_t got=file.read(bytes,size);file.close();
 if(got!=size||dockReadU32(bytes)!=0x52425248u||dockReadU32(bytes+4)!=2u||dockReadU32(bytes+8)!=0u){
  free(bytes);trialFileMessage="DOCK HEADER REJECTED";return false;
 }
 trialFileBytes=bytes;trialFileSize=size;
 char name[25]{};memcpy(name,bytes+12,24);trialFileName=String(name);
 trialFileChecked=true;trialFileMessage="SD DOCK MODULE VERIFIED";
 Serial.printf("[NEXUS][SD MODULE] %s %u bytes ready\n",trialFileName.c_str(),trialFileSize);
 return trialFileChecked;
}
void drawSdModules(){
 using nexus::dock::TrialResult;
 const auto result=nexus::dock::trialResult();
 const bool active=nexus::dock::trialActive();
 const bool downloading=dockModuleService.busy();
 const bool canStart=trialFileChecked&&nexus::dock::trialAllowed()&&!downloading;
 panel(10,50,220,33,PANEL2);
 label("< BACK",18,61,1,MUTED,PANEL2);label(useDuo?"DUO SETUP":"SD MODULES",118,61,1,ACCENT,PANEL2);
 panel(10,89,220,52,PANEL2);
 label(trialFileName,18,97,2,ACCENT,PANEL2);
 label("ABI 2  /  "+String(trialFileSize?trialFileSize/1024:61)+" KB",18,118,1,WHITE,PANEL2);
 label(trialFileMessage,18,130,1,trialFileChecked?GREEN:MUTED,PANEL2);
 panel(10,147,220,30,active?PANEL2:ACCENT);
 const char* prepare=useDuo?"INCLUDED IN OTA":downloading?"DOWNLOADING...":(trialFileChecked?"RECHECK SD":"DOWNLOAD FMINI MODULE");
 label(prepare,22,158,1,(active||downloading)?MUTED:TFT_BLACK,(active||downloading)?PANEL2:ACCENT);
 panel(10,183,220,43,PANEL2);
 const char* status=result==TrialResult::Idle?
   (nexus::dock::trialAllowed()?"FM1 READY FOR RAM TEST":"FM1 PREFLIGHT NOT READY"):
   nexus::dock::trialStatus();
 label(status,17,189,1,(result==TrialResult::RamPassed||result==TrialResult::Installed)?GREEN:WHITE,PANEL2);
 if(active){
  const uint32_t total=nexus::dock::trialSize();
  const unsigned progress=total?(nexus::dock::trialBytes()*100u)/total:0;
  ui.fillRect(18,206,204,5,BG);ui.fillRect(18,206,204u*progress/100u,5,ACCENT);
  label(String(progress)+"%  KEEP BOTH DEVICES ON",18,215,1,MUTED,PANEL2);
 }else{
  label("FREE "+String(nexus::dock::flashFreeBytes()/1024)+" KB / BLOCK "+String(nexus::dock::flashLargestFreeBlock()/1024)+" KB",17,206,1,MUTED,PANEL2);
 }
 const bool ramPassed=result==TrialResult::RamPassed;
 const bool installed=result==TrialResult::Installed;
 const bool armed=trialInstallArmed&&millis()-trialArmedAt<10000u;
 const char* action=active?"PLEASE WAIT":installed?"RETURN TO SYNTHS":
   ramPassed?(armed?"CONFIRM INSTALL":"INSTALL MODULE"):"RAM TRANSFER TEST";
 const bool enabled=!active&&(canStart||installed);
 panel(10,231,220,34,enabled?(armed?AMBER:ACCENT):PANEL2);
 label(action,22,240,1,enabled?TFT_BLACK:MUTED,enabled?(armed?AMBER:ACCENT):PANEL2);
 if(armed)label("WRITES MODULE TO FM1 FLASH",22,253,1,TFT_BLACK,AMBER);
 else if(!ramPassed&&!active&&!installed)label("NO MODULE FLASH WRITE",22,253,1,enabled?TFT_BLACK:MUTED,enabled?ACCENT:PANEL2);
}
void drawTests(){
 panel(10,54,220,42);label("HARDWARE CHECKS",20,68,2,WHITE);
 rowStatus(105,"LCD / BACKLIGHT",true,"Screen is drawing this page");
 rowStatus(147,"FT6336 TOUCH",touchBusSeen,"TAP FOR LIVE RAW / MAPPED DATA");
 rowStatus(189,"MICRO SD",sdTried&&sdReady,sdTried?sdMessage:"Use SD Card in Settings");
 rowStatus(231,"FM1 USB / RESIDENT",nexus::usb::fm1Detected(),String(nexus::usb::statusText()));
}
void drawTouchDiagnostics(){
 panel(10,50,220,38);label("< BACK",16,62,1,MUTED);label("LIVE TOUCH DATA",104,62,1,ACCENT);
 panel(10,98,220,46,PANEL2);
 label(String("MODE: ")+(landscapeMode?"LANDSCAPE":"PORTRAIT"),18,109,1,WHITE,PANEL2);
 label(String("CALIBRATION: ")+(touchCalValid?(touchCalForLandscape?"LANDSCAPE":"PORTRAIT"):"NOT SAVED"),18,127,1,touchCalValid?GREEN:AMBER,PANEL2);
 panel(10,154,220,48,PANEL2);
 label("RAW FT6336 COORDINATES",18,164,1,MUTED,PANEL2);
 label("X "+String(lastRawTouchX)+"    Y "+String(lastRawTouchY),18,183,2,WHITE,PANEL2);
 panel(10,210,220,48,PANEL2);
 label("MAPPED UI COORDINATES",18,220,1,MUTED,PANEL2);
 label("X "+String(lastMappedTouchX)+"    Y "+String(lastMappedTouchY),18,239,2,ACCENT,PANEL2);
 label(String("CONTACT: ")+(lastTouchContact?"YES":"NO")+"   READS "+String(touchReads),18,272,1,lastTouchContact?GREEN:AMBER,BG);
}
void drawSD(){
 panel(10,54,220,48);label("MICRO SD DIAGNOSTIC",18,69,2,WHITE);
 panel(10,112,220,54);label("CARD STATUS",20,123,1,MUTED);label(sdTried?sdMessage:"Not tested",20,143,2,sdReady?GREEN:AMBER);
 panel(10,176,220,60);label("CAPACITY",20,187,1,MUTED);
 if(sdReady){label(String((double)sdTotal/1048576.0,1)+" MB total",20,205,1,WHITE);label(String((double)sdUsed/1048576.0,1)+" MB used",125,205,1,WHITE);}
 else label("No capacity data",20,211,1,MUTED);
 panel(10,244,220,26, PANEL2);label("Tap here to retry mount",45,252,1,ACCENT,PANEL2);
}
void drawSwapSelect(){
 panel(10,50,220,36);label("FIRMWARE LIBRARIES",16,61,2,ACCENT);
 panel(10,96,220,48,PANEL2);label("M-VAVE FM1",22,108,2,WHITE,PANEL2);label(String(swapFm1Files.size())+" PACKAGES",22,128,1,GREEN,PANEL2);
 panel(10,151,220,48,PANEL2);label("M-VAVE SMK-37",22,163,2,WHITE,PANEL2);label(String(swapSmk37Files.size())+" PACKAGES",22,183,1,GREEN,PANEL2);
 panel(10,206,220,48,PANEL2);label("OTHER / UNKNOWN",22,218,2,WHITE,PANEL2);label(String(swapOtherFiles.size())+" PACKAGES - REVIEW ID",22,238,1,AMBER,PANEL2);
 label("Select a device family to browse",19,263,1,MUTED,BG);
}
void drawSwap(){
 panel(10,50,220,36);label(String(swapFamilyName(swapFamily))+" SWAP LIBRARY",12,61,2,ACCENT);
 String status=!sdReady?sdMessage:(sdFirmwareFolderFound?"SD CARD PACKAGE STORE":"SD CARD INDEX UNAVAILABLE");
 label(status,16,96,1,sdFirmwareFolderFound?GREEN:AMBER,BG);
 String batchLine=sdBatchValidationRunning?("CHECK "+String(sdBatchValidationIndex)+"/"+String(swapFirmwareFiles.size())+"  OK "+String(sdBatchValidCount)+" BAD "+String(sdBatchRejectedCount)):(sdBatchValidationIndex?("RESULT  OK "+String(sdBatchValidCount)+"  BAD "+String(sdBatchRejectedCount)):"PACKAGES  "+String(swapFirmwareFiles.size())+"  •  VALIDATE ALL");
 label(batchLine,16,114,1,sdBatchRejectedCount?AMBER:MUTED,BG);
 for(uint8_t row=0;row<5;row++){
  const uint16_t index=hubScrollIndex+row;const int y=132+row*22;
  panel(10,y,220,20,PANEL2);
  if(index<swapFirmwareFiles.size()){
   String title=swapFirmwareFiles[index].substring(swapFirmwareFiles[index].lastIndexOf('/')+1);
   // Give the genuine M-VAVE stock v0.15 package a clear library label.
   // Keep its original SD path for selection and installation.
   if(title.equalsIgnoreCase("FM-1_015.fwsc"))title="M-VAVE FM1 STOCK v0.15";
   if(title.length()>23)title=title.substring(0,23);
   label(title,16,y+6,1,WHITE,PANEL2);
   String product;uint32_t size=0;
   const bool headerOk=readSdPackageHeader(swapFirmwareFiles[index],product,size);
   const SwapFamily detected=headerOk?classifyPackageProduct(product):SwapFamily::Other;
   const String idLabel=!headerOk?"CHECK":detected==SwapFamily::Fm1?"FM1":detected==SwapFamily::Smk37?"SMK37":"OTHER";
   label(idLabel,174,y+6,1,headerOk?GREEN:AMBER,PANEL2);
  }else label(sdFirmwareFolderFound?"No more packages":"Insert SD card",16,y+6,1,MUTED,PANEL2);
 }
 panel(10,246,68,24,PANEL2);label("PREV",29,253,1,hubScrollIndex?ACCENT:MUTED,PANEL2);
 panel(82,246,68,24,PANEL2);label("NEXT",101,253,1,hubScrollIndex+5<swapFirmwareFiles.size()?ACCENT:MUTED,PANEL2);
 panel(154,246,76,24,sdBatchValidationRunning?PANEL:PANEL2);label(sdBatchValidationRunning?"CHECK...":"VALIDATE",160,253,1,sdBatchValidationRunning?MUTED:ACCENT,sdBatchValidationRunning?PANEL:PANEL2);
}
void drawHub(){
 panel(10,50,220,36);label("FIRMWARE HUB",18,61,2,ACCENT);
 panel(10,91,105,28,hubShowSd?ACCENT:PANEL2);label("SD CARD",34,100,1,hubShowSd?TFT_BLACK:WHITE,hubShowSd?ACCENT:PANEL2);
 panel(125,91,105,28,!hubShowSd?ACCENT:PANEL2);label("ONLINE HUB",148,100,1,!hubShowSd?TFT_BLACK:WHITE,!hubShowSd?ACCENT:PANEL2);
 uint16_t count=hubShowSd?static_cast<uint16_t>(sdFirmwareFiles.size()):firmwareHub.entryCount();
 String status=hubShowSd?(sdFirmwareFolderFound?"SD CARD INDEX READY":"SD CARD NOT AVAILABLE"):firmwareHub.status();
 const uint16_t statusColor=hubShowSd?(sdFirmwareFolderFound?GREEN:AMBER):(firmwareHub.state()==nexus::hub::HubState::Ready?GREEN:AMBER);
 // Show the complete failure reason over two lines instead of hiding it behind
 // the old 34-character truncation while the catalogue parser diagnoses errors.
 String statusLine1=status.substring(0,31);
 String statusLine2=status.length()>31?status.substring(31,62):"";
 label(statusLine1,16,124,1,statusColor,BG);
 if(!statusLine2.isEmpty())label(statusLine2,16,135,1,statusColor,BG);
 label(String(hubShowSd?"SD FIRMWARES  ":"ONLINE FIRMWARES  ")+String(count),16,148,1,MUTED,BG);
 for(uint8_t row=0;row<3;row++){
  const uint16_t index=hubScrollIndex+row;const int y=158+row*22;panel(10,y,220,20,PANEL2);
  if(index<count){
   String title;
   if(hubShowSd)title=sdFirmwareFiles[index];
   else{nexus::hub::FirmwareEntry entry;if(firmwareHub.entryAt(index,entry)){title=entry.name;if(!entry.version.isEmpty())title+=" "+entry.version;}}
   if(title.length()>33)title=title.substring(0,33);
   label(title,16,y+6,1,WHITE,PANEL2);
  }else{
   String empty=hubShowSd?(sdFirmwareFolderFound?"No .fwsc packages found":"Insert SD card"):(count?"":"No online catalogue loaded");
   if(empty.length()>32)empty=empty.substring(0,32);
   label(empty,16,y+6,1,MUTED,PANEL2);
  }
 }
 panel(10,229,105,20,PANEL);label("PREV",47,235,1,hubScrollIndex?ACCENT:MUTED,PANEL);
 panel(125,229,105,20,PANEL);label("NEXT",162,235,1,hubScrollIndex+3<count?ACCENT:MUTED,PANEL);
 panel(10,254,105,20,PANEL2);label(hubShowSd?"RESCAN SD":"REFRESH",29,260,1,ACCENT,PANEL2);
 panel(125,254,105,20,PANEL2);label(hubShowSd?"ONLINE HUB":"SD CARD",148,260,1,WHITE,PANEL2);
}
String fm1InstallStatusLine(){
 const auto stage=nexus::fm1install::stage();
 if(stage!=nexus::fm1install::Stage::Idle)return String(nexus::fm1install::status());
 return "READY - TAP INSTALL";
}
void drawHubDetail(){
 panel(10,50,220,38);
 String title=selectedSdFirmwarePath.length()?selectedSdFirmwarePath.substring(selectedSdFirmwarePath.lastIndexOf('/')+1):selectedHubEntry.name;
 if(title.length()>25)title=title.substring(0,25);
 if(title.length()>17)title=title.substring(0,17);
 label(title,16,62,1,ACCENT);
 const auto installStage=nexus::fm1install::stage();
 const bool installBusy=nexus::fm1install::busy();
 String installAction=installBusy?(String(nexus::fm1install::progress())+"%"):
   installStage==nexus::fm1install::Stage::Complete?"DONE":
   installStage==nexus::fm1install::Stage::Error?"RETRY":"INSTALL";
 const uint16_t installPanel=installStage==nexus::fm1install::Stage::Complete?GREEN:
   installBusy?AMBER:PANEL2;
 panel(174,55,56,25,installPanel);
 label(installAction,178,64,1,installPanel==PANEL2?AMBER:TFT_BLACK,installPanel);
 int y=96;
 auto info=[&](const String& key,const String& value){
  if(value.isEmpty()||y>214)return;
  panel(10,y,220,21,PANEL2);
  String line=key+": "+value;
  if(line.length()>34)line=line.substring(0,34);
  label(line,16,y+6,1,WHITE,PANEL2);
  y+=23;
 };
 if(selectedSdFirmwarePath.length()){
  info("SOURCE","SD CARD");
  info("FILE SIZE",String(selectedSdFirmwareSize)+" bytes");
  info("DEVICE ID",selectedSdFirmwareProduct);
  info("IDENTITY",selectedSdFirmwareValid?"HEADER PARSED":"NOT RECOGNISED");
  info("INTEGRITY",selectedSdValidationAttempted?String(selectedSdValidation.reason):"NOT CHECKED");
  info("COMPATIBILITY",selectedSdValidationAttempted ?
    (selectedSdValidation.integrityValid && selectedSdFirmwareProduct.startsWith("FM-1") ? "FM1 COMPATIBLE" : "REVIEW REQUIRED") :
    "NOT CHECKED");
 }else{
  info("AUTHOR",selectedHubEntry.author);
  info("VERSION",selectedHubEntry.version);
  info("RELEASE",selectedHubEntry.date);
  info("DEVICE",selectedHubEntry.product);
  info("SIZE",String(selectedHubEntry.size)+" bytes");
  info("SHA256",selectedHubEntry.sha256.substring(0,16)+"...");
 }
 if(!selectedSdFirmwarePath.length()){
  String status=firmwareHub.status();
  if(status.length()>35)status=status.substring(0,35);
  label(status,16,218,1,firmwareHub.state()==nexus::hub::HubState::Failed?AMBER:MUTED,BG);
 }
 if(selectedSdFirmwarePath.length()){
  const auto liveStage=nexus::fm1install::stage();
  const bool active=nexus::fm1install::busy();
  const bool complete=liveStage==nexus::fm1install::Stage::Complete;
  const uint16_t statePanel=complete?0x1A64:(active?AMBER:PANEL);
  String installStatus=fm1InstallStatusLine();if(installStatus.length()>34)installStatus=installStatus.substring(0,34);
  panel(10,224,220,20,statePanel);
  label(installStatus,16,230,1,active?TFT_BLACK:(complete?GREEN:(liveStage==nexus::fm1install::Stage::Error?AMBER:ACCENT)),statePanel);
 }else{
  panel(10,224,220,20,PANEL);
  label("SAVE TO SD BEFORE INSTALL",18,230,1,AMBER,PANEL);
 }
 panel(10,250,68,22,PANEL2);label("BACK",29,257,1,ACCENT,PANEL2);
 if(selectedSdFirmwarePath.length()){
  panel(86,250,144,22,sdDeleteArmed?AMBER:PANEL2);
  label(sdDeleteArmed?"TAP TO CONFIRM":"DELETE FROM SD",sdDeleteArmed?99:101,257,1,sdDeleteArmed?TFT_BLACK:WHITE,sdDeleteArmed?AMBER:PANEL2);
 }else{
  panel(86,250,144,22,PANEL2);label("SAVE TO SD",111,257,1,WHITE,PANEL2);
 }
}
void drawMusic(){
 panel(10,50,220,38);label("MUSIC CONTROL",18,62,2,ACCENT);
 panel(10,94,220,40,PANEL2);label("XY CONTROL",20,102,2,WHITE,PANEL2);label("LIVE TOUCH / X-Y PAD",20,120,1,GREEN,PANEL2);
 panel(10,139,220,40,PANEL2);label("MIDI CONTROL",20,147,2,WHITE,PANEL2);label("USB / BLUETOOTH / ROUTING",20,165,1,ACCENT,PANEL2);
 panel(10,184,220,40);label("SEQUENCER",20,192,2,MUTED);label("STEP SEQUENCER  •  COMING NEXT",20,210,1,MUTED);
 panel(10,229,220,40);label("CHORD PLAYER",20,237,2,MUTED);label("CHORDS / PROGRESSION  •  NEXT",20,255,1,MUTED);
}
void drawMidiSettings(){
 panel(10,50,220,38);label("< BACK",16,62,1,MUTED);label("MIDI CONTROL",104,62,2,ACCENT);
 panel(10,96,220,49,PANEL2);
 label("USB MIDI HOST",18,105,1,MUTED,PANEL2);
 String usb=nexus::usb::state()==nexus::usb::State::Fm1Found?"FM1 USB MIDI":
   nexus::usb::midiConnected()?"USB MIDI DEVICE":
   nexus::usb::state()==nexus::usb::State::HostReady?"HOST READY - NO DEVICE":
   nexus::usb::statusText();
 label(usb,18,124,1,nexus::usb::midiConnected()?GREEN:AMBER,PANEL2);
 String device=nexus::usb::deviceName();if(device.length()>30)device=device.substring(0,30);
 label(device.length()?device:"Connect a USB MIDI device",18,137,1,MUTED,PANEL2);
 panel(10,151,220,43,PANEL2);
 label("USB MIDI INPUT MONITOR",18,158,1,WHITE,PANEL2);
 char last[16];nexus::usb::midiLastMessage(last,sizeof(last));
 label("RX "+String(nexus::usb::midiRxEventCount())+"  LAST "+String(last),18,176,1,nexus::usb::midiRxEventCount()?GREEN:MUTED,PANEL2);
 panel(10,200,220,43);
 label("BLUETOOTH MIDI",18,207,1,WHITE);
 label("NOT ENABLED ON THIS BUILD",18,225,1,AMBER);
 panel(10,249,220,23,PANEL2);
 label("ROUTING / XY MIDI: NEXT STAGE",18,256,1,MUTED,PANEL2);
}
void drawXYGrid(){
 int x=20,y=116,w=200,h=145;
 ui.fillRoundRect(x,y,w,h,8,TFT_BLACK);
 for(int i=1;i<4;i++){ui.drawFastVLine(x+i*w/4,y+8,h-16,0x39E7);ui.drawFastHLine(x+8,y+i*h/4,w-16,0x39E7);}
 ui.drawRoundRect(x,y,w,h,8,ACCENT);
}
void drawXYMarker(){
 ui.fillCircle(px,py,8,ACCENT);ui.drawCircle(px,py,11,WHITE);
}
void restoreXYMarker(int x,int y){
 // Restore only the old marker footprint, clipped to the pad interior.
 // This avoids painting square dark patches over the rounded border/background.
 const int left=max(21,x-12), right=min(219,x+12);
 const int top=max(117,y-12), bottom=min(260,y+12);
 if(left>right||top>bottom)return;
 ui.fillRect(left,top,right-left+1,bottom-top+1,TFT_BLACK);
 const int gx[]={70,120,170}; const int gy[]={152,188,224};
 for(int v:gx) if(v>=left&&v<=right)
  ui.drawFastVLine(v,top,bottom-top+1,0x39E7);
 for(int h:gy) if(h>=top&&h<=bottom)
  ui.drawFastHLine(left,h,right-left+1,0x39E7);
 // The cleared marker footprint can overlap the pad's lower/right outline.
 // Repaint the complete rounded border so it never appears to disappear.
 ui.drawRoundRect(20,116,200,145,8,ACCENT);
 drawXYMarker();
}
void drawXY(){
 panel(10,54,220,48);label("XY TOUCH TEST",20,69,2,WHITE);
 drawXYGrid();drawXYMarker();
 label("X "+String(px)+"   Y "+String(py),18,266,1,MUTED,BG);
}
String wifiStateText(){
 switch(wifiService.state()){
  case nexus::hub::WifiState::Connected:return "CONNECTED "+wifiService.ipAddress();
  case nexus::hub::WifiState::Connecting:return "CONNECTING...";
  case nexus::hub::WifiState::Failed:return wifiService.failureReason();
  default:return "NOT CONNECTED";
 }
}
void drawWifiKey(const String& key,int x,int y,int w){
 ui.fillRoundRect(x,y,w,23,3,PANEL2);
 ui.drawRoundRect(x,y,w,23,3,0x39E7);
 ui.setTextSize(1);ui.setTextColor(WHITE,PANEL2);
 ui.setCursor(x+(w-ui.textWidth(key))/2,y+8);ui.print(key);
}
void drawSettings(){
 panel(10,50,220,38); label("SETTINGS",18,62,2,ACCENT);
 label("SWIPE TO SCROLL",142,76,1,MUTED,BG);
 const char* names[]={"Wi-Fi & Network","Display & Orientation","Brightness & Theme","Touch Calibration","Firmware Hub","Startup & Navigation","NEXUS-1 Update","FM1 OS Update","USB & Computer","System Diagnostics","SD Card & Storage","FM1 Backup & Recovery"};
 const char* detail[]={
  wifiService.connected()?"CONNECTED":"NETWORK SETUP",
  "PORTRAIT / LANDSCAPE","DISPLAY APPEARANCE","TOUCHSCREEN SETUP",
  "AUTO REFRESH / CACHE","DEFAULT START PAGE","ESP32-S3 / WI-FI","NEXUS OS / USB-MIDI","USB DISK / SERIAL","TOUCH / SD / USB TESTS","CARD STATUS / FILES",
  "BACKUP / RESTORE / UNBRICK"
 };
 for(uint8_t row=0;row<5;row++){
  const uint8_t index=settingsScrollIndex+row;
  const int y=91+row*35;
  if(index>=12)break;
  panel(10,y,220,31,PANEL2);
  label(names[index],17,y+5,1,WHITE,PANEL2);
  String sub=detail[index];if(sub.length()>25)sub=sub.substring(0,25);
  label(sub,17,y+18,1,index==11?AMBER:(wifiService.connected()?GREEN:AMBER),PANEL2);
  label(">",214,y+11,1,ACCENT,PANEL2);
 }
 label(String(settingsScrollIndex+1)+"/8",185,270,1,MUTED,BG);
}
void drawRecovery(){
 panel(10,50,220,38);label("< BACK",16,62,1,MUTED);label("FM1 BACKUP & RECOVERY",77,62,1,ACCENT);
 panel(10,98,220,44,PANEL2);
 label("DEVICE / BOOTLOADER",18,108,1,MUTED,PANEL2);
 String state=nexus::usb::state()==nexus::usb::State::Fm1RomFound?"ROM BOOTLOADER SEEN":
   nexus::usb::fm1Detected()?"FM1 USB DEVICE SEEN":"NO FM1 DEVICE";
 label(state,18,126,1,nexus::usb::fm1Detected()?GREEN:AMBER,PANEL2);
 panel(10,151,220,42);
 label("BACK UP FM1",18,160,1,MUTED);
 label("NOT AVAILABLE YET",18,176,1,AMBER);
 panel(10,198,220,42);
 label("RESTORE BACKUP",18,207,1,MUTED);
 label("NOT AVAILABLE YET",18,223,1,AMBER);
 panel(10,245,220,25);
 label("UNBRICK FM1  •  NOT AVAILABLE YET",18,253,1,AMBER);
 label("Recovery writer and verification are still under development.",12,273,1,MUTED,BG);
}
bool fm1OtherJob(){
 return firmwareHub.busy() || dockModuleService.busy() ||
        sdBatchValidationRunning || nexus::dock::trialActive();
}
void fm1Progress(unsigned amount){
 ui.fillRect(18,173,204,5,BG);
 if(amount)ui.fillRect(18,173,204*amount/100,5,ACCENT);
}
void drawFm1Update(){
 using namespace nexus::fm1os;
 const Step phase=step();
 const bool locked=busy();
 const bool warning=phase==Step::Armed||phase==Step::Unconfirmed;
 const bool finalOK=phase==Step::Verified||phase==Step::Current;
 const bool busyElsewhere=fm1OtherJob();
 panel(10,48,220,32,PANEL2);
 label(locked?"FM1":"< BACK",18,60,1,MUTED,PANEL2);
 label("FM1 OS UPDATE",132,60,1,ACCENT,PANEL2);
 panel(10,86,220,48);
 label(String("CURRENT   ")+(installed()[0]?installed():"CHECK REQUIRED"),18,94,1,WHITE);
 label(String("RELEASE   ")+(target()[0]?target():"--"),18,107,1,ACCENT);
 if(synthCount())label(String(synthCount())+" SYNTHS  /  ABI 2",18,120,1,MUTED);
 else label("NEXUS OS  /  FM1 ONLY",18,120,1,MUTED);
 panel(10,140,220,45,PANEL2);
 const uint16_t color=phase==Step::Error||warning||busyElsewhere?AMBER:
  (finalOK||phase==Step::Ready||phase==Step::Available)?GREEN:WHITE;
 label(busyElsewhere?"WAIT FOR OTHER TASK":status(),18,149,1,color,PANEL2);
 if(locked){
  label(phase>=Step::Recheck?"KEEP POWER AND USB CONNECTED":"PLEASE WAIT",18,162,1,MUTED,PANEL2);
  fm1Progress(progress());
 }else if(phase==Step::Ready||phase==Step::Armed){
  label(resuming()?"USE SAME FM1 AND USB PORT":"FM1 FLASH WRITE / DATA LOSS RISK",18,165,1,AMBER,PANEL2);
 }else if(phase==Step::Unconfirmed){
  label("KEEP POWER ON / CHECK FM1",18,165,1,AMBER,PANEL2);
 }else if(phase==Step::Verified){
  label("CHECK PLAYBACK ON FM1",18,165,1,GREEN,PANEL2);
 }else{
  label("CHECK AND DOWNLOAD ARE READ ONLY",18,165,1,MUTED,PANEL2);
 }
 if(phase==Step::Ready||phase==Step::Armed){
  label("BACKUP IS NOT CHECKED BY NEXUS",15,192,1,AMBER,BG);
  panel(10,205,220,26,phase==Step::Ready?ACCENT:PANEL2);
  label(phase==Step::Ready?"I HAVE A FULL FM1 BACKUP":"BACKUP ACKNOWLEDGED",22,214,1,
        phase==Step::Ready?TFT_BLACK:GREEN,phase==Step::Ready?ACCENT:PANEL2);
  panel(10,236,220,30,phase==Step::Armed?AMBER:PANEL2);
  label(resuming()?"CONFIRM FM1 RESUME":"CONFIRM FM1 UPDATE",22,247,1,
        phase==Step::Armed?TFT_BLACK:MUTED,phase==Step::Armed?AMBER:PANEL2);
 }else if(locked){
  label(phase>=Step::Recheck?"UPDATING FM1 - DO NOT UNPLUG":"NO FM1 WRITE DURING CHECK",18,210,1,WHITE,BG);
 }else{
  const char* action=phase==Step::Available?"DOWNLOAD AND VERIFY":
                     phase==Step::Verified?"RETURN TO SYNTHS":"CHECK FOR UPDATE";
  label(phase==Step::Available?"WI-FI TO NEXUS-1 MEMORY":
        phase==Step::Unconfirmed?"CHECK BEFORE ANY RETRY":
        phase==Step::Verified?"FM1 RESTART CONFIRMED":"CONNECT FM1 USB AND WI-FI",16,199,1,MUTED,BG);
  panel(10,221,220,42,busyElsewhere?PANEL2:ACCENT);
  label(action,25,238,1,busyElsewhere?MUTED:TFT_BLACK,busyElsewhere?PANEL2:ACCENT);
 }
}
void drawUpdate(){
  panel(10,50,220,38);label("< BACK",16,62,1,MUTED);label("FIRMWARE UPDATE",88,62,1,ACCENT);
  panel(10,96,220,48);
  label("CURRENT BUILD  "+String(otaUpdater.currentBuild()),18,106,1,WHITE);
  String st=otaUpdater.status();if(st.length()>34)st=st.substring(0,34);
  label("STATUS: "+st,18,124,1,otaUpdater.state()==nexus::ota::State::Failed?AMBER:GREEN);
  if(otaUpdater.state()==nexus::ota::State::UpToDate)label("NO NEWER BUILD AVAILABLE",18,178,1,GREEN,BG);
  else if(otaUpdater.state()==nexus::ota::State::Available)label("READY TO DOWNLOAD / INSTALL",18,178,1,GREEN,BG);
  if(otaUpdater.latestBuild()){
   label("LATEST  "+String(otaUpdater.latestBuild())+"  "+otaUpdater.version(),18,151,1,ACCENT,BG);
   String note=otaUpdater.notes();if(note.length()>34)note=note.substring(0,34);
   label(note,18,168,1,MUTED,BG);
  }
  panel(10,190,220,34,ACCENT);label("CHECK FOR UPDATES",62,201,1,TFT_BLACK,ACCENT);
  const bool canInstall=otaUpdater.available();
  panel(10,232,220,34,canInstall?GREEN:PANEL2);
  label(canInstall?"INSTALL & RESTART":"INSTALL (CHECK FIRST)",canInstall?55:43,243,1,canInstall?TFT_BLACK:MUTED,canInstall?GREEN:PANEL2);
  if(otaUpdater.state()==nexus::ota::State::Installing){panel(10,272,220,4,PANEL2);ui.fillRect(10,272,220*otaUpdater.progressPercent()/100,4,ACCENT);}
 }
void drawDisplay(){
 panel(10,50,220,38);label("< BACK",16,62,1,MUTED);label("DISPLAY & ORIENTATION",82,62,1,ACCENT);
 panel(10,104,220,54,landscapeMode?PANEL2:PANEL);
 label("PORTRAIT",24,116,2,landscapeMode?MUTED:GREEN,landscapeMode?PANEL2:PANEL);
 label(landscapeMode?"CURRENTLY OFF":"CURRENTLY ON",24,140,1,MUTED,landscapeMode?PANEL2:PANEL);
 panel(10,166,220,54,landscapeMode?PANEL:PANEL2);
 label("LANDSCAPE",24,178,2,landscapeMode?GREEN:MUTED,landscapeMode?PANEL2:PANEL);
 label(landscapeMode?"CURRENTLY ON":"TAP TO ENABLE",24,202,1,MUTED,landscapeMode?PANEL2:PANEL);
 label("SCALED UI • TOUCH ROTATION",16,244,1,MUTED,BG);
}
void drawAppearance(){
 panel(10,50,220,38);label("BRIGHTNESS & THEME",16,62,2,ACCENT);
 panel(10,100,220,65,PANEL2);
 label("BACKLIGHT  "+String((displayBrightness*100)/255)+"%",20,110,1,WHITE,PANEL2);
 panel(18,132,52,25,PANEL);label("-",40,139,2,ACCENT,PANEL);
 panel(170,132,52,25,PANEL);label("+",191,139,2,ACCENT,PANEL);
 panel(10,178,220,55,PANEL2);
 label("COLOUR THEME",20,188,1,MUTED,PANEL2);
 label(darkTheme?"DARK  (ACTIVE)":"LIGHT  (ACTIVE)",20,207,2,ACCENT,PANEL2);
 label("Tap to switch theme",20,244,1,MUTED,BG);
}
void drawStartup(){
 panel(10,50,220,38);label("STARTUP & NAVIGATION",16,62,2,ACCENT);
 const char* names[]={"HOME","FM1 SWAP","FIRMWARE HUB","MUSIC"};
 for(uint8_t i=0;i<4;i++){
  const int y=94+i*33;const bool selected=startupPage==i;
  panel(10,y,220,29,selected?PANEL2:PANEL);
  label(names[i],22,y+12,1,selected?ACCENT:WHITE,selected?PANEL2:PANEL);
  if(selected)label("DEFAULT",163,y+12,1,GREEN,PANEL2);
 }
 panel(10,230,220,35,PANEL2);
 label("BOOT LOGO",20,236,1,MUTED,PANEL2);
 label(startupTapToEnter?"TAP TO ENTER":"AUTO / 3 SECONDS",20,250,1,ACCENT,PANEL2);
}
void drawUsbSettings(){
 panel(10,50,220,38);label("USB & COMPUTER",18,62,2,ACCENT);
 panel(10,100,220,65,PANEL2);
 label("USB HOST STATUS",20,110,1,MUTED,PANEL2);
 String status=nexus::usb::statusText();if(status.length()>29)status=status.substring(0,29);
 label(status,20,132,1,nexus::usb::fm1Detected()?GREEN:AMBER,PANEL2);
 panel(10,180,220,48,ACCENT);
 label(nexus::usb::state()==nexus::usb::State::Waiting?"START USB HOST":"USB HOST ACTIVE / CHECK",24,198,1,TFT_BLACK,ACCENT);
 label("CDC serial remains available in device mode",14,246,1,MUTED,BG);
}
void drawTouchCal(){
 panel(10,50,220,38);label("< BACK",16,62,1,MUTED);label("TOUCH CALIBRATION",91,62,1,ACCENT);
 if(touchCalSaved){
  panel(10,104,220,80,PANEL2);
  label("CALIBRATION SAVED",25,123,2,GREEN,PANEL2);
  label("Touch mapping is stored.",25,151,1,WHITE,PANEL2);
  panel(10,224,220,34,ACCENT);label("DONE - BACK TO SETTINGS",31,236,1,TFT_BLACK,ACCENT);
  return;
 }
 label("Hold finger on target centre",35,99,1,MUTED,BG);
 label("POINT "+String(touchCalStep+1)+" / 4",84,116,1,WHITE,BG);
 const int x=TOUCH_CAL_X[min<uint8_t>(touchCalStep,3)];
 const int y=TOUCH_CAL_Y[min<uint8_t>(touchCalStep,3)];
 ui.drawCircle(x,y,13,ACCENT);ui.drawCircle(x,y,5,WHITE);
 ui.drawFastHLine(x-19,y,39,GREEN);ui.drawFastVLine(x,y-19,39,GREEN);
 label(touchCalMessage,16,260,1,AMBER,BG);
}
void drawNetwork(){
 panel(10,50,220,36);
 label("NEXUS NETWORK",18,62,2,ACCENT);
 panel(10,94,220,48,PANEL2);
 label(wifiService.connected()?"WI-FI CONNECTED":"CONNECT WI-FI FIRST",20,105,1,wifiService.connected()?GREEN:AMBER,PANEL2);
 label("Community services are planned.",20,122,1,MUTED,PANEL2);
 const char* features[]={"NOW TUNING","TUNE WITH A FRIEND","ROOMS & CHANNELS","STATION DISCOVERY","MESSAGES & REACTIONS"};
 for(uint8_t i=0;i<5;i++){
  const int y=151+i*24;
  panel(10,y,220,20);
  label(String(i+1)+". "+features[i],17,y+6,1,WHITE);
 }
 label("NETWORK FEATURES COMING SOON",23,274,1,ACCENT,BG);
}
void drawWifi(){
 panel(10,50,220,29);
 label(wifiStateText(),16,60,1,wifiService.connected()?GREEN:AMBER);
 if(wifiShowNetworks){
  ui.fillRoundRect(10,83,220,25,4,ACCENT);
  label(wifiScanRunning?"SCANNING NETWORKS...":"SCAN AVAILABLE NETWORKS",wifiScanRunning?38:28,91,1,TFT_BLACK,ACCENT);
  if(wifiScanRunning){
   panel(10,114,220,100);label("Searching nearby Wi-Fi...",20,150,1,MUTED);
  }else if(wifiScanCount==0){
   panel(10,114,220,100);label("No networks found.",20,140,1,AMBER);label("Try scanning again.",20,160,1,MUTED);
  }else if(wifiScanCount>0){
   const int visible=min(wifiScanCount,4);
   for(int i=0;i<visible;i++){
    const int y=113+i*27;
    panel(10,y,220,24,PANEL2);
    String name=WiFi.SSID(i);
    if(name.length()>20)name=name.substring(0,20);
    label(name,17,y+7,1,WHITE,PANEL2);
    const int db=WiFi.RSSI(i);
    label(String(db)+"dBm",174,y+7,1,db>-67?GREEN:AMBER,PANEL2);
   }
  }else{
   panel(10,114,220,100);label("Tap SCAN to find networks.",18,150,1,MUTED);
  }
  ui.fillRoundRect(10,224,220,26,4,PANEL2);
  label("ENTER SSID MANUALLY",49,232,1,WHITE,PANEL2);
  panel(10,254,220,20,wifiService.connected()?AMBER:PANEL);
  label(wifiService.connected()?"FORGET SAVED WI-FI":"Select a network to connect",wifiService.connected()?61:16,259,1,wifiService.connected()?TFT_BLACK:MUTED,wifiService.connected()?AMBER:PANEL);
  return;
 }
 panel(10,83,220,25,PANEL2);
 String shownSsid=wifiSsid.isEmpty()?wifiService.ssid():wifiSsid;
 label("NETWORK: "+shownSsid.substring(0,23),15,91,1,WHITE,PANEL2);
 panel(10,112,220,25,wifiField==WifiField::Password?ACCENT:PANEL2);
 String passwordDisplay = wifiShowPassword ? wifiPassword : "";
 if (!wifiShowPassword) {
  for(size_t i=0;i<wifiPassword.length();i++) passwordDisplay += "*";
 }
 if (passwordDisplay.length() > 22) passwordDisplay = passwordDisplay.substring(0,22);
 label("PASS: "+passwordDisplay,15,120,1,WHITE,wifiField==WifiField::Password?BG:PANEL2);
 label(wifiShowPassword?"HIDE":"SHOW",183,120,1,ACCENT,wifiField==WifiField::Password?BG:PANEL2);
 const char* letterRows[]={"qwertyuiop","asdfghjkl","zxcvbnm"};
 const char* numberRows[]={"1234567890","!@#$%^&*()","-_=+[]{};:"};
 const char* symbolRows[]={"!@#$%^&*()","-_=+[]{};:",".,/?<>~"};
 const char** rows=wifiKeyboardMode==0?letterRows:(wifiKeyboardMode==1?numberRows:symbolRows);
 for(int row=0;row<3;row++){
  String keys=rows[row];int count=keys.length();int keyW=20;
  int start=10;
  if(wifiKeyboardMode==0&&row==1)start=21;
  if(wifiKeyboardMode==0&&row==2)start=43;
  for(int i=0;i<count;i++){
   String k=String(keys[i]);if(wifiKeyboardMode==0&&wifiUpper)k.toUpperCase();
   drawWifiKey(k,start+i*(keyW+1),143+row*27,keyW);
  }
 }
 const char* modeLabel=wifiKeyboardMode==0?"ABC":(wifiKeyboardMode==1?"123":"SYM");
 drawWifiKey(modeLabel,10,224,36);
 drawWifiKey("SHIFT",49,224,40);
 drawWifiKey("SPACE",92,224,45);
 drawWifiKey("DEL",140,224,27);
 drawWifiKey("CLR",170,224,27);
 drawWifiKey("BACK",199,224,31);
 ui.fillRoundRect(10,253,132,20,4,ACCENT);
 label("CONNECT",50,258,1,TFT_BLACK,ACCENT);
 ui.fillRoundRect(148,253,82,20,4,PANEL2);
 label("SCAN",171,258,1,WHITE,PANEL2);
}
void drawPage(){
 if(startupLogoActive)return;
 ui.fillScreen(BG);header();
 switch(page){case Page::Home:drawHome();break;case Page::Dock:drawDock();break;case Page::NexusOS:drawNexusOS();break;case Page::SdModules:drawSdModules();break;case Page::SwapSelect:drawSwapSelect();break;case Page::Swap:drawSwap();break;case Page::Tests:drawTests();break;case Page::SD:drawSD();break;case Page::Hub:drawHub();break;case Page::HubDetail:drawHubDetail();break;case Page::XY:drawXY();break;case Page::Music:drawMusic();break;case Page::MidiSettings:drawMidiSettings();break;case Page::Settings:drawSettings();break;case Page::Wifi:drawWifi();break;case Page::Display:drawDisplay();break;case Page::Appearance:drawAppearance();break;case Page::Startup:drawStartup();break;case Page::UsbSettings:drawUsbSettings();break;case Page::Recovery:drawRecovery();break;case Page::TouchCal:drawTouchCal();break;case Page::Update:drawUpdate();break;case Page::Fm1Update:drawFm1Update();break;case Page::Network:drawNetwork();break;case Page::TouchDiag:drawTouchDiagnostics();break;}
 if(!nexus::fm1os::busy())nav();
 Serial.printf("[NEXUS] page=%s\n",pageName(page));
}
void onTap(int x,int y){
 if(nexus::dock::trialActive()||nexus::fm1os::busy())return;
 if(page==Page::Fm1Update){
  using namespace nexus::fm1os;
  if(y>=NAV_TOUCH_Y)nexus::fm1os::close();
  else{
   if(x>=10&&x<93&&y>=48&&y<80){
    nexus::fm1os::close();page=Page::Settings;drawPage();return;
   }
   if(fm1OtherJob()||x<10||x>=230)return;
   if(step()==Step::Ready||step()==Step::Armed){
    if(y>=205&&y<231)acknowledgeBackup();
    else if(y>=236&&y<266)confirm();
   }else if(y>=221&&y<263){
    if(step()==Step::Available){
     setProgressCallback([](unsigned p){if(p==0)drawPage();else fm1Progress(p);});
     download();
     setProgressCallback(nullptr);
    }else if(step()==Step::Verified){
     nexus::fm1os::close();page=Page::NexusOS;nexusModulePage=0;
    }else startCheck();
   }
   drawPage();return;
  }
 }
 if(y>=NAV_TOUCH_Y){trialInstallArmed=false;int navX=constrain(x,0,SW-1);int i=navX/40;const Page p[]={Page::Home,Page::Dock,Page::Hub,Page::Music,Page::Settings,Page::Network};if(i>=0&&i<6){page=p[i];if(page==Page::Hub&&!sdReady)checkSD();if(page==Page::Hub&&hubShowSd)scanSdFirmwareFiles();drawPage();}return;}
 if(page==Page::SdModules){
  if(y<88){trialInstallArmed=false;page=Page::NexusOS;drawPage();return;}
  if(!useDuo&&y>=147&&y<177){
   trialInstallArmed=false;
   if(!dockModuleService.busy())loadTrialModule(!dockModuleService.available());
   drawPage();return;
  }
  if(y>=231&&y<266){
   using nexus::dock::TrialResult;
   if(nexus::dock::trialResult()==TrialResult::Installed){
    trialInstallArmed=false;page=Page::NexusOS;nexusModulePage=0;drawPage();return;
   }
   if(!trialFileChecked||!nexus::dock::trialAllowed()){drawPage();return;}
   const bool install=nexus::dock::trialResult()==TrialResult::RamPassed;
   if(install&&(!trialInstallArmed||millis()-trialArmedAt>=10000u)){
    trialInstallArmed=true;trialArmedAt=millis();drawPage();return;
   }
   trialInstallArmed=false;
   if(loadTrialModule(false)&&!nexus::dock::startModule(
      useDuo?nexusDuo:trialFileBytes,trialFileSize,useDuo?0x55725e90u:nexus::modules::kFminiCrc,install))
    trialFileMessage="TRANSFER REFUSED";
   drawPage();return;
  }
  return;
 }
 if(page==Page::NexusOS){
  if(y<88){
   if(x>=75){
    if(nexus::dock::trialActive()||dockModuleService.busy())return;
    useDuo=x<140;
    nexus::dock::resetTrialChoice(useDuo?"NEXUS DUO":nexus::modules::kFminiName);
    page=Page::SdModules;trialInstallArmed=false;loadTrialModule(false);
   }
   else page=Page::Dock;
   drawPage();return;
  }
  if(y>=130&&y<240){
   const uint8_t row=static_cast<uint8_t>((y-130)/22);
   const uint8_t pos=static_cast<uint8_t>(nexusModulePage*5u+row);
   nexus::dock::Module mod{};
   if(nexus::dock::moduleAt(pos,mod)&&mod.state==0){
    if(mod.index==nexus::dock::activeModuleIndex()&&!strcmp(mod.name,"NEXUS DUO")&&mod.version==1&&x>=108){
     nexus::dock::cueDuo(x>=161?1:0);drawPage();return;
    }
    const bool accepted=nexus::dock::selectModule(mod.name);
    Serial.printf("[NEXUS][DOCK] remote select %s: %s\\n",mod.name,accepted?"sent":"refused");
   }
   drawPage();return;
  }
  if(y>=250&&y<272){
   if(x<80){if(nexusModulePage>0)nexusModulePage--;}
   else if(x<160){nexus::dock::requestList();}
   else if((nexusModulePage+1u)*5u<nexus::dock::listedModuleCount())nexusModulePage++;
   drawPage();return;
  }
  return;
 }
 if(page==Page::Music){
  if(y>=94&&y<134){page=Page::XY;drawPage();return;}
  if(y>=139&&y<179){page=Page::MidiSettings;drawPage();return;}
  return;
 }
 if(page==Page::MidiSettings&&y<45){page=Page::Music;drawPage();return;}
 if(page==Page::XY&&y<45){page=Page::Music;drawPage();return;}
 if(page==Page::Home){
  if(y>=54&&y<=120){page=Page::Dock;drawPage();return;}
  if(y>=130&&y<=188&&x>=10&&x<=115){page=Page::Hub;if(!sdReady)checkSD();hubShowSd=false;hubScrollIndex=0;drawPage();return;}
  if(y>=130&&y<=188&&x>115&&x<=230){page=Page::Settings;settingsScrollIndex=5;drawPage();return;}
  if(y>=198&&y<=265){page=Page::Settings;drawPage();return;}
 }
 if(page==Page::Tests&&y>=105&&y<=225){
  if(y<145){page=Page::XY;drawPage();return;}
  if(y<188){page=Page::TouchDiag;drawPage();return;}
  if(y<230){page=Page::UsbSettings;drawPage();return;}
  page=Page::Settings;drawPage();return;
 }
 if(page==Page::TouchDiag&&y<45){page=Page::Tests;drawPage();return;}
 if(page==Page::SD&&y>=244){checkSD();scanSdFirmwareFiles();drawPage();return;}
 if(page==Page::Dock && y>=232 && y<240){
  if(nexus::usb::state()==nexus::usb::State::Waiting){
   const bool requested=nexus::usb::requestHost();
   Serial.printf("[NEXUS][USB] host activation requested: %s\\n",requested?"yes":"no");
  }
  drawPage();return;
 }
 if(page==Page::Dock && y>=242 && y<268){
  if(x<120){page=Page::NexusOS;nexusModulePage=0;drawPage();return;}
  page=Page::SwapSelect;
  hubScrollIndex=0;
  if(!sdReady)checkSD();
  scanSdFirmwareFiles();
  rebuildSwapLibraries();
  drawPage();
  return;
 }
 if(page==Page::SwapSelect){
  if(y>=96&&y<144){selectSwapLibrary(SwapFamily::Fm1);return;}
  if(y>=151&&y<199){selectSwapLibrary(SwapFamily::Smk37);return;}
  if(y>=206&&y<254){selectSwapLibrary(SwapFamily::Other);return;}
 }
 if(page==Page::Swap){
  if(y>=132&&y<242){
   const uint16_t index=hubScrollIndex+static_cast<uint16_t>((y-132)/22);
   if(index<swapFirmwareFiles.size()){
    selectedSdFirmwarePath=swapFirmwareFiles[index];
    nexus::fm1install::close();
    fm1InstallUi=Fm1InstallUi::Idle;fm1InstallStartedAt=0;
    selectedSdFirmwareProduct="";selectedSdFirmwareSize=0;
    selectedSdValidationAttempted=false;selectedSdValidation=nexus::fm1pkg::ValidationResult{};
    selectedSdFirmwareValid=readSdPackageHeader(selectedSdFirmwarePath,selectedSdFirmwareProduct,selectedSdFirmwareSize);
    sdDeleteArmed=false;detailReturnPage=Page::Swap;page=Page::HubDetail;drawPage();return;
   }
  }
  if(y>=246&&y<272){
   if(x<80)hubScrollIndex=hubScrollIndex>5?hubScrollIndex-5:0;
   else if(x<154){if(hubScrollIndex+5<swapFirmwareFiles.size())hubScrollIndex+=5;}
   else if(!sdBatchValidationRunning&&!firmwareHub.busy()&&swapFirmwareFiles.size()){
    sdBatchValidationRunning=true;sdBatchValidationIndex=0;sdBatchValidCount=0;sdBatchRejectedCount=0;sdBatchLastStepAt=0;
    Serial.printf("[NEXUS][FM1] batch validation started for %u package(s)\\n",static_cast<unsigned>(swapFirmwareFiles.size()));
   }
   drawPage();return;
  }

 }

 if(page==Page::Hub){
  if(y>=91&&y<120){hubShowSd=(x<120);hubScrollIndex=0;if(hubShowSd){if(!sdReady)checkSD();scanSdFirmwareFiles();}else if(sdReady&&wifiService.connected()&&!firmwareHub.busy()){lastHubAutoFetchAt=millis();hubAutoFetchAttempted=true;firmwareHub.refresh(true);}drawPage();return;}
  if(y>=158&&y<224){
   const uint16_t index=hubScrollIndex+static_cast<uint16_t>((y-158)/22);
   const uint16_t count=hubShowSd?static_cast<uint16_t>(sdFirmwareFiles.size()):firmwareHub.entryCount();
   if(index<count){
    selectedSdFirmwarePath="";
    nexus::fm1install::close();
    fm1InstallUi=Fm1InstallUi::Idle;fm1InstallStartedAt=0;
    if(hubShowSd){
     selectedSdFirmwarePath=sdFirmwareFiles[index];
     selectedSdFirmwareProduct="";
     selectedSdFirmwareSize=0;
     selectedSdValidationAttempted=false;selectedSdValidation=nexus::fm1pkg::ValidationResult{};
     selectedSdFirmwareValid=readSdPackageHeader(selectedSdFirmwarePath,selectedSdFirmwareProduct,selectedSdFirmwareSize);
     sdDeleteArmed=false;
    }
    else if(!firmwareHub.entryAt(index,selectedHubEntry)) return;
    page=Page::HubDetail;drawPage();return;
   }
  }
  if(y>=229&&y<250){
   const uint16_t count=hubShowSd?static_cast<uint16_t>(sdFirmwareFiles.size()):firmwareHub.entryCount();
   if(x<120){if(hubScrollIndex>0)hubScrollIndex--;}else if(hubScrollIndex+3<count)hubScrollIndex++;
   drawPage();return;
  }
  if(y>=254&&y<276){
   if(x<120){if(hubShowSd)scanSdFirmwareFiles();else{lastHubAutoFetchAt=millis();hubAutoFetchAttempted=true;firmwareHub.refresh(wifiService.connected());}}
   else{hubShowSd=!hubShowSd;hubScrollIndex=0;if(hubShowSd){if(!sdReady)checkSD();scanSdFirmwareFiles();}}
   drawPage();return;
  }
 }
 if(page==Page::HubDetail){
  if(y>=52&&y<86&&x>=170){
   // Online packages are first verified and saved to SD. A local package is
   // revalidated, then the INSTALL button runs the complete stock M-UPGRADE
   // flow: verify -> OTA loader -> write -> reboot -> identity confirmation.
   if(!selectedSdFirmwarePath.length()){
    const bool queued=!firmwareHub.busy()&&firmwareHub.download(selectedHubEntry);
    Serial.printf("[NEXUS][FM1] INSTALL staging: save package to SD %s\\n",queued?"queued":"unavailable");
   }else if(!nexus::fm1install::busy()){
    const bool started=nexus::fm1install::start(selectedSdFirmwarePath.c_str());
    Serial.printf("[NEXUS][FM1] real firmware install %s: %s\\n",
                  started?"started":"refused",nexus::fm1install::status());
   }
   drawPage();return;
  }
  // Package validation is completed before this install page. The former
  // validation-row tap is now reserved for live ROM/install status.
  if(y>=248&&y<276&&x<82){page=detailReturnPage;sdDeleteArmed=false;drawPage();return;}
  if(selectedSdFirmwarePath.length()&&y>=248&&y<276&&x>=86){
   if(!sdDeleteArmed){sdDeleteArmed=true;drawPage();return;}
   if(firmwareHub.busy()){
    sdDeleteArmed=false;
    Serial.println("[NEXUS][Hub] SD delete blocked while Hub operation is active");
    drawPage();return;
   }
   if(SD_MMC.remove(selectedSdFirmwarePath)){
    selectedSdFirmwarePath="";fm1InstallUi=Fm1InstallUi::Idle;fm1InstallStartedAt=0;sdDeleteArmed=false;scanSdFirmwareFiles();page=detailReturnPage;
    Serial.println("[NEXUS][Hub] SD firmware deleted");
   }else{sdDeleteArmed=false;Serial.println("[NEXUS][Hub] SD firmware delete failed");}
   drawPage();return;
  }
  if(!selectedSdFirmwarePath.length()&&y>=248&&y<276&&x>=86){
   const bool started=firmwareHub.download(selectedHubEntry);
   Serial.printf("[NEXUS][Hub] download request: %s\n",started?"started":"rejected");
   drawPage();return;
  }
 }
 if(page==Page::Appearance){
  if(y<45){page=Page::Settings;drawPage();return;}
  if(y>=128&&y<165){
   if(x<100)displayBrightness=displayBrightness>32?displayBrightness-32:16;
   else if(x>145)displayBrightness=displayBrightness<223?displayBrightness+32:255;
   preferences.begin("nexus1",false);preferences.putUChar("brightness",displayBrightness);preferences.end();
   applyBrightness();drawPage();return;
  }
  if(y>=178&&y<234){darkTheme=!darkTheme;applyTheme();preferences.begin("nexus1",false);preferences.putBool("darkTheme",darkTheme);preferences.end();drawPage();return;}
  return;
 }
 if(page==Page::Startup){
  if(y<45){page=Page::Settings;drawPage();return;}
  if(y>=230&&y<265){
   startupTapToEnter=!startupTapToEnter;preferences.begin("nexus1",false);preferences.putBool("bootTap",startupTapToEnter);preferences.end();drawPage();return;
  }
  if(y>=94&&y<226){
   const uint8_t selected=min<uint8_t>(3,(y-94)/33);
   startupPage=selected;preferences.begin("nexus1",false);preferences.putUChar("startupPage",startupPage);preferences.end();drawPage();return;
  }
  return;
 }
 if(page==Page::UsbSettings){
  if(y<45){page=Page::Settings;drawPage();return;}
  if(y>=180&&y<230){if(nexus::usb::state()==nexus::usb::State::Waiting)nexus::usb::requestHost();drawPage();return;}
  return;
 }
 if(page==Page::Recovery){
  if(y<45){page=Page::Settings;drawPage();return;}
  return;
 }
 if(page==Page::TouchCal){
  if(touchCalSaved&&y>=220){page=Page::Settings;drawPage();return;}
  return;
 }
 if(page==Page::Display){
  if(y<45){page=Page::Settings;drawPage();return;}
  if(y>=104&&y<158){landscapeMode=false;preferences.begin("nexus1",false);preferences.putBool("landscape",false);preferences.end();ui.setLandscape(false);tft.setRotation(0);loadTouchCalibration();drawPage();return;}
  if(y>=166&&y<220){landscapeMode=true;preferences.begin("nexus1",false);preferences.putBool("landscape",true);preferences.end();ui.setLandscape(true);tft.setRotation(1);loadTouchCalibration();drawPage();return;}
  return;
 }
 if(page==Page::Settings){
  if(y>=91&&y<266){
   const uint8_t row=static_cast<uint8_t>((y-91)/35);
   const uint8_t index=settingsScrollIndex+row;
   if(index==0){page=Page::Wifi;wifiShowNetworks=true;drawPage();return;}
   if(index==1){page=Page::Display;drawPage();return;}
   if(index==2){page=Page::Appearance;drawPage();return;}
   if(index==3){touchCalStep=0;touchCalSaved=false;touchCalMessage="Tap each target carefully.";page=Page::TouchCal;drawPage();return;}
   if(index==4){page=Page::Hub;hubShowSd=false;hubScrollIndex=0;if(!sdReady)checkSD();drawPage();return;}
   if(index==5){page=Page::Startup;drawPage();return;}
   if(index==6){page=Page::Update;drawPage();if(wifiService.connected()){otaUpdater.check();drawPage();}return;}
   if(index==7){nexus::fm1os::close();page=Page::Fm1Update;drawPage();return;}
   if(index==8){page=Page::UsbSettings;drawPage();return;}
   if(index==9){page=Page::Tests;drawPage();return;}
    if(index==10){page=Page::SD;if(!sdReady)checkSD();scanSdFirmwareFiles();drawPage();return;}
   if(index==11){page=Page::Recovery;drawPage();return;}
   // Remaining settings will be enabled as their hardware-backed controls are implemented.
   return;
  }
 }
 if(page==Page::Update){
  if(y<45){page=Page::Settings;drawPage();return;}
  if(y>=190&&y<226){otaUpdater.check();drawPage();return;}
  if(y>=232&&y<268){
   otaUpdater.install([](size_t done,size_t total){
    static uint8_t lastPaint=0;
    const uint8_t percent=total?static_cast<uint8_t>((done*100U)/total):0;
    if(percent>=lastPaint+5||percent==100){
     lastPaint=percent;
     ui.fillRect(10,272,220,4,PANEL2);
     ui.fillRect(10,272,(220*percent)/100,4,ACCENT);
    }
   });
   drawPage();return;
  }
  return;
 }
 if(page==Page::Wifi){
  if(wifiShowNetworks){
   if(y>=83&&y<110){
    if(!wifiScanRunning){
     // Do not let a saved-network auto-join overlap a new scan.
     if(wifiService.state()==nexus::hub::WifiState::Connecting){
      wifiService.disconnect(false);
     }
     WiFi.mode(WIFI_STA);
     WiFi.setAutoReconnect(false);
     WiFi.scanDelete();
     wifiScanCount=-1;
     const int scanStart=WiFi.scanNetworks(true);
     wifiScanRunning=(scanStart==WIFI_SCAN_RUNNING);
     if(scanStart>=0) wifiScanCount=scanStart;
     else if(scanStart==WIFI_SCAN_FAILED){wifiScanCount=0;wifiScanRunning=false;}
     Serial.printf("[NEXUS][WiFi] scan requested result=%d\\n",scanStart);
    }
    drawPage();return;
   }
   if(y>=113&&y<222&&wifiScanCount>0){
    int idx=(y-113)/27;
    if(idx>=0&&idx<min(wifiScanCount,4)){
     wifiSsid=WiFi.SSID(idx);
     wifiPassword="";
     wifiShowPassword=false;
     wifiField=WifiField::Password;
     wifiShowNetworks=false;
     Serial.printf("[NEXUS][WiFi] selected AP '%s' RSSI=%d dBm channel=%d auth=%d\\n",
                   wifiSsid.c_str(),WiFi.RSSI(idx),WiFi.channel(idx),
                   static_cast<int>(WiFi.encryptionType(idx)));
     drawPage();return;
    }
   }
   if(y>=224&&y<251){wifiShowNetworks=false;wifiField=WifiField::SSID;drawPage();return;}
   if(y>=254&&y<276&&wifiService.connected()){
    wifiService.disconnect(true);
    wifiSsid="";wifiPassword="";wifiShowPassword=false;
    wifiScanCount=-1;
    Serial.println("[NEXUS][WiFi] saved network forgotten by user");
    drawPage();return;
   }
   return;
  }
  if(y>=83&&y<109){wifiShowNetworks=true;drawPage();return;}
  if(y>=112&&y<138){
   if(x>=178) wifiShowPassword=!wifiShowPassword;
   else wifiField=WifiField::Password;
   drawPage();return;
  }
  if(y>=143&&y<224){
   const char* letterRows[]={"qwertyuiop","asdfghjkl","zxcvbnm"};
   const char* numberRows[]={"1234567890","!@#$%^&*()","-_=+[]{};:"};
   const char* symbolRows[]={"!@#$%^&*()","-_=+[]{};:",".,/?<>~"};
   const char** rows=wifiKeyboardMode==0?letterRows:(wifiKeyboardMode==1?numberRows:symbolRows);
   int row=(y-143)/27;int count=strlen(rows[row]);int keyW=20;int start=10;
   if(wifiKeyboardMode==0&&row==1)start=21;
   if(wifiKeyboardMode==0&&row==2)start=43;
   int idx=(x-start)/(keyW+1);
   if(idx>=0&&idx<count&&x>=start+idx*(keyW+1)){
    char c=rows[row][idx];if(wifiKeyboardMode==0&&wifiUpper)c=static_cast<char>(toupper(static_cast<unsigned char>(c)));
    if(wifiField==WifiField::SSID){if(wifiSsid.length()<32)wifiSsid+=c;}
    else if(wifiPassword.length()<63)wifiPassword+=c;
    drawPage();return;
   }
  }
  if(y>=224&&y<249){
   if(x<47)wifiKeyboardMode=(wifiKeyboardMode+1)%3;
   else if(x<90&&wifiKeyboardMode==0)wifiUpper=!wifiUpper;
   else if(x<138){if(wifiField==WifiField::SSID){if(wifiSsid.length()<32)wifiSsid+=" ";}else if(wifiPassword.length()<63)wifiPassword+=" ";}
   else if(x<168){if(wifiField==WifiField::SSID)wifiSsid.remove(wifiSsid.length()?wifiSsid.length()-1:0);else wifiPassword.remove(wifiPassword.length()?wifiPassword.length()-1:0);}
   else if(x<198){if(wifiField==WifiField::SSID)wifiSsid="";else wifiPassword="";}
   else{wifiShowNetworks=true;drawPage();return;}
   drawPage();return;
  }
  if(y>=253&&y<276){
   if(x<145){
    Serial.printf("[NEXUS][WiFi] connect button: SSID='%s' password_length=%u\\n",
                  wifiSsid.c_str(),static_cast<unsigned>(wifiPassword.length()));
    wifiService.connect(wifiSsid,wifiPassword);
   }
   else{wifiShowNetworks=true;wifiScanCount=-1;}
   drawPage();return;
  }
 }
 // XY movement is handled continuously in loop(); avoid a full-page redraw on touch-down.
}
}
void setup(){
 Serial.begin(115200);delay(300);Serial.println("\nNEXUS-1 ES3C28P Hardware Test v0.2");
 // Match FM1 Buddy: TLS allocations prefer PSRAM, falling back to internal RAM.
 mbedtls_platform_set_calloc_free(
     [](size_t n, size_t size) {
       void* p = heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM);
       return p ? p : heap_caps_calloc(n, size, MALLOC_CAP_INTERNAL);
     },
     free);
 wifiService.begin();
 pinMode(TOUCH_RST,OUTPUT);digitalWrite(TOUCH_RST,LOW);delay(10);digitalWrite(TOUCH_RST,HIGH);
 pinMode(TOUCH_INT,INPUT);Wire.begin(TOUCH_SDA,TOUCH_SCL,400000);touchReadyAt=millis()+300;
 preferences.begin("nexus1",true);landscapeMode=preferences.getBool("landscape",false);displayBrightness=preferences.getUChar("brightness",220);darkTheme=preferences.getBool("darkTheme",true);startupPage=preferences.getUChar("startupPage",0);startupTapToEnter=preferences.getBool("bootTap",false);preferences.end();
 applyTheme();
 loadTouchCalibration();
 tft.init();pinMode(TFT_BL,OUTPUT);applyBrightness();tft.setRotation(landscapeMode?1:0);ui.setLandscape(landscapeMode);ui.fillScreen(TFT_BLACK);
 switch(startupPage){case 1:page=Page::Dock;break;case 2:page=Page::Hub;break;case 3:page=Page::Music;break;default:page=Page::Home;break;}
 startupLogoActive=true;drawStartupLogo();startupLogoAt=millis();
 Wire.beginTransmission(TOUCH_ADDR);touchBusSeen=(Wire.endTransmission()==0);
 Serial.printf("[NEXUS] FT6336 I2C %s\n",touchBusSeen?"found":"not responding");
 // Match FM1 Buddy: mount SD before the Firmware Hub job starts.
 checkSD();
 dockModuleService.begin(sdReady);
 Serial.printf("[NEXUS][Hub] startup SD mount: %s\\n",sdReady?"ready":"unavailable");
 nexus::usb::begin();

 // Confirm a newly installed OTA image only after the core UI, touch,
 // storage service and USB host startup sequence has completed. If startup
 // resets before this point, the ESP-IDF bootloader can roll back the image.
 const esp_partition_t* runningPartition = esp_ota_get_running_partition();
 esp_ota_img_states_t imageState = ESP_OTA_IMG_UNDEFINED;
 if (runningPartition &&
     esp_ota_get_state_partition(runningPartition, &imageState) == ESP_OK &&
     imageState == ESP_OTA_IMG_PENDING_VERIFY) {
  const esp_err_t confirmResult = esp_ota_mark_app_valid_cancel_rollback();
  Serial.printf("[NEXUS][OTA] first-boot confirmation: %s (%d)\\n",
                confirmResult == ESP_OK ? "CONFIRMED" : "FAILED",
                static_cast<int>(confirmResult));
  if (confirmResult != ESP_OK) {
   Serial.println("[NEXUS][OTA] image remains unconfirmed; bootloader rollback remains armed");
  }
 } else {
  Serial.println("[NEXUS][OTA] no pending image confirmation required");
 }
}
void loop(){
 static uint32_t lastMidiUiRefresh=0;
 static uint32_t lastMidiRxShown=0;
 static nexus::hub::WifiState lastWifiUiState = nexus::hub::WifiState::Disabled;
 static nexus::usb::State lastUsbUiState = nexus::usb::State::Waiting;
 static String lastDockUiStatus = "";
 static String lastDockDownloadStatus = "";
 nexus::dock::setMonitoring(page==Page::NexusOS||page==Page::SdModules);
 nexus::usb::poll();
 const nexus::usb::State currentUsbUiState = nexus::usb::state();
 static auto previousStockStage=nexus::fm1install::Stage::Idle;
 static int previousStockProgress=-1;
 const auto stockStage=nexus::fm1install::stage();
 const int stockProgress=int(nexus::fm1install::progress());
 if(stockStage!=previousStockStage||stockProgress!=previousStockProgress){
  previousStockStage=stockStage;previousStockProgress=stockProgress;
  if(page==Page::HubDetail)drawPage();
 }
 if(nexus::fm1install::busy()){
  // Keep the USB updater serviced continuously. Do not allow SD catalogue,
  // Wi-Fi, touch or another write job to interrupt an FM1 installation.
  wasDown=true;lastTap=millis();lastUsbUiState=currentUsbUiState;delay(1);return;
 }
 if(page==Page::Fm1Update){
  static auto prior=nexus::fm1os::Step::Idle;
  static int previousProgress=-1;
  static bool priorConflict=false;
  auto nowStep=nexus::fm1os::step();
  if(prior!=nowStep||priorConflict!=fm1OtherJob()||currentUsbUiState!=lastUsbUiState){
   prior=nowStep;priorConflict=fm1OtherJob();previousProgress=-1;drawPage();
  }
  if(nexus::fm1os::busy()){
   const int pct=nexus::fm1os::progress();
   if(pct!=previousProgress){previousProgress=pct;fm1Progress(pct);}
   // Do not poll touch, the catalogue or other SD/MIDI jobs mid-write.
   wasDown=true;lastTap=millis();lastUsbUiState=currentUsbUiState;delay(1);return;
  }
 }
 if(page==Page::MidiSettings && millis()-lastMidiUiRefresh>=250){
  lastMidiUiRefresh=millis(); const uint32_t rx=nexus::usb::midiRxEventCount();
  if(rx!=lastMidiRxShown){lastMidiRxShown=rx;drawPage();}
 }
 const String currentDockUiStatus = String(nexus::usb::statusText()) + String(nexus::usb::deviceName()) + String(nexus::dock::statusText()) + String(nexus::dock::moduleCount()) + "/" + String(nexus::dock::activeModuleIndex()) + "/" + String(nexus::dock::switchResult()) + "/" + String(nexus::dock::trialStatus()) + "/" + String(nexus::dock::trialBytes()/1024u);
 const String currentDockDownloadStatus=dockModuleService.status();
 if(currentDockDownloadStatus!=lastDockDownloadStatus){
  lastDockDownloadStatus=currentDockDownloadStatus;
  if(!useDuo)trialFileMessage=currentDockDownloadStatus;
  if(page==Page::SdModules&&!dockModuleService.busy()&&dockModuleService.available())
   loadTrialModule(false);
  if(page==Page::SdModules)drawPage();
 }
 if(currentUsbUiState!=lastUsbUiState){
  lastUsbUiState=currentUsbUiState;
  if(page==Page::Home || page==Page::Dock || page==Page::NexusOS || page==Page::SdModules || page==Page::Tests || page==Page::HubDetail) {trialInstallArmed=false;drawPage();}
 }
 if((page==Page::Dock || page==Page::NexusOS || page==Page::SdModules || page==Page::Tests || page==Page::Home || page==Page::HubDetail) && currentDockUiStatus != lastDockUiStatus){
  lastDockUiStatus = currentDockUiStatus;
  if(nexus::dock::trialResult()!=nexus::dock::TrialResult::RamPassed)trialInstallArmed=false;
  drawPage();
 }
 if(page==Page::SdModules&&trialInstallArmed&&millis()-trialArmedAt>=10000u){trialInstallArmed=false;drawPage();}
 wifiService.poll();
 // Auto-fetch once per boot/session when the online catalogue has not yet
 // been attempted. A failed response must not trigger an endless 15-second
 // download/cache/retry loop; the visible REFRESH control remains available.
 if(page==Page::Hub && !hubShowSd && sdReady && wifiService.connected() &&
    !hubAutoFetchAttempted && !firmwareHub.busy() &&
    (firmwareHub.state()==nexus::hub::HubState::Empty || firmwareHub.state()==nexus::hub::HubState::Cached) &&
    millis()-lastHubAutoFetchAt>=15000){
  lastHubAutoFetchAt=millis();
  hubAutoFetchAttempted=true;
  firmwareHub.refresh(true);
 }
 if(page==Page::Hub || page==Page::HubDetail || page==Page::Swap || page==Page::SwapSelect){
  static String previousHubStatus="";
  String currentHubStatus=firmwareHub.status();
  if(currentHubStatus!=previousHubStatus){
   previousHubStatus=currentHubStatus;
   // Refresh local packages as soon as a download passes SHA-256 and is
   // promoted into /fm1/, without requiring a manual SD rescan.
   if(currentHubStatus.startsWith("Verified package saved:")){
    // Defer the SD scan until the Hub task releases the card.
    sdRescanPending=true;
   }
   drawPage();
  }
 }
 if(sdRescanPending && !firmwareHub.busy()){
  if(!sdReady)checkSD();
  scanSdFirmwareFiles();
  if(page==Page::Hub || page==Page::HubDetail || page==Page::Swap || page==Page::SwapSelect)drawPage();
 }
 if(sdBatchValidationRunning&&!firmwareHub.busy()&&millis()-sdBatchLastStepAt>=20){
  sdBatchLastStepAt=millis();
  if(sdBatchValidationIndex<swapFirmwareFiles.size()){
   const String packagePath=swapFirmwareFiles[sdBatchValidationIndex];
   File package=SD_MMC.open(packagePath,FILE_READ);
   nexus::fm1pkg::ValidationResult result;
   const bool opened=static_cast<bool>(package);
   const bool valid=opened&&nexus::fm1pkg::validate(package,result);
   if(package)package.close();
   if(valid)sdBatchValidCount++;else sdBatchRejectedCount++;
   Serial.printf("[NEXUS][FM1] batch %u/%u: %s — %s; product=%s; bytes=%lu\\n",
    static_cast<unsigned>(sdBatchValidationIndex+1),static_cast<unsigned>(swapFirmwareFiles.size()),
    packagePath.c_str(),opened?result.reason:"CANNOT OPEN FILE",result.product,
    static_cast<unsigned long>(result.fileSize));
   sdBatchValidationIndex++;
  }
  if(sdBatchValidationIndex>=swapFirmwareFiles.size()){
   sdBatchValidationRunning=false;
   Serial.printf("[NEXUS][FM1] batch validation complete: %u valid, %u rejected, %u total\\n",
    static_cast<unsigned>(sdBatchValidCount),static_cast<unsigned>(sdBatchRejectedCount),static_cast<unsigned>(swapFirmwareFiles.size()));
  }
  if(page==Page::Swap)drawPage();
 }
 const nexus::hub::WifiState currentWifiUiState = wifiService.state();
 if(page==Page::Wifi && currentWifiUiState!=lastWifiUiState){
  lastWifiUiState=currentWifiUiState;
  drawPage();
 }
 if(wifiScanRunning){
  const int result=WiFi.scanComplete();
  if(result>=0){wifiScanCount=result;wifiScanRunning=false;if(page==Page::Wifi)drawPage();}
  else if(result==WIFI_SCAN_FAILED){wifiScanCount=0;wifiScanRunning=false;if(page==Page::Settings)drawPage();}
 }
 int x=0,y=0;bool down=false;
 if((int32_t)(millis()-touchReadyAt)>=0)down=touchRead(x,y);
 uint32_t now=millis();
 // Continue USB, Wi-Fi, storage and OTA initialization; gate only UI input/paint.
 // Fresh touch after release skips the logo; auto mode cannot trap the user.
 if(startupLogoActive){
  if(!down && (int32_t)(now-touchReadyAt)>=0)startupLogoSawRelease=true;
  if((down && startupLogoSawRelease) || (!startupTapToEnter && now-startupLogoAt>=STARTUP_LOGO_MS)){
   startupLogoActive=false;wasDown=down;lastTap=now;drawPage();
  }
  delay(1);return;
 }
 if(page==Page::TouchDiag){static uint32_t lastTouchDiagPaint=0;if(now-lastTouchDiagPaint>=250){lastTouchDiagPaint=now;drawTouchDiagnostics();}}
 if(down&&!wasDown&&now-lastTap>180){
  lastTap=now;
  if(page==Page::TouchCal&&!touchCalSaved){if(y<45&&x<85){page=Page::Settings;drawPage();}else captureTouchCalibration();wasDown=down;delay(1);return;}
  // Defer Hub-list activation until finger-up so a drag never opens a row.
  hubListGesture=(page==Page::Hub && x>=10 && x<=230 && y>=158 && y<224);
  swapListGesture=(page==Page::Swap && x>=10 && x<=230 && y>=132 && y<242);
  settingsListGesture=(page==Page::Settings && x>=10 && x<=230 && y>=91 && y<266);
  hubListMoved=false;swapListMoved=false;settingsListMoved=false;
  if(hubListGesture){
   hubListTouchStartX=x;hubListTouchStartY=y;hubListTouchLastY=y;
  }else if(swapListGesture){
   swapListTouchStartX=x;swapListTouchStartY=y;swapListTouchLastY=y;
  }else if(settingsListGesture){
   settingsTouchStartY=y;settingsTouchLastY=y;
  }else onTap(x,y);
 }
 if(down&&hubListGesture){
  if(abs(y-hubListTouchStartY)>=8)hubListMoved=true;
  hubListTouchLastY=y;
 }
 if(down&&swapListGesture){
  if(abs(y-swapListTouchStartY)>=8)swapListMoved=true;
  swapListTouchLastY=y;
 }
 if(down&&settingsListGesture){
  if(abs(y-settingsTouchStartY)>=8)settingsListMoved=true;
  settingsTouchLastY=y;
 }
 if(!down&&wasDown&&swapListGesture){
  if(swapListMoved){
   const int deltaY=swapListTouchStartY-swapListTouchLastY;
   const int steps=max(1,(abs(deltaY)+21)/22);
   const uint16_t maxOffset=swapFirmwareFiles.size()>5?static_cast<uint16_t>(swapFirmwareFiles.size()-5):0;
   if(deltaY>0)hubScrollIndex=min<uint16_t>(maxOffset,hubScrollIndex+steps);
   else if(deltaY<0)hubScrollIndex=hubScrollIndex>steps?hubScrollIndex-steps:0;
   drawPage();
  }else onTap(swapListTouchStartX,swapListTouchStartY);
  swapListGesture=false;
 }
 if(!down&&wasDown&&settingsListGesture){
  if(settingsListMoved){
   const int deltaY=settingsTouchStartY-settingsTouchLastY;
   const int steps=max(1,(abs(deltaY)+34)/35);
   const uint8_t maxOffset=7;
   if(deltaY>0)settingsScrollIndex=min<uint8_t>(maxOffset,settingsScrollIndex+steps);
   else if(deltaY<0)settingsScrollIndex=settingsScrollIndex>steps?settingsScrollIndex-steps:0;
   drawPage();
  }else onTap(20,settingsTouchStartY);
  settingsListGesture=false;
 }
 if(!down&&wasDown&&hubListGesture){
  if(hubListMoved){
   const int deltaY=hubListTouchStartY-hubListTouchLastY;
   const int steps=max(1,(abs(deltaY)+21)/22);
   const uint16_t count=hubShowSd?static_cast<uint16_t>(sdFirmwareFiles.size()):firmwareHub.entryCount();
   const uint16_t maxOffset=count>3?count-3:0;
   if(deltaY>0)hubScrollIndex=min<uint16_t>(maxOffset,hubScrollIndex+steps);
   else if(deltaY<0)hubScrollIndex=hubScrollIndex>steps?hubScrollIndex-steps:0;
   drawPage();
  }else onTap(hubListTouchStartX,hubListTouchStartY);
  hubListGesture=false;
 }
 if(down&&page==Page::XY&&x>=20&&x<=220&&y>=116&&y<=261){
  static uint32_t redrawAt=0;
  if(now-redrawAt>=12 && (x!=px || y!=py)){
   redrawAt=now;
   const int oldX=px,oldY=py;
   // Keep the complete marker clear of the rounded pad border.
   // The marker's outer ring has an 11 px radius; leave a visible gap
   // so dragging to an edge cannot paint over the grid outline.
   px=constrain(x,34,205);
   py=constrain(y,130,246);
   restoreXYMarker(oldX,oldY);
   ui.fillRect(14,263,130,16,BG);
   label("X "+String(px)+"   Y "+String(py),18,266,1,MUTED,BG);
  }
 }
 wasDown=down;delay(1);
}

