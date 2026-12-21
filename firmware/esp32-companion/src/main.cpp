#include <Arduino.h>
#include <Wire.h>
#include <SPI.h>
#include <SD_MMC.h>
#include <TFT_eSPI.h>
#include "hub_wifi.h"
#include "usb_host.h"
#include "fm1_install_staging.h"
#include <WiFi.h>
#include <vector>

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
constexpr int SW = 240, SH = 320, HEADER_H = 42, NAV_Y = 278;
constexpr uint16_t BG=0x0841, PANEL=0x10A2, PANEL2=0x18E3, ACCENT=0x07FF;
constexpr uint16_t GREEN=0x3DCA, AMBER=0xFDC0, WHITE=0xFFFF, MUTED=0x9CF3;
TFT_eSPI tft;
nexus::hub::WifiService wifiService;
enum class Page:uint8_t { Home, Tests, Hub, XY, Settings };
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
uint32_t lastTap=0, touchReadyAt=0;
int px=120, py=185;
bool sdReady=false, sdTried=false, touchBusSeen=false;
uint8_t touchId=0;
uint32_t touchReads=0;
String sdMessage="Not checked";
uint64_t sdTotal=0, sdUsed=0;
struct LocalFirmware { String path; String name; uint32_t bytes=0; };
std::vector<LocalFirmware> localFirmwares;
String hubMessage="SD library not scanned";
int selectedFirmware=-1;
nexus::install::Inspection selectedInspection;

bool isFirmwareFile(const String& name) {
 String lower=name; lower.toLowerCase();
 return lower.endsWith(".fwsc") || lower.endsWith(".bin");
}
void scanFirmwareDirectory(const char* directory) {
 if(!sdReady) return;
 File root=SD_MMC.open(directory);
 if(!root || !root.isDirectory()) return;
 for(File entry=root.openNextFile(); entry && localFirmwares.size()<32; entry=root.openNextFile()) {
  if(entry.isDirectory()) continue;
  String path=entry.name();
  if(!isFirmwareFile(path)) continue;
  LocalFirmware item;
  item.path=path; item.name=path.substring(path.lastIndexOf('/')+1); item.bytes=entry.size();
  localFirmwares.push_back(item);
 }
}
void scanFirmwareLibrary() {
 localFirmwares.clear();
 selectedFirmware=-1;
 if(!sdReady) { hubMessage="Mount SD card first"; return; }
 scanFirmwareDirectory("/");
 scanFirmwareDirectory("/firmware");
 hubMessage=localFirmwares.empty()?"No .fwsc/.bin packages found":"Packages detected; install locked";
 Serial.printf("[NEXUS][Hub] local package scan: %u package(s)\n",static_cast<unsigned>(localFirmwares.size()));
}

const char* pageName(Page p) {
 switch(p){case Page::Home:return "HOME";case Page::Tests:return "HARDWARE TEST";case Page::Hub:return "FIRMWARE HUB";case Page::XY:return "XY TEST";case Page::Settings:return "BOARD INFO";}
 return "NEXUS-1";
}
void label(const String&s,int x,int y,uint8_t size,uint16_t color,uint16_t bg=PANEL){
 tft.setTextSize(size);tft.setTextColor(color,bg);tft.setCursor(x,y);tft.print(s);
}
void panel(int x,int y,int w,int h,uint16_t c=PANEL){tft.fillRoundRect(x,y,w,h,8,c);}
void header(){
 tft.fillRect(0,0,SW,HEADER_H,TFT_BLACK);
 label("NEXUS-1",12,8,2,ACCENT,TFT_BLACK);
 label("HW TEST 0.2",137,15,1,MUTED,TFT_BLACK);
 label(nexus::usb::fm1Connected()?"FM1+":"FM1-",202,15,1,nexus::usb::fm1Connected()?GREEN:AMBER,TFT_BLACK);
 tft.drawFastHLine(0,HEADER_H-1,SW,ACCENT);
}
void nav(){
 tft.fillRect(0,NAV_Y,SW,SH-NAV_Y,TFT_BLACK);
 const char* names[]={"HOME","TEST","HUB","XY","WIFI"};
 const Page pages[]={Page::Home,Page::Tests,Page::Hub,Page::XY,Page::Settings};
 for(int i=0;i<5;i++){
  int x=i*48; bool a=page==pages[i];
  if(a)tft.fillRoundRect(x+2,NAV_Y+4,44,34,5,PANEL2);
  tft.setTextSize(1);tft.setTextColor(a?ACCENT:MUTED,a?PANEL2:TFT_BLACK);
  tft.setCursor(x+(48-tft.textWidth(names[i]))/2,NAV_Y+17);tft.print(names[i]);
 }
}
void rowStatus(int y,const char* name,bool ok,const String& detail){
 panel(10,y,220,36);
 label(name,18,y+6,1,WHITE);
 label(ok?"OK":"CHECK",164,y+6,1,ok?GREEN:AMBER);
 label(detail,18,y+21,1,MUTED);
}
bool touchRead(int& x,int& y){
 uint8_t r[13];
 Wire.beginTransmission(TOUCH_ADDR);Wire.write(0x02);
 if(Wire.endTransmission(false)!=0 || Wire.requestFrom(TOUCH_ADDR,(uint8_t)13)!=13)return false;
 for(uint8_t &b:r)b=Wire.read();
 uint8_t n=r[0]&0x0F;
 if(!n)return false;
 const uint8_t*p=r+1;
 if((p[0]>>6)==1)return false;
 x=((p[0]&0x0F)<<8)|p[1];
 y=((p[2]&0x0F)<<8)|p[3];
 x=constrain(x,0,SW-1);y=constrain(y,0,SH-1);
 touchId=p[2]>>4;touchReads++;
 return true;
}
void checkSD(){
 sdTried=true;sdReady=false;sdMessage="Mounting card...";
 SD_MMC.end();
 SD_MMC.setPins(SD_CLK,SD_CMD,SD_D0,SD_D1,SD_D2,SD_D3);
 sdReady=SD_MMC.begin("/sdcard",false);
 if(!sdReady){
  SD_MMC.setPins(SD_CLK,SD_CMD,SD_D0);
  sdReady=SD_MMC.begin("/sdcard",true);
 }
 if(sdReady){
  sdTotal=SD_MMC.totalBytes();sdUsed=SD_MMC.usedBytes();
  sdMessage=String(SD_MMC.cardType()==CARD_NONE?"No card":"Card mounted");
 }else sdMessage="Mount failed / no card";
 Serial.printf("[NEXUS] SD: %s\n",sdMessage.c_str());
}
void drawHome(){
 panel(10,54,220,78);
 tft.drawRoundRect(10,54,220,78,8,ACCENT);
 label("PROTOTYPE STATUS",20,65,1,MUTED);
 label("DISPLAY + TOUCH",20,84,2,GREEN);
 label("TAP TO OPEN HARDWARE TESTS",20,112,1,WHITE);
 panel(10,142,105,58);tft.drawRoundRect(10,142,105,58,8,ACCENT);label("TOUCH",20,153,1,MUTED);label("OPEN XY TEST",20,174,1,GREEN);
 panel(125,142,105,58);tft.drawRoundRect(125,142,105,58,8,ACCENT);label("FIRMWARE HUB",135,153,1,MUTED);label(sdReady?"OPEN HUB":"CHECK SD",135,174,1,sdReady?GREEN:AMBER);
 panel(10,211,220,54);tft.drawRoundRect(10,211,220,54,8,ACCENT);label("FM1 USB / MIDI LINK",20,222,1,ACCENT);label("TAP FOR BOARD / LINK STATUS",20,240,1,MUTED);
}
void drawTests(){
 panel(10,54,220,42);label("HARDWARE CHECKS",20,68,2,WHITE);
 rowStatus(105,"LCD / BACKLIGHT",true,"Screen is drawing this page");
 rowStatus(147,"FT6336 TOUCH",touchBusSeen,"I2C 0x38 / reads "+String(touchReads));
 rowStatus(189,"MICRO SD",sdTried&&sdReady,sdTried?sdMessage:"Tap HUB page to test");
 rowStatus(231,"FM1 USB / MIDI",nexus::usb::fm1Connected(),String(nexus::usb::statusText())+" "+nexus::usb::deviceName());
}
void drawHub(){
 if(selectedFirmware>=0 && selectedFirmware<(int)localFirmwares.size()){
  const auto &f=localFirmwares[selectedFirmware];
  panel(10,50,220,36);label("PACKAGE DETAILS",18,61,2,WHITE);
  panel(10,94,220,52,PANEL2);
  String name=f.name;if(name.length()>18)name=name.substring(0,18);
  label(name,16,102,1,WHITE,PANEL2);
  // Top-right action is on the same row as the firmware name.
  panel(176,96,52,22,PANEL);label("INSTALL",179,103,1,AMBER);
  label("LOCKED - PROTOCOL PENDING",16,125,1,AMBER,PANEL2);
  panel(10,152,220,104);
  label("Size: "+String(f.bytes)+" bytes",16,164,1,WHITE);
  label("CRC32: "+String(selectedInspection.crc32,HEX),16,184,1,MUTED);
  label("SD checked: "+String(selectedInspection.status==nexus::install::Status::ReadyForProtocol?"YES":"NO"),16,204,1,MUTED);
  label(nexus::usb::bootloaderBulkEndpointsFound()?"FM1 MSC BULK IN/OUT":(nexus::usb::bootloaderStorageInterfaceFound()?"FM1 MSC INTERFACE FOUND":(nexus::usb::bootloaderConnected()?"BOOTLOADER FOUND":"FM1 transfer: NOT VERIFIED")),16,224,1,nexus::usb::bootloaderConnected()?GREEN:AMBER);
  label("BACK",18,261,1,ACCENT,BG);
  return;
 }

 panel(10,50,220,32);label("FIRMWARE HUB",18,60,2,WHITE);
 label(sdReady?"SD LIBRARY":"SD NOT MOUNTED",18,87,1,sdReady?GREEN:AMBER);
 if(!sdReady){panel(10,105,220,62);label("Mount the card to scan",22,122,1,MUTED);label("real FM1 packages.",22,141,1,MUTED);}
 else if(localFirmwares.empty()){panel(10,105,220,62);label("No packages detected",20,122,1,AMBER);label("Use /firmware or card root",20,141,1,MUTED);}
 else {
  const int visible=min((int)localFirmwares.size(),5);
  for(int i=0;i<visible;i++){
   const int y=103+i*29; panel(10,y,220,26,PANEL2);
   String n=localFirmwares[i].name; if(n.length()>22)n=n.substring(0,22);
   label(n,16,y+5,1,WHITE,PANEL2);
   label(String((unsigned long)localFirmwares[i].bytes/1024)+"K",184,y+5,1,MUTED,PANEL2);
  }
 }
 panel(10,251,220,23,PANEL2);label("RESCAN SD",82,258,1,ACCENT,PANEL2);
 label(hubMessage,12,276,1,MUTED,BG);
}
void drawXYGrid(){
 int x=20,y=116,w=200,h=145;
 tft.fillRoundRect(x,y,w,h,8,TFT_BLACK);
 for(int i=1;i<4;i++){tft.drawFastVLine(x+i*w/4,y+8,h-16,0x39E7);tft.drawFastHLine(x+8,y+i*h/4,w-16,0x39E7);}
 tft.drawRoundRect(x,y,w,h,8,ACCENT);
}
void drawXYMarker(){
 tft.fillCircle(px,py,8,ACCENT);tft.drawCircle(px,py,11,WHITE);
}
void restoreXYMarker(int x,int y){
 // Restore only the old marker footprint, clipped to the pad interior.
 // This avoids painting square dark patches over the rounded border/background.
 const int left=max(21,x-12), right=min(219,x+12);
 const int top=max(117,y-12), bottom=min(260,y+12);
 if(left>right||top>bottom)return;
 tft.fillRect(left,top,right-left+1,bottom-top+1,TFT_BLACK);
 const int gx[]={70,120,170}; const int gy[]={152,188,224};
 for(int v:gx) if(v>=left&&v<=right)
  tft.drawFastVLine(v,top,bottom-top+1,0x39E7);
 for(int h:gy) if(h>=top&&h<=bottom)
  tft.drawFastHLine(left,h,right-left+1,0x39E7);
 // The cleared marker footprint can overlap the pad's lower/right outline.
 // Repaint the complete rounded border so it never appears to disappear.
 tft.drawRoundRect(20,116,200,145,8,ACCENT);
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
 tft.fillRoundRect(x,y,w,23,3,PANEL2);
 tft.drawRoundRect(x,y,w,23,3,0x39E7);
 tft.setTextSize(1);tft.setTextColor(WHITE,PANEL2);
 tft.setCursor(x+(w-tft.textWidth(key))/2,y+8);tft.print(key);
}
void drawSettings(){
 panel(10,50,220,29);
 label(wifiStateText(),16,60,1,wifiService.connected()?GREEN:AMBER);
 if(wifiShowNetworks){
  tft.fillRoundRect(10,83,220,25,4,ACCENT);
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
  tft.fillRoundRect(10,224,220,26,4,PANEL2);
  label("ENTER SSID MANUALLY",49,232,1,WHITE,PANEL2);
  panel(10,254,220,20,PANEL);
  label("Select a network to enter password",16,259,1,MUTED);
  return;
 }
 panel(10,83,220,25,PANEL2);
 label("NETWORK: "+wifiSsid.substring(0,23),15,91,1,WHITE,PANEL2);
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
 tft.fillRoundRect(10,253,132,20,4,ACCENT);
 label("CONNECT",50,258,1,TFT_BLACK,ACCENT);
 tft.fillRoundRect(148,253,82,20,4,PANEL2);
 label("SCAN",171,258,1,WHITE,PANEL2);
}
void drawPage(){
 tft.fillScreen(BG);header();
 switch(page){case Page::Home:drawHome();break;case Page::Tests:drawTests();break;case Page::Hub:drawHub();break;case Page::XY:drawXY();break;case Page::Settings:drawSettings();break;}
 nav();Serial.printf("[NEXUS] page=%s\n",pageName(page));
}
void onTap(int x,int y){
 if(y>=NAV_Y){int i=x/48;const Page p[]={Page::Home,Page::Tests,Page::Hub,Page::XY,Page::Settings};if(i>=0&&i<5){page=p[i];if(page==Page::Hub&&!sdTried)checkSD();if(page==Page::Hub)scanFirmwareLibrary();drawPage();}return;}
 if(page==Page::Home){
  if(y>=54&&y<=132){page=Page::Tests;drawPage();return;}
  if(y>=142&&y<=200&&x>=10&&x<=115){page=Page::XY;drawPage();return;}
  if(y>=142&&y<=200&&x>115&&x<=230){page=Page::Hub;if(!sdTried)checkSD();scanFirmwareLibrary();drawPage();return;}
  if(y>=211&&y<=265){page=Page::Settings;drawPage();return;}
 }
 if(page==Page::Tests&&y>=105&&y<=225){
  if(y<145){page=Page::Settings;drawPage();return;}
  if(y<188){page=Page::XY;drawPage();return;}
  page=Page::Hub;if(!sdTried)checkSD();scanFirmwareLibrary();drawPage();return;
 }
 if(page==Page::Hub&&selectedFirmware>=0){
  if(y>=250){selectedFirmware=-1;drawPage();return;}
  if(x>=176&&y>=96&&y<119){hubMessage="INSTALL locked: stock FM1 protocol unverified";drawPage();return;}
  return;
 }
 if(page==Page::Hub&&y>=103&&y<248){
  int idx=(y-103)/29;
  if(idx>=0&&idx<(int)localFirmwares.size()&&idx<5){
   selectedFirmware=idx;
   selectedInspection=nexus::install::inspect(localFirmwares[idx].path,localFirmwares[idx].bytes);
   drawPage();return;
  }
 }
 if(page==Page::Hub&&y>=245){if(!sdTried)checkSD();scanFirmwareLibrary();drawPage();return;}
 if(page==Page::Settings){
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
 wifiService.begin();
 pinMode(TOUCH_RST,OUTPUT);digitalWrite(TOUCH_RST,LOW);delay(10);digitalWrite(TOUCH_RST,HIGH);
 pinMode(TOUCH_INT,INPUT);Wire.begin(TOUCH_SDA,TOUCH_SCL,400000);touchReadyAt=millis()+300;
 tft.init();tft.setRotation(0);tft.fillScreen(TFT_BLACK);drawPage();
 Wire.beginTransmission(TOUCH_ADDR);touchBusSeen=(Wire.endTransmission()==0);
 Serial.printf("[NEXUS] FT6336 I2C %s\n",touchBusSeen?"found":"not responding");
 Serial.println("[NEXUS] SD test is user-triggered from SD tab; no files are written.");
 nexus::usb::begin();
}
void loop(){
 static nexus::hub::WifiState lastWifiUiState = nexus::hub::WifiState::Disabled;
 static nexus::usb::State lastUsbUiState = nexus::usb::State::Waiting;
 nexus::usb::poll();
 const nexus::usb::State currentUsbUiState = nexus::usb::state();
 if(currentUsbUiState!=lastUsbUiState){
  lastUsbUiState=currentUsbUiState;
  if(page==Page::Home || page==Page::Tests || (page==Page::Hub && selectedFirmware>=0)) drawPage();
 }
 wifiService.poll();
 const nexus::hub::WifiState currentWifiUiState = wifiService.state();
 if(page==Page::Settings && currentWifiUiState!=lastWifiUiState){
  lastWifiUiState=currentWifiUiState;
  drawPage();
 }
 if(wifiScanRunning){
  const int result=WiFi.scanComplete();
  if(result>=0){wifiScanCount=result;wifiScanRunning=false;if(page==Page::Settings)drawPage();}
  else if(result==WIFI_SCAN_FAILED){wifiScanCount=0;wifiScanRunning=false;if(page==Page::Settings)drawPage();}
 }
 int x=0,y=0;bool down=false;
 if((int32_t)(millis()-touchReadyAt)>=0)down=touchRead(x,y);
 uint32_t now=millis();
 if(down&&!wasDown&&now-lastTap>180){lastTap=now;onTap(x,y);}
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
   tft.fillRect(14,263,130,16,BG);
   label("X "+String(px)+"   Y "+String(py),18,266,1,MUTED,BG);
  }
 }
 wasDown=down;delay(1);
}
