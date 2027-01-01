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
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>
using namespace winrt::Windows::Media::Control;
namespace fs = std::filesystem;
using std::wstring;

struct { int left=0, w=26, h=130, pos=40, open=200, close=600, alpha=245, clip=1, accent=0; } cfg;
struct Opt { const wchar_t* name; int* v; int step, lo, hi; };
Opt opts[] = {{L"Left side",&cfg.left,1,0,1},{L"Width",&cfg.w,4,14,60},{L"Height",&cfg.h,20,60,300},{L"Position %",&cfg.pos,10,0,90},
 {L"Open delay ms",&cfg.open,100,10,1500},{L"Close delay ms",&cfg.close,200,100,3000},{L"Opacity",&cfg.alpha,15,80,255},{L"Save clipboard",&cfg.clip,1,0,1},{L"Accent colour",&cfg.accent,1,0,3}};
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
  int x=cfg.left?a.left:a.right-w;
  int y=std::max<int>(a.top,std::min<int>(a.top+(a.bottom-a.top)*cfg.pos/100,a.bottom-h));
  static RECT last{}; RECT now{x,y,w,h};
  if(!EqualRect(&now,&last)){ last=now; int r=S(36);
    SetWindowPos(win,HWND_TOPMOST,x,y,w,h,SWP_NOACTIVATE);
    SetWindowRgn(win,CreateRoundRectRgn(cfg.left?-r:0,0,cfg.left?w+1:w+r,h+1,r,r),TRUE); }
  SetLayeredWindowAttributes(win,0,(BYTE)ca,LWA_ALPHA);
  return moving;
}
void tick(){
  bool moving=step(); slide*=.82f; if(slide<.03f) slide=0;
  InvalidateRect(win,nullptr,FALSE); UpdateWindow(win);
  if(moving||slide>0||busy) animate(15);
  else if(playing) animate(40);
  else { KillTimer(win,4); rate=0; }
}
void place(){
  tw=S(cfg.w); th=S(playing?cfg.h*7/5:cfg.h);
  if(isOpen){ tw=S(tab==1&&live?560:340); th=S(tab==0?190:tab==1?(live?580:240):tab==2?520:tab==3?240:515); }
  static int last=-1; int state=isOpen?tab+1:0;
  if(state!=last){ last=state; slide=1; }
  InvalidateRect(win,nullptr,FALSE); animate(15);
}

void text(int x,int y,int w,int h,const wstring& s,UINT f=DT_LEFT){
  RECT r{S(x),S(y+dy()),S(x+w),S(y+dy()+h)};
  DrawTextW(dc,s.c_str(),-1,&r,f|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
}
Gdiplus::Color accent(int alpha=255){
  static const COLORREF c[]={RGB(10,132,255),RGB(191,90,242),RGB(48,209,88),RGB(255,159,10)};
  COLORREF v=c[cfg.accent]; return Gdiplus::Color(alpha,GetRValue(v),GetGValue(v),GetBValue(v));
}
void roundPath(Gdiplus::GraphicsPath& p,float x,float y,float w,float h,float d){
  p.AddArc(x,y,d,d,180.f,90.f); p.AddArc(x+w-d,y,d,d,270.f,90.f);
  p.AddArc(x+w-d,y+h-d,d,d,0.f,90.f); p.AddArc(x,y+h-d,d,d,90.f,90.f); p.CloseFigure();
}
void bars(float x,float y,float h,int n){
  Gdiplus::Graphics g(dc); Gdiplus::SolidBrush b(accent()); double t=GetTickCount64()/1000.0;
  for(int i=0;i<n;i++){ float a=playing?.25f+.75f*(float)fabs(sin(t*(4+i*1.7)+i)):.2f;
    g.FillRectangle(&b,x+i*S(5),y-h*a/2,(float)S(3),h*a); }
  if(playing) busy=busy||isOpen&&slide>0;
}
void pill(RECT c){
  if(playing){ bars(c.right/2.f-S(6),c.bottom/2.f,(float)S(22),3); return; }
  Gdiplus::Graphics g(dc); g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
  Gdiplus::GraphicsPath p; roundPath(p,c.right/2.f-S(2),c.bottom/2.f-S(16),(float)S(4),(float)S(32),(float)S(4));
  Gdiplus::SolidBrush b(accent(220)); g.FillPath(&b,&p);
}
void backdrop(RECT c){
  using namespace Gdiplus;
  Graphics g(dc); g.SetSmoothingMode(SmoothingModeAntiAlias);
  LinearGradientBrush bg(Point(0,0),Point(c.right+1,c.bottom+1),Color(255,34,34,44),Color(255,8,8,12));
  g.FillRectangle(&bg,0,0,(int)c.right,(int)c.bottom);
  LinearGradientBrush top(Point(0,0),Point(0,S(70)),accent(55),accent(0));
  g.FillRectangle(&top,0,0,(int)c.right,S(69));
  float d=(float)S(36); GraphicsPath p;
  roundPath(p,cfg.left?-d:.5f,.5f,c.right+d-1,c.bottom-1.5f,d);
  Pen pen(Color(70,255,255,255),1.2f); g.DrawPath(&pen,&p);
}
std::map<int,float> glow;
void button(int x,int y,int w,int h,const wstring& s,std::function<void()> f,std::function<void()> alt={},bool active=false){
  using namespace Gdiplus;
  float& a=glow[x*10000+y]; y+=dy();
  POINT m; GetCursorPos(&m); ScreenToClient(win,&m);
  RECT r{S(x),S(y),S(x+w),S(y+h)};
  float goal=PtInRect(&r,m)?1.f:0.f; a+=(goal-a)*.25f;
  if(fabs(goal-a)>.02f) busy=true; else a=goal;
  RECT v=r; OffsetRect(&v,0,-(int)(a*S(2))); // lift on hover
  float mix=active?1.f:a*.6f; Color ac=accent();
  auto blend=[&](int from,int to){ return BYTE(from+(to-from)*mix); };
  {
    Graphics g(dc); g.SetSmoothingMode(SmoothingModeAntiAlias); GraphicsPath p;
    roundPath(p,(float)v.left,(float)v.top,(float)(v.right-v.left-1),(float)(v.bottom-v.top-1),(float)S(18));
    LinearGradientBrush fill(Point(0,v.top-1),Point(0,v.bottom+1),
      Color(255,blend(68,ac.GetR()),blend(68,ac.GetG()),blend(80,ac.GetB())),
      Color(255,blend(34,ac.GetR()/2),blend(34,ac.GetG()/2),blend(42,ac.GetB()/2)));
    g.FillPath(&fill,&p); Pen pen(Color(BYTE(50+a*90),255,255,255),1.f); g.DrawPath(&pen,&p);
  }
  InflateRect(&v,-S(6),0);
  DrawTextW(dc,s.c_str(),-1,&v,DT_CENTER|DT_VCENTER|DT_SINGLELINE|DT_END_ELLIPSIS|DT_NOPREFIX);
  btns.push_back({r,f,alt});
}

void draw(){
  if(!isOpen){ RECT c; GetClientRect(win,&c); pill(c); return; }
  SYSTEMTIME t; GetLocalTime(&t); SYSTEM_POWER_STATUS ps; GetSystemPowerStatus(&ps);
  wchar_t b[64]; swprintf(b,64,L"%02d:%02d   %d/%d",t.wHour,t.wMinute,t.wDay,t.wMonth);
  text(16,8,200,24,b);
  if(ps.BatteryLifePercent<=100) text(230,8,94,24,std::to_wstring(ps.BatteryLifePercent)+L"%",DT_RIGHT);
  text(16,36,278,24,song.empty()?L"Nothing playing":song); bars((float)S(304),(float)S(48+dy()),(float)S(18),4);
  auto ctl=[](int cmd){ try{ if(!media) return; auto s=media.GetCurrentSession(); if(!s) return;
    if(cmd<0) s.TrySkipPreviousAsync(); else if(cmd>0) s.TrySkipNextAsync(); else s.TryTogglePlayPauseAsync(); }catch(...){} };
  button(16,64,98,34,L"\u23EE",[=]{ctl(-1);}); button(121,64,98,34,L"\u23EF",[=]{ctl(0);}); button(226,64,98,34,L"\u23ED",[=]{ctl(1);});
  const wchar_t* names[]={L"\u2726 Claude",L"Shelf",L"Calc",L"\u2699"};
  for(int i=0;i<4;i++) button(16+i*78,104,74,32,names[i],[=]{tab=tab==i+1?0:i+1; place();},{},tab==i+1);
  button(16,144,98,32,L"\u25C0 Desktop",[]{chord({VK_CONTROL,VK_LWIN,VK_LEFT});});
  button(121,144,98,32,awake?L"Awake \u2713":L"Keep awake",[]{awake=!awake; SetThreadExecutionState(awake?ES_CONTINUOUS|ES_DISPLAY_REQUIRED|ES_SYSTEM_REQUIRED:ES_CONTINUOUS);});
  button(226,144,98,32,L"Desktop \u25B6",[]{chord({VK_CONTROL,VK_LWIN,VK_RIGHT});});
  if(tab==1){
    text(16,184,308,20,claude()?L"Type, then press Enter":L"Open the Claude desktop window first");
    button(16,206,200,30,prompt.empty()?L"\u2026":prompt,sendPrompt);
    button(222,206,102,30,live?L"Hide view":L"Live view",[]{live=!live; place();});
  }
  if(tab==2){
    int y=184;
    for(auto& f:shelf()){
      if(y>480) break;
      auto data=slurp(f); bool img=f.extension()==L".dib";
      wstring label=img?L"\U0001F5BC Image":wstring((const wchar_t*)data.data(),data.size()/2);
      for(auto& ch:label) if(ch<32) ch=L' ';
      button(16,y,308,28,label,[=]{ auto d=slurp(f); if(!img) d.append(2,'\0'); setClip(img?CF_DIB:CF_UNICODETEXT,d.data(),d.size()); },[=]{fs::remove(f);});
      y+=32;
    }
  }
  if(tab==3){ text(16,184,308,24,expr.empty()?L"Type a sum":expr,DT_RIGHT); text(16,208,308,28,calc(),DT_RIGHT); }
  if(tab==4){
    int y=184;
    for(auto& o:opts){
      text(16,y,170,28,o.name); text(226,y,56,28,std::to_wstring(*o.v),DT_CENTER);
      auto set=[&o](int d){ *o.v=std::clamp(*o.v+d*o.step,o.lo,o.hi); settings(true); place(); };
      button(188,y,34,28,L"\u2212",[=]{set(-1);}); button(288,y,34,28,L"+",[=]{set(1);});
      y+=32;
    }
    button(16,y+4,308,28,L"Quit",[]{DestroyWindow(win);});
  }
}

void paint(){
  PAINTSTRUCT ps; HDC screen=BeginPaint(win,&ps); RECT c; GetClientRect(win,&c);
  dc=CreateCompatibleDC(screen); HBITMAP bmp=CreateCompatibleBitmap(screen,c.right,c.bottom);
  auto old=SelectObject(dc,bmp);
  backdrop(c);
  HFONT font=CreateFontW(-S(14),0,0,0,400,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
  auto oldFont=SelectObject(dc,font); SetBkMode(dc,TRANSPARENT); SetTextColor(dc,RGB(245,245,247));
  busy=false; btns.clear(); draw();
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
    liveRect={S(10),S(246),S(550),S(570)};
    DWM_THUMBNAIL_PROPERTIES pr{}; pr.dwFlags=DWM_TNP_RECTDESTINATION|DWM_TNP_VISIBLE; pr.rcDestination=liveRect; pr.fVisible=TRUE;
    DwmUpdateThumbnailProperties(thumb,&pr);
  }
}

void refresh(){
  bool was=playing; playing=false; song.clear();
  try{ if(media) if(auto s=media.GetCurrentSession()){
    playing=s.GetPlaybackInfo().PlaybackStatus()==GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing;
    auto m=s.TryGetMediaPropertiesAsync().get();
    song=wstring(m.Title())+L"  "+wstring(m.Artist());
  }}catch(...){}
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
    TRACKMOUSEEVENT t{sizeof t,TME_LEAVE,h,0}; TrackMouseEvent(&t);
    KillTimer(h,2); animate(15); if(!isOpen) SetTimer(h,1,cfg.open,nullptr); return 0; }
  case WM_MOUSELEAVE: animate(15); KillTimer(h,1); SetTimer(h,2,cfg.close,nullptr); return 0;
  case WM_TIMER:
    if(w==3){ refresh(); return 0; }
    if(w==4){ tick(); return 0; }
    KillTimer(h,w); isOpen=w==1; place(); return 0;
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
  case WM_DESTROY: PostQuitMessage(0); return 0;
  }
  return DefWindowProcW(h,msg,w,l);
}

int WINAPI wWinMain(HINSTANCE inst,HINSTANCE,PWSTR,int){
  SetProcessDPIAware();
  HDC s=GetDC(nullptr); k=GetDeviceCaps(s,LOGPIXELSX)/96.f; ReleaseDC(nullptr,s);
  winrt::init_apartment();
  ULONG_PTR token; Gdiplus::GdiplusStartupInput gin; Gdiplus::GdiplusStartup(&token,&gin,nullptr);
  wchar_t app[MAX_PATH]; SHGetFolderPathW(nullptr,CSIDL_APPDATA,nullptr,0,app);
  dir=wstring(app)+L"\\SideNotch"; fs::create_directories(dir); settings(false);
  try{ media=GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get(); }catch(...){}
  WNDCLASSW wc{}; wc.lpfnWndProc=proc; wc.hInstance=inst; wc.lpszClassName=L"SideNotch"; wc.hCursor=LoadCursor(nullptr,IDC_ARROW);
  RegisterClassW(&wc);
  win=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW|WS_EX_LAYERED,wc.lpszClassName,L"SideNotch",WS_POPUP,0,0,1,1,nullptr,nullptr,inst,nullptr);
  place(); ShowWindow(win,SW_SHOWNOACTIVATE);
  AddClipboardFormatListener(win); SetTimer(win,3,1000,nullptr);
  MSG m; while(GetMessageW(&m,nullptr,0,0)){ TranslateMessage(&m); DispatchMessageW(&m); }
  return 0;
}
