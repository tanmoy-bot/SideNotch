// SideNotch: Win32 + GDI, no frameworks
#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shlobj.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Media.Control.h>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>
#include <cmath>
#include <map>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <shlwapi.h>
#include <winrt/Windows.Storage.Streams.h>
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>
using namespace winrt::Windows::Media::Control;
namespace fs = std::filesystem;
using std::wstring;

struct { int left=0, w=36, h=140, pos=40, open=200, close=600, alpha=245, clip=1, accent=0; } cfg;
struct Opt { const wchar_t* name; int* v; int step, lo, hi; };
Opt opts[] = {{L"Left side",&cfg.left,1,0,1},{L"Width",&cfg.w,4,14,60},{L"Height",&cfg.h,20,60,300},{L"Position %",&cfg.pos,10,0,90},
 {L"Open delay ms",&cfg.open,100,10,1500},{L"Close delay ms",&cfg.close,200,100,3000},{L"Opacity",&cfg.alpha,15,80,255},{L"Save clipboard",&cfg.clip,1,0,1}};
struct Btn { RECT r; std::function<void()> click, alt; };
std::vector<Btn> btns;
HWND win; HDC dc; HTHUMBNAIL thumb; RECT liveRect; HWND liveSrc;
GlobalSystemMediaTransportControlsSessionManager media{nullptr};
wstring dir, song, prompt, expr; bool isOpen, live, awake, playing; int tab; float k=1;
int S(int v){ return int(v*k); }

wstring ini(){ return dir+L"\\settings.ini"; }
void settings(bool save){
  for(auto& o:opts){
    if(save) WritePrivateProfileStringW(L"s",o.name,std::to_wstring(*o.v).c_str(),ini().c_str());
    else *o.v=std::clamp((int)GetPrivateProfileIntW(L"s",o.name,*o.v,ini().c_str()),o.lo,o.hi);
  }
}

// calculator
const wchar_t* p;
double sum();
double atom(){
  while(*p==L' ')p++;
  if(*p==L'-'){p++;return -atom();}
  if(*p==L'('){p++;double v=sum();if(*p==L')')p++;return v;}
  wchar_t* e; double v=wcstod(p,&e); if(e==p) throw 0; p=e; while(*p==L' ')p++; return v;
}
double prod(){ double v=atom(); while(*p==L'*'||*p==L'/'){ wchar_t op=*p++; double b=atom(); v=op==L'*'?v*b:v/b; } return v; }
double sum(){ double v=prod(); while(*p==L'+'||*p==L'-'){ wchar_t op=*p++; double b=prod(); v=op==L'+'?v+b:v-b; } return v; }
wstring calc(){
  if(expr.empty()) return L"";
  try{ p=expr.c_str(); double v=sum(); if(*p) return L"\u2026"; wchar_t b[64]; swprintf(b,64,L"%.10g",v); return b; }catch(int){ return L"\u2026"; }
}

void chord(std::initializer_list<BYTE> keys){
  for(BYTE key:keys) keybd_event(key,0,0,0);
  for(BYTE key:keys) keybd_event(key,0,KEYEVENTF_KEYUP,0);
}

BOOL CALLBACK findProc(HWND h, LPARAM out){
  if(!IsWindowVisible(h)||!GetWindowTextLengthW(h)) return TRUE;
  DWORD pid; GetWindowThreadProcessId(h,&pid);
  HANDLE pr=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
  wchar_t path[MAX_PATH]=L""; DWORD n=MAX_PATH;
  if(pr){ QueryFullProcessImageNameW(pr,0,path,&n); CloseHandle(pr); }
  if(_wcsicmp(fs::path(path).filename().c_str(),L"claude.exe")) return TRUE;
  *(HWND*)out=h; return FALSE;
}
HWND claude(){ HWND h=nullptr; EnumWindows(findProc,(LPARAM)&h); return h; }

void setClip(UINT fmt,const void* data,size_t n){
  if(!OpenClipboard(win)) return;
  EmptyClipboard();
  HGLOBAL g=GlobalAlloc(GMEM_MOVEABLE,n);
  memcpy(GlobalLock(g),data,n); GlobalUnlock(g);
  SetClipboardData(fmt,g); CloseClipboard();
}

void sendPrompt(){
  HWND c=claude(); if(!c||prompt.empty()) return;
  setClip(CF_UNICODETEXT,prompt.c_str(),(prompt.size()+1)*2);
  if(IsIconic(c)) ShowWindow(c,SW_RESTORE);
  SetForegroundWindow(c); Sleep(350);
  if(GetForegroundWindow()!=c) return; // never paste into the wrong app
  chord({VK_CONTROL,'V'}); Sleep(150); chord({VK_RETURN}); prompt.clear();
}

// shelf: copied text (.txt) and images (.dib) as files, newest first
std::vector<fs::path> shelf(){
  std::vector<fs::path> v;
  for(auto& e:fs::directory_iterator(dir)) if(e.path().extension()!=L".ini") v.push_back(e.path());
  std::sort(v.rbegin(),v.rend()); return v;
}
std::string slurp(const fs::path& f){ std::ifstream in(f,std::ios::binary); return {std::istreambuf_iterator<char>(in),{}}; }
void capture(){
  if(!cfg.clip||GetClipboardOwner()==win) return;
  if(IsClipboardFormatAvailable(RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"))) return;
  if(!OpenClipboard(win)) return;
  UINT fmt=IsClipboardFormatAvailable(CF_UNICODETEXT)?CF_UNICODETEXT:CF_DIB;
  if(HANDLE h=GetClipboardData(fmt)){
    FILETIME t; GetSystemTimeAsFileTime(&t);
    auto name=std::to_wstring(((ULONGLONG)t.dwHighDateTime<<32)|t.dwLowDateTime);
    const char* d=(const char*)GlobalLock(h);
    size_t n=fmt==CF_DIB?GlobalSize(h):wcsnlen((const wchar_t*)d,GlobalSize(h)/2)*2;
    std::ofstream(fs::path(dir)/(name+(fmt==CF_DIB?L".dib":L".txt")),std::ios::binary).write(d,n);
    GlobalUnlock(h);
  }
  CloseClipboard();
  auto v=shelf(); for(size_t i=20;i<v.size();i++) fs::remove(v[i]);
}

IAudioMeterInformation* meter; IAudioEndpointVolume* endVol; float level; int hud=-1; Gdiplus::Bitmap* art; DWORD tint=0xFF232327;
float cw,ch,vw,vh,ca,slide; int tw,th; UINT rate; bool busy;
int dy(){ return int(slide*slide*18); }
void animate(UINT ms){ if(ms!=rate){ rate=ms; SetTimer(win,4,ms,nullptr); } }
bool step(){ // spring towards the target size
  RECT a; SystemParametersInfoW(SPI_GETWORKAREA,0,&a,0);
  vw=(vw+(tw-cw)*.16f)*.68f; cw+=vw; vh=(vh+(th-ch)*.16f)*.68f; ch+=vh;
  float ta=isOpen?250.f:(float)cfg.alpha; ca+=(ta-ca)*.2f;
  bool moving=fabs(tw-cw)>.6f||fabs(th-ch)>.6f||fabs(vw)>.3f||fabs(vh)>.3f||fabs(ta-ca)>1;
  if(!moving){ cw=(float)tw; ch=(float)th; vw=vh=0; ca=ta; }
  int w=std::max(1,(int)std::lround(cw)), h=std::max(1,(int)std::lround(ch));
  int x=cfg.left?a.left+S(8):a.right-w-S(8);
  int y=std::max<int>(a.top,std::min<int>(a.top+(a.bottom-a.top)*cfg.pos/100,a.bottom-h));
  static RECT last{}; RECT now{x,y,w,h};
  if(!EqualRect(&now,&last)){ last=now; int r=S(36);
    SetWindowPos(win,HWND_TOPMOST,x,y,w,h,SWP_NOACTIVATE);
    r=std::min(S(56),std::min(w,h)); SetWindowRgn(win,CreateRoundRectRgn(0,0,w+1,h+1,r,r),TRUE); }
  SetLayeredWindowAttributes(win,0,(BYTE)ca,LWA_ALPHA);
  return moving;
}
void tick(){
  { float pk=0; if(meter) meter->GetPeakValue(&pk); level=std::max(std::sqrt(pk),level*.82f); }
  bool moving=step(); slide*=.82f; if(slide<.03f) slide=0;
  InvalidateRect(win,nullptr,FALSE); UpdateWindow(win);
  if(moving||slide>0||busy) animate(15);
  else if(playing) animate(40);
  else { KillTimer(win,4); rate=0; }
}
ULONGLONG peekUntil,timerEnd; wstring note;
void place(){
  tw=S(cfg.w); th=S(playing?cfg.h*7/5:cfg.h);
  if(!isOpen&&peekUntil){ tw=S(250); th=S(56); }
  if(isOpen){ int hs[]={495,live?514:170,440,370,356,210,380}; tw=S(tab==1&&live?560:340); th=S(hs[tab]); }
  static int last=-9; int state=isOpen?tab:peekUntil?-2:-1;
  if(state!=last){ last=state; slide=1; }
  InvalidateRect(win,nullptr,FALSE); animate(15);
}
void peek(const wstring& m){ hud=-1; note=m; peekUntil=GetTickCount64()+3000; place(); }
void go(int t){ tab=t; place(); }

void text(int x,int y,int w,int h,const wstring& s,UINT f=DT_LEFT,int size=14,COLORREF col=RGB(245,245,247),const wchar_t* face=L"Segoe UI"){
  HFONT font=CreateFontW(-S(size),0,0,0,size>20?600:400,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,face);
  auto old=SelectObject(dc,font); COLORREF prev=SetTextColor(dc,col);
  RECT r{S(x),S(y+dy()),S(x+w),S(y+dy()+h)};
  DrawTextW(dc,s.c_str(),-1,&r,f|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
  SetTextColor(dc,prev); SelectObject(dc,old); DeleteObject(font);
}
void roundPath(Gdiplus::GraphicsPath& p,float x,float y,float w,float h,float d){
  p.AddArc(x,y,d,d,180.f,90.f); p.AddArc(x+w-d,y,d,d,270.f,90.f);
  p.AddArc(x+w-d,y+h-d,d,d,0.f,90.f); p.AddArc(x,y+h-d,d,d,90.f,90.f); p.CloseFigure();
}
void fill(float x,float y,float w,float h,float d,DWORD top,DWORD bot){
  using namespace Gdiplus;
  Graphics g(dc); g.SetSmoothingMode(SmoothingModeAntiAlias); GraphicsPath p; roundPath(p,x,y,w,h,d);
  LinearGradientBrush b(PointF(0,y-1),PointF(0,y+h+1),Color(top),Color(bot)); g.FillPath(&b,&p);
}
std::map<int,float> glow;
void btn(int x,int y,int w,int h,const wstring& s,DWORD top,DWORD bot,std::function<void()> f,bool icon=false,int d=18,std::function<void()> alt={}){
  float& a=glow[x*10000+y];
  POINT m; GetCursorPos(&m); ScreenToClient(win,&m);
  RECT r{S(x),S(y+dy()),S(x+w),S(y+dy()+h)};
  float goal=PtInRect(&r,m)?1.f:0.f; a+=(goal-a)*.25f;
  if(fabs(goal-a)>.02f) busy=true; else a=goal;
  float g=a*S(2), X=r.left-g, Y=r.top-g, W=r.right-r.left+2*g, H=r.bottom-r.top+2*g; // grow on hover
  fill(X,Y,W,H,(float)S(d),top,bot);
  fill(X+2,Y+1,W-4,H*.45f,(float)S(d)*.7f,0x40FFFFFF,0x05FFFFFF); // gloss
  if(a>0) fill(X,Y,W,H,(float)S(d),(DWORD)(a*40)<<24|0xFFFFFF,(DWORD)(a*40)<<24|0xFFFFFF);
  text(x+2,y,w-4,h,s,DT_CENTER,icon?h*2/5:14,RGB(255,255,255),icon?L"Segoe MDL2 Assets":L"Segoe UI");
  btns.push_back({r,f,alt});
}
void bars(float x,float y,float h,int n){
  static const DWORD c[]={0xFFFF375F,0xFFFF9F0A,0xFF30D158,0xFF0A84FF}; double t=GetTickCount64()/1000.0;
  for(int i=0;i<n;i++){ float a=.18f+.82f*level*(.55f+.45f*(float)fabs(sin(t*(5+i*2.1)+i)));
    fill(x+i*S(5),y-h*a/2,(float)S(3),h*a,(float)S(3),c[i%4],c[i%4]); }
}
void backdrop(RECT c){
  using namespace Gdiplus;
  Graphics g(dc); g.SetSmoothingMode(SmoothingModeAntiAlias);
  SolidBrush black(Color(255,0,0,0)); g.FillRectangle(&black,0,0,(int)c.right,(int)c.bottom);
  GraphicsPath p; roundPath(p,.5f,.5f,c.right-1.5f,c.bottom-1.5f,(float)std::min<int>(S(56),std::min(c.right,c.bottom)));
  Pen pen(Color(55,255,255,255),1.2f); g.DrawPath(&pen,&p);
}
struct Item { const wchar_t *name,*glyph; DWORD top,bot; std::function<void()> f; };

std::vector<wstring> drops; HWND lastFg; int cpu,ram; POINT downPt;
void drag(wstring path){
  IShellItem* item; if(FAILED(SHCreateItemFromParsingName(path.c_str(),nullptr,IID_PPV_ARGS(&item)))) return;
  IDataObject* data;
  if(SUCCEEDED(item->BindToHandler(nullptr,BHID_DataObject,IID_PPV_ARGS(&data)))){
    DWORD effect; SHDoDragDrop(win,data,nullptr,DROPEFFECT_COPY|DROPEFFECT_LINK,&effect); data->Release(); }
  item->Release();
}
void initAudio(){
  if(meter){ meter->Release(); meter=nullptr; } if(endVol){ endVol->Release(); endVol=nullptr; }
  IMMDeviceEnumerator* en; if(FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator),nullptr,CLSCTX_ALL,IID_PPV_ARGS(&en)))) return;
  IMMDevice* dev;
  if(SUCCEEDED(en->GetDefaultAudioEndpoint(eRender,eConsole,&dev))){
    dev->Activate(__uuidof(IAudioMeterInformation),CLSCTX_ALL,nullptr,(void**)&meter);
    dev->Activate(__uuidof(IAudioEndpointVolume),CLSCTX_ALL,nullptr,(void**)&endVol); dev->Release(); }
  en->Release();
}
// live activities: volume and charger changes pop the island open
void watch(){
  static float lastVol=-1; static BOOL lastMute; static int lastAc=-1,n;
  if(++n%30==0) initAudio(); // follow a change of output device
  float v; BOOL mute;
  if(endVol&&SUCCEEDED(endVol->GetMasterVolumeLevelScalar(&v))&&SUCCEEDED(endVol->GetMute(&mute))){
    if(lastVol>=0&&(fabs(v-lastVol)>.005f||mute!=lastMute)&&!isOpen){
      hud=mute?0:(int)std::lround(v*100); peekUntil=GetTickCount64()+1800; place(); }
    lastVol=v; lastMute=mute; }
  SYSTEM_POWER_STATUS ps;
  if(GetSystemPowerStatus(&ps)){
    if(lastAc>=0&&ps.ACLineStatus!=lastAc&&!isOpen) peek(ps.ACLineStatus==1?L"\u26A1 Charging "+std::to_wstring(ps.BatteryLifePercent)+L"%":wstring(L"On battery"));
    lastAc=ps.ACLineStatus; }
}
void loadArt(){
  using namespace winrt::Windows::Storage::Streams;
  delete art; art=nullptr; tint=0xFF232327;
  try{
    if(!media) return; auto session=media.GetCurrentSession(); if(!session) return;
    auto thumbRef=session.TryGetMediaPropertiesAsync().get().Thumbnail(); if(!thumbRef) return;
    auto in=thumbRef.OpenReadAsync().get(); Buffer buf((uint32_t)in.Size());
    auto got=in.ReadAsync(buf,buf.Capacity(),InputStreamOptions::None).get();
    IStream* st=SHCreateMemStream(got.data(),got.Length()); if(!st) return;
    { Gdiplus::Bitmap full(st); art=new Gdiplus::Bitmap(96,96); Gdiplus::Graphics g(art); g.DrawImage(&full,0,0,96,96); }
    st->Release();
    Gdiplus::Bitmap one(1,1); Gdiplus::Graphics g(&one); g.DrawImage(art,0,0,1,1);
    Gdiplus::Color c; one.GetPixel(0,0,&c);
    tint=0xFF000000|(c.GetR()/2)<<16|(c.GetG()/2)<<8|(c.GetB()/2);
  }catch(...){}
}
void drawArt(int x,int y,int d,int radius){
  Gdiplus::Graphics g(dc); Gdiplus::GraphicsPath p;
  roundPath(p,(float)S(x),(float)S(y+dy()),(float)S(d),(float)S(d),(float)S(radius*2));
  g.SetClip(&p); g.DrawImage(art,S(x),S(y+dy()),S(d),S(d));
}
void aura(RECT c){ // glowing rim that pulses with the sound
  using namespace Gdiplus;
  Graphics g(dc); g.SetSmoothingMode(SmoothingModeAntiAlias); GraphicsPath p;
  roundPath(p,1.5f,1.5f,c.right-4.f,c.bottom-4.f,(float)std::min<int>(S(56),std::min(c.right,c.bottom)));
  LinearGradientBrush b(RectF(0,0,(float)c.right,(float)c.bottom),Color(255,255,55,95),Color(255,10,132,255),(float)fmod(GetTickCount64()/12.0,360.0));
  Pen pen(&b,1.5f+level*S(4)); g.DrawPath(&pen,&p);
}
void pickColour(){
  KillTimer(win,5);
  POINT m; GetCursorPos(&m); HDC sc=GetDC(nullptr); COLORREF c=GetPixel(sc,m.x,m.y); ReleaseDC(nullptr,sc);
  wchar_t hex[8]; swprintf(hex,8,L"#%02X%02X%02X",GetRValue(c),GetGValue(c),GetBValue(c));
  setClip(CF_UNICODETEXT,hex,sizeof hex); peek(wstring(hex)+L" copied");
}
void draw(){
  ULONGLONG now=GetTickCount64(); int left=timerEnd>now?(int)((timerEnd-now+999)/1000):0;
  wchar_t clock[16]; swprintf(clock,16,L"%d:%02d",left/60,left%60);
  if(!isOpen){
    RECT c; GetClientRect(win,&c);
    if(peekUntil){ if(hud>=0){
        text(16,8,32,40,L"\uE767",DT_CENTER,18,RGB(255,255,255),L"Segoe MDL2 Assets");
        fill((float)S(56),(float)S(25),(float)S(140),(float)S(6),(float)S(6),0xFF3A3A3F,0xFF3A3A3F);
        if(hud) fill((float)S(56),(float)S(25),(float)S(6+hud*134/100),(float)S(6),(float)S(6),0xFF64D2FF,0xFF0A84FF);
        text(200,8,38,40,std::to_wstring(hud),DT_RIGHT); }
      else { if(art&&note==song) drawArt(10,10,36,12); else btn(10,10,36,36,L"\uE8D6",0xFFFF375F,0xFFBF5AF2,[]{},true,36); text(56,8,180,40,note); } }
    else if(left) text(0,int(c.bottom/k)/2-10,cfg.w,20,std::to_wstring((left+59)/60)+L"m",DT_CENTER,12,RGB(255,159,10));
    else if(playing){ if(art) drawArt((cfg.w-26)/2,12,26,9); bars(c.right/2.f-S(9),c.bottom/2.f+(art?S(14):0),(float)S(24),4); }
    else { DWORD dot[]={0xFFFF375F,0xFF30D158,0xFF0A84FF};
      for(int i=0;i<3;i++) fill(c.right/2.f-S(3),c.bottom/2.f+S(i*12-15),(float)S(6),(float)S(6),(float)S(6),dot[i],dot[i]); }
    return;
  }
  if(tab==0){
    SYSTEMTIME t; GetLocalTime(&t); SYSTEM_POWER_STATUS ps; GetSystemPowerStatus(&ps);
    wchar_t b[32]; swprintf(b,32,L"%02d:%02d",t.wHour,t.wMinute); text(22,12,160,36,b,DT_LEFT,30);
    wchar_t d[64]; GetDateFormatW(LOCALE_USER_DEFAULT,0,&t,L"dddd, d MMMM",d,64); text(22,46,150,18,d,DT_LEFT,12,RGB(150,150,160));
    text(172,46,146,18,L"CPU "+std::to_wstring(cpu)+L"%  RAM "+std::to_wstring(ram)+L"%",DT_RIGHT,12,RGB(100,210,255));
    if(ps.BatteryLifePercent<=100) text(220,18,98,24,std::to_wstring(ps.BatteryLifePercent)+(ps.ACLineStatus==1?L"% \u26A1":L"%"),DT_RIGHT,14,RGB(48,209,88));
    fill((float)S(12),(float)S(72+dy()),(float)S(316),(float)S(102),(float)S(32),tint,0xFF161619); if(art) drawArt(24,78,32,9);
    text(art?64:26,82,art?226:262,24,song.empty()?L"Nothing playing":song); bars((float)S(298),(float)S(92+dy()),(float)S(18),4);
    auto ctl=[](int cmd){ try{ if(!media) return; auto s=media.GetCurrentSession(); if(!s) return;
      if(cmd<0) s.TrySkipPreviousAsync(); else if(cmd>0) s.TrySkipNextAsync(); else s.TryTogglePlayPauseAsync(); }catch(...){} };
    const DWORD grey=0xFF3A3A3F, dim=0xFF2A2A2E;
    btn(28,118,40,40,L"\uE993",grey,dim,[]{chord({VK_VOLUME_DOWN});},true,40);
    btn(86,118,40,40,L"\uE892",grey,dim,[=]{ctl(-1);},true,40);
    btn(146,114,48,48,playing?L"\uE769":L"\uE768",0xFFFF375F,0xFFD01F4A,[=]{ctl(0);},true,48);
    btn(214,118,40,40,L"\uE893",grey,dim,[=]{ctl(1);},true,40);
    btn(272,118,40,40,L"\uE995",grey,dim,[]{chord({VK_VOLUME_UP});},true,40);
    Item items[]={
      {L"Claude",L"\uE8BD",0xFFFFAA70,0xFFD9652B,[]{go(1);}},
      {L"Shelf",L"\uE77F",0xFF64D2FF,0xFF0A6CFF,[]{go(2);}},
      {L"Calc",L"\uE8EF",0xFF5DE27A,0xFF1E9E43,[]{go(3);}},
      {L"Timer",L"\uE916",0xFFFFC53D,0xFFFF7A00,[]{go(5);}},
      {L"Snip",L"\uE8C6",0xFF63E6E2,0xFF0A9396,[]{chord({VK_LWIN,VK_SHIFT,'S'});}},
      {L"Files",L"\uE8B7",0xFFFFE066,0xFFD4A000,[]{ShellExecuteW(nullptr,L"open",L"shell:Downloads",nullptr,nullptr,SW_SHOW);}},
      {awake?L"Awake \u2713":L"Awake",L"\uE706",0xFFFF7EB6,0xFFD6336C,[]{awake=!awake; SetThreadExecutionState(awake?ES_CONTINUOUS|ES_DISPLAY_REQUIRED|ES_SYSTEM_REQUIRED:ES_CONTINUOUS);}},
      {L"Lock",L"\uE72E",0xFFFF6961,0xFFC1121F,[]{LockWorkStation();}},
      {L"Desk left",L"\uE72B",0xFFC792FF,0xFF7B2FF7,[]{chord({VK_CONTROL,VK_LWIN,VK_LEFT});}},
      {L"Desk right",L"\uE72A",0xFFC792FF,0xFF7B2FF7,[]{chord({VK_CONTROL,VK_LWIN,VK_RIGHT});}},
      {L"Mute",L"\uE74F",0xFF8E9AAF,0xFF4A5568,[]{chord({VK_VOLUME_MUTE});}},
      {L"Settings",L"\uE713",0xFFAEAEB2,0xFF5A5A5F,[]{go(4);}},
      {L"Drop",L"\uE896",0xFF7D7AFF,0xFF3634A3,[]{go(6);}},
      {L"Colour",L"\uE790",0xFFFF6FD8,0xFF3813C2,[]{isOpen=false; peek(L"Point at a colour\u2026"); SetTimer(win,5,3000,nullptr);}},
      {L"Pin",L"\uE718",0xFF40C8E0,0xFF0071A4,[]{ if(!lastFg) return; bool top=GetWindowLongW(lastFg,GWL_EXSTYLE)&WS_EX_TOPMOST;
        SetWindowPos(lastFg,top?HWND_NOTOPMOST:HWND_TOPMOST,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
        isOpen=false; peek(top?L"Unpinned":L"Pinned on top"); }},
      {L"Emoji",L"\uE76E",0xFFFFD60A,0xFFFF9500,[]{ SetForegroundWindow(lastFg); chord({VK_LWIN,VK_OEM_PERIOD}); }}};
    for(int i=0;i<16;i++){ int x=24+i%4*80, y=186+i/4*76;
      btn(x,y,52,52,items[i].glyph,items[i].top,items[i].bot,items[i].f,true,28);
      text(x-14,y+55,80,16,items[i].name,DT_CENTER,11,RGB(190,190,198)); }
    return;
  }
  const wchar_t* titles[]={L"",L"Claude",L"Shelf",L"Calculator",L"Settings",L"Timer",L"Edge Drop"};
  btn(14,14,32,32,L"\uE72B",0xFF3A3A3F,0xFF2A2A2E,[]{go(0);},true,32); text(56,14,250,32,titles[tab],DT_LEFT,18);
  const DWORD g1=0xFF2C2C30, g2=0xFF1F1F22, o1=0xFFFF9F0A, o2=0xFFE07B00;
  if(tab==1){
    text(20,56,300,20,claude()?L"Type, then press Enter":L"Open the Claude desktop window first",DT_LEFT,12,RGB(150,150,160));
    btn(16,80,242,36,prompt.empty()?L"Ask Claude\u2026":prompt,g1,g2,sendPrompt);
    btn(266,80,58,36,L"\uE724",0xFFFFAA70,0xFFD9652B,sendPrompt,true);
    btn(16,124,308,30,live?L"Hide live view":L"Show live view",g1,g2,[]{live=!live; place();});
  }
  if(tab==2){
    int y=56;
    for(auto& f:shelf()){
      if(y>400) break;
      auto data=slurp(f); bool img=f.extension()==L".dib";
      wstring label=img?L"\U0001F5BC Image":wstring((const wchar_t*)data.data(),data.size()/2);
      for(auto& ch:label) if(ch<32) ch=L' ';
      btn(16,y,308,30,label,g1,g2,[=]{ auto d=slurp(f); if(!img) d.append(2,'\0'); setClip(img?CF_DIB:CF_UNICODETEXT,d.data(),d.size()); peek(L"Copied"); isOpen=false; place(); },false,18,[=]{fs::remove(f);});
      y+=34;
    }
    if(y==56) text(20,60,300,24,L"Copy something and it lands here");
  }
  if(tab==3){
    text(20,54,300,24,expr,DT_RIGHT,16,RGB(150,150,160)); text(20,80,300,40,calc(),DT_RIGHT,30);
    const wchar_t* keys=L"C()/789*456-123+0.<=";
    for(int i=0;i<20;i++){ wchar_t c=keys[i]; bool op=i%4==3;
      btn(18+i%4*78,128+i/4*46,70,40,c==L'<'?wstring(L"\u232B"):wstring(1,c),op?o1:g1,op?o2:g2,[=]{
        if(c==L'C') expr.clear(); else if(c==L'<'){ if(!expr.empty()) expr.pop_back(); }
        else if(c==L'='){ auto r=calc(); if(r!=L"\u2026") expr=r; } else expr+=c; },false,22); }
  }
  if(tab==4){
    int y=56;
    for(auto& o:opts){
      text(20,y,170,28,o.name); text(226,y,56,28,std::to_wstring(*o.v),DT_CENTER);
      auto set=[&o](int d){ *o.v=std::clamp(*o.v+d*o.step,o.lo,o.hi); settings(true); place(); };
      btn(190,y,30,28,L"\u2212",g1,g2,[=]{set(-1);}); btn(290,y,30,28,L"+",g1,g2,[=]{set(1);});
      y+=32;
    }
    btn(16,y+2,308,30,L"Quit",0xFFFF6961,0xFFC1121F,[]{DestroyWindow(win);});
  }
  if(tab==6){
    if(drops.empty()) text(20,60,300,24,L"Drag files onto the notch to park them");
    for(size_t i=0;i<drops.size();i++){
      wstring path=drops[i];
      btn(16,56+(int)i*34,308,30,fs::path(path).filename().wstring(),0xFF2C2C30,0xFF1F1F22,
        [=]{ShellExecuteW(nullptr,L"open",path.c_str(),nullptr,nullptr,SW_SHOW);},false,18,
        [=]{drops.erase(std::remove(drops.begin(),drops.end(),path),drops.end());});
    }
    if(!drops.empty()) btn(16,338,308,30,L"Clear all",0xFFFF6961,0xFFC1121F,[]{drops.clear();});
  }
  if(tab==5){
    text(20,52,300,64,clock,DT_CENTER,50,RGB(255,159,10));
    int mins[]={1,5,25};
    for(int i=0;i<3;i++){ int n=mins[i]; btn(18+i*104,122,96,34,std::to_wstring(n)+L" min",o1,o2,[=]{timerEnd=GetTickCount64()+n*60000ULL; InvalidateRect(win,nullptr,FALSE);}); }
    btn(18,164,304,32,L"Stop",g1,g2,[]{timerEnd=0; InvalidateRect(win,nullptr,FALSE);});
  }
}

void paint(){
  PAINTSTRUCT ps; HDC screen=BeginPaint(win,&ps); RECT c; GetClientRect(win,&c);
  dc=CreateCompatibleDC(screen); HBITMAP bmp=CreateCompatibleBitmap(screen,c.right,c.bottom);
  auto old=SelectObject(dc,bmp);
  backdrop(c);
  HFONT font=CreateFontW(-S(14),0,0,0,400,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
  auto oldFont=SelectObject(dc,font); SetBkMode(dc,TRANSPARENT); SetTextColor(dc,RGB(245,245,247));
  busy=false; btns.clear(); draw(); if(playing) aura(c);
  BitBlt(screen,0,0,c.right,c.bottom,dc,0,0,SRCCOPY);
  SelectObject(dc,oldFont); DeleteObject(font); SelectObject(dc,old); DeleteObject(bmp); DeleteDC(dc); EndPaint(win,&ps);
  // live view is composed by Windows (DWM), so it costs almost nothing
  HWND want=isOpen&&tab==1&&live?claude():nullptr;
  if(want!=liveSrc){
    if(thumb){ DwmUnregisterThumbnail(thumb); thumb=nullptr; }
    liveSrc=want;
    if(want){ if(IsIconic(want)) ShowWindow(want,SW_SHOWNOACTIVATE); DwmRegisterThumbnail(win,want,&thumb); }
  }
  if(thumb){
    liveRect={S(10),S(164),S(550),S(504)};
    DWM_THUMBNAIL_PROPERTIES pr{}; pr.dwFlags=DWM_TNP_RECTDESTINATION|DWM_TNP_VISIBLE; pr.rcDestination=liveRect; pr.fVisible=TRUE;
    DwmUpdateThumbnailProperties(thumb,&pr);
  }
}

void refresh(){
  static ULONGLONG lastIdle,lastTotal; FILETIME fi,fk,fu; GetSystemTimes(&fi,&fk,&fu);
  auto num=[](FILETIME t){ return ((ULONGLONG)t.dwHighDateTime<<32)|t.dwLowDateTime; };
  ULONGLONG idle=num(fi), total=num(fk)+num(fu);
  if(total>lastTotal) cpu=int(100-(idle-lastIdle)*100/(total-lastTotal));
  lastIdle=idle; lastTotal=total;
  MEMORYSTATUSEX mem{sizeof mem}; GlobalMemoryStatusEx(&mem); ram=mem.dwMemoryLoad;
  if(GetForegroundWindow()&&GetForegroundWindow()!=win) lastFg=GetForegroundWindow();
  bool was=playing; playing=false; song.clear();
  try{ if(media) if(auto s=media.GetCurrentSession()){
    playing=s.GetPlaybackInfo().PlaybackStatus()==GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
    auto m=s.TryGetMediaPropertiesAsync().get();
    song=wstring(m.Title())+L"  "+wstring(m.Artist());
  }}catch(...){}
  static wstring prev; static int tries;
  if(song!=prev){ prev=song; tries=3; if(!isOpen&&!song.empty()){ loadArt(); peek(song); } }
  if(tries>0){ tries--; loadArt(); }
  ULONGLONG now=GetTickCount64();
  if(timerEnd&&now>=timerEnd){ timerEnd=0; MessageBeep(MB_ICONASTERISK); tab=5; isOpen=true; place(); }
  if(peekUntil&&now>=peekUntil){ peekUntil=0; place(); }
  if(playing&&!rate) animate(40);
  if(!isOpen&&was!=playing) place(); else InvalidateRect(win,nullptr,FALSE);
}

LRESULT CALLBACK proc(HWND h,UINT msg,WPARAM w,LPARAM l){
  POINT pt{GET_X_LPARAM(l),GET_Y_LPARAM(l)};
  switch(msg){
  case WM_PAINT: paint(); return 0;
  case WM_ERASEBKGND: return 1;
  case WM_CLIPBOARDUPDATE: capture(); InvalidateRect(h,nullptr,FALSE); return 0;
  case WM_MOUSEMOVE:{
    if(isOpen&&tab==6&&(w&MK_LBUTTON)&&(abs(pt.x-downPt.x)>S(5)||abs(pt.y-downPt.y)>S(5))){
      int i=int((downPt.y/k-56)/34);
      if(downPt.y>=S(56)&&i<(int)drops.size()) drag(drops[i]);
      return 0; }
    TRACKMOUSEEVENT t{sizeof t,TME_LEAVE,h,0}; TrackMouseEvent(&t);
    KillTimer(h,2); animate(15); if(!isOpen) SetTimer(h,1,cfg.open,nullptr); return 0; }
  case WM_MOUSELEAVE: animate(15); KillTimer(h,1); SetTimer(h,2,cfg.close,nullptr); return 0;
  case WM_TIMER:
    if(w==3){ refresh(); return 0; }
    if(w==4){ tick(); return 0; }
    if(w==5){ pickColour(); return 0; }
    if(w==6){ watch(); return 0; }
    KillTimer(h,w); isOpen=w==1; peekUntil=0; place(); return 0;
  case WM_LBUTTONUP: case WM_RBUTTONUP:{
    if(thumb&&PtInRect(&liveRect,pt)){ // replay the click in the real window
      HWND c=liveSrc; RECT r; DwmGetWindowAttribute(c,DWMWA_EXTENDED_FRAME_BOUNDS,&r,sizeof r);
      // thumbnail keeps aspect ratio and is centred
      double sw=r.right-r.left, sh=r.bottom-r.top, bw=liveRect.right-liveRect.left, bh=liveRect.bottom-liveRect.top, z=std::min(bw/sw,bh/sh);
      double x=(pt.x-liveRect.left-(bw-sw*z)/2)/z, y=(pt.y-liveRect.top-(bh-sh*z)/2)/z;
      if(x<0||y<0||x>sw||y>sh) return 0;
      SetForegroundWindow(c); Sleep(200);
      if(GetForegroundWindow()==c){ SetCursorPos(r.left+(int)x,r.top+(int)y); mouse_event(MOUSEEVENTF_LEFTDOWN,0,0,0,0); mouse_event(MOUSEEVENTF_LEFTUP,0,0,0,0); }
      return 0;
    }
    SetForegroundWindow(h);
    for(auto& b:btns) if(PtInRect(&b.r,pt)){ auto f=msg==WM_LBUTTONUP?b.click:b.alt; if(f) f(); break; }
    InvalidateRect(h,nullptr,FALSE); return 0; }
  case WM_CHAR:{
    if(tab!=1&&tab!=3) return 0;
    wstring& s=tab==1?prompt:expr;
    if(w==8){ if(!s.empty()) s.pop_back(); }
    else if(w==13){ if(tab==1) sendPrompt(); }
    else if(w==22){ if(OpenClipboard(h)){ if(HANDLE g=GetClipboardData(CF_UNICODETEXT)){ s+=(const wchar_t*)GlobalLock(g); GlobalUnlock(g);} CloseClipboard(); } }
    else if(w>=32) s+=(wchar_t)w;
    InvalidateRect(h,nullptr,FALSE); return 0; }
  case WM_LBUTTONDOWN: downPt=pt; return 0;
  case WM_DROPFILES:{
    HDROP d=(HDROP)w; UINT n=DragQueryFileW(d,0xFFFFFFFF,nullptr,0);
    for(UINT i=0;i<n;i++){ wchar_t file[MAX_PATH]; DragQueryFileW(d,i,file,MAX_PATH);
      if(std::find(drops.begin(),drops.end(),wstring(file))==drops.end()) drops.insert(drops.begin(),file); }
    DragFinish(d); if(drops.size()>8) drops.resize(8);
    if(isOpen) go(6); else { tab=6; peek(L"Added to Edge Drop"); }
    return 0; }
  case WM_DESTROY: PostQuitMessage(0); return 0;
  }
  return DefWindowProcW(h,msg,w,l);
}

int WINAPI wWinMain(HINSTANCE inst,HINSTANCE,PWSTR,int){
  SetProcessDPIAware();
  HDC s=GetDC(nullptr); k=GetDeviceCaps(s,LOGPIXELSX)/96.f; ReleaseDC(nullptr,s);
  winrt::init_apartment(winrt::apartment_type::single_threaded); OleInitialize(nullptr);
  ULONG_PTR token; Gdiplus::GdiplusStartupInput gin; Gdiplus::GdiplusStartup(&token,&gin,nullptr);
  wchar_t app[MAX_PATH]; SHGetFolderPathW(nullptr,CSIDL_APPDATA,nullptr,0,app);
  dir=wstring(app)+L"\\SideNotch"; fs::create_directories(dir); settings(false);
  try{ media=GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get(); }catch(...){}
  WNDCLASSW wc{}; wc.lpfnWndProc=proc; wc.hInstance=inst; wc.lpszClassName=L"SideNotch"; wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
  RegisterClassW(&wc);
  win=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_LAYERED,wc.lpszClassName,L"SideNotch",WS_POPUP,0,0,1,1,nullptr,nullptr,inst,nullptr);
  place(); ShowWindow(win,SW_SHOWNOACTIVATE);
  AddClipboardFormatListener(win); DragAcceptFiles(win,TRUE); initAudio(); SetTimer(win,6,150,nullptr); SetTimer(win,3,1000,nullptr);
  MSG m; while(GetMessageW(&m,nullptr,0,0)){ TranslateMessage(&m); DispatchMessageW(&m); }
  return 0;
}
