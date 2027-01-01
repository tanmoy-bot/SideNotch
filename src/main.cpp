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
using namespace winrt::Windows::Media::Control;
namespace fs = std::filesystem;
using std::wstring;

struct { int left=0, w=26, h=130, pos=40, open=200, close=600, alpha=245, clip=1; } cfg;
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

void place(){
  RECT a; SystemParametersInfoW(SPI_GETWORKAREA,0,&a,0);
  int w=S(cfg.w), h=S(playing?cfg.h*7/5:cfg.h);
  if(isOpen){ w=S(tab==1&&live?560:340); h=S(tab==0?190:tab==1?(live?580:240):tab==2?520:tab==3?240:480); }
  int x=cfg.left?a.left:a.right-w;
  int y=std::max((int)a.top,std::min<int>(a.top+(a.bottom-a.top)*cfg.pos/100,(int)a.bottom-h));
  SetWindowPos(win,HWND_TOPMOST,x,y,w,h,SWP_NOACTIVATE);
  int r=S(36);
  SetWindowRgn(win,CreateRoundRectRgn(cfg.left?-r:0,0,cfg.left?w+1:w+r,h+1,r,r),TRUE);
  SetLayeredWindowAttributes(win,0,(BYTE)(isOpen?250:cfg.alpha),LWA_ALPHA);
  InvalidateRect(win,nullptr,FALSE);
}

void text(int x,int y,int w,int h,const wstring& s,UINT f=DT_LEFT){
  RECT r{S(x),S(y),S(x+w),S(y+h)};
  DrawTextW(dc,s.c_str(),-1,&r,f|DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
}
void button(int x,int y,int w,int h,const wstring& s,std::function<void()> f,std::function<void()> alt={}){
  RECT r{S(x),S(y),S(x+w),S(y+h)};
  SelectObject(dc,GetStockObject(DC_BRUSH)); SelectObject(dc,GetStockObject(DC_PEN));
  SetDCBrushColor(dc,RGB(44,44,52)); SetDCPenColor(dc,RGB(84,84,96));
  RoundRect(dc,r.left,r.top,r.right,r.bottom,S(16),S(16));
  text(x+8,y,w-16,h,s,DT_CENTER);
  btns.push_back({r,f,alt});
}

void draw(){
  if(!isOpen){ RECT c; GetClientRect(win,&c); if(playing) DrawTextW(dc,L"\u266B",-1,&c,DT_CENTER|DT_VCENTER|DT_SINGLELINE); return; }
  SYSTEMTIME t; GetLocalTime(&t); SYSTEM_POWER_STATUS ps; GetSystemPowerStatus(&ps);
  wchar_t b[64]; swprintf(b,64,L"%02d:%02d   %d/%d",t.wHour,t.wMinute,t.wDay,t.wMonth);
  text(16,8,200,24,b);
  if(ps.BatteryLifePercent<=100) text(230,8,94,24,std::to_wstring(ps.BatteryLifePercent)+L"%",DT_RIGHT);
  text(16,36,308,24,song.empty()?L"Nothing playing":song);
  auto ctl=[](int cmd){ try{ if(!media) return; auto s=media.GetCurrentSession(); if(!s) return;
    if(cmd<0) s.TrySkipPreviousAsync(); else if(cmd>0) s.TrySkipNextAsync(); else s.TryTogglePlayPauseAsync(); }catch(...){} };
  button(16,64,98,34,L"\u23EE",[=]{ctl(-1);}); button(121,64,98,34,L"\u23EF",[=]{ctl(0);}); button(226,64,98,34,L"\u23ED",[=]{ctl(1);});
  const wchar_t* names[]={L"\u2726 Claude",L"Shelf",L"Calc",L"\u2699"};
  for(int i=0;i<4;i++) button(16+i*78,104,74,32,names[i],[=]{tab=tab==i+1?0:i+1; place();});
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
  HBRUSH bg=CreateSolidBrush(RGB(14,14,18)); FillRect(dc,&c,bg); DeleteObject(bg);
  HFONT font=CreateFontW(-S(14),0,0,0,400,0,0,0,DEFAULT_CHARSET,0,0,CLEARTYPE_QUALITY,0,L"Segoe UI");
  auto oldFont=SelectObject(dc,font); SetBkMode(dc,TRANSPARENT); SetTextColor(dc,RGB(245,245,247));
  btns.clear(); draw();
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
    KillTimer(h,2); if(!isOpen) SetTimer(h,1,cfg.open,nullptr); return 0; }
  case WM_MOUSELEAVE: KillTimer(h,1); SetTimer(h,2,cfg.close,nullptr); return 0;
  case WM_TIMER:
    if(w==3){ refresh(); return 0; }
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
