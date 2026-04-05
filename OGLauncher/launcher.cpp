#define UNICODE
#define _UNICODE
#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <winhttp.h>
#include <string>
#include <vector>
#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <sstream>
#pragma comment(lib,"winhttp.lib")
using namespace Gdiplus;

#define TIMER_MAIN    1
#define TIMER_PLAYERS 2   // fires every 30s to refresh player count

// ── Server config (change these to your real endpoints) ──────────────────────
// ── Server config ─────────────────────────────────────────────────────────────
// Tries localhost:3000 first, falls back to Railway if unreachable
#define API_LOCAL    L"127.0.0.1"
#define API_REMOTE   L"auralauncher-aura.up.railway.app"
#define API_PATH     L"/players"
#define UPDATE_PATH  L"/updates"
#define GAME_EXE     L"FortniteClient-Win64-Shipping.exe"

// ── App state ─────────────────────────────────────────────────────────────────
enum AppState { STATE_LOADING, STATE_MAIN,
                STATE_HOME, STATE_LIBRARY, STATE_FRIENDS, STATE_SETTINGS };
AppState appState  = STATE_LOADING;
AppState sideState = STATE_HOME;   // which sidebar tab is active

HWND      hWnd;
ULONG_PTR gdiplusToken;

bool  isDragging=false; POINT dragStart; RECT windowRect; bool isMaximized=false;
int   tick=0;
float pulse=0.f, pulseDir=1.f, shimmer=0.f;

// ── Loading ───────────────────────────────────────────────────────────────────
float loadProgress=0.f; bool loadDone=false; float loadFade=1.f; int loadStage=0;
const wchar_t* loadMsgs[]={
    L"Connecting to Aura servers...",
    L"Loading OG island data...",
    L"Restoring Chapter 5 Season 2 map...",
    L"Syncing player profile...",
    L"Ready. Welcome back.",
};

// ── Buttons ───────────────────────────────────────────────────────────────────
enum BtnId { BTN_PLAY=0,BTN_DONATE,BTN_CLOSE,BTN_MIN,BTN_MAX,
             BTN_SIDE0,BTN_SIDE1,BTN_SIDE2,BTN_SIDE3, BTN_NONE };
BtnId hoveredBtn=BTN_NONE;
float btnScale[5]={1,1,1,1,1};

// ── Live player count (fetched via WinHTTP) ───────────────────────────────────
int  livePlayerCount = 0;
bool playerFetchDone = false;

// ── Live updates (fetched via WinHTTP) ────────────────────────────────────────
struct UpdateEntry { std::wstring date, title, author; };
std::vector<UpdateEntry> liveUpdates;
bool updatesFetched = false;

// ── Live friends (fetched via WinHTTP) ────────────────────────────────────────
struct FriendEntry { std::wstring name, status; bool online; };
std::vector<FriendEntry> liveFriends;
bool friendsFetched = false;

// ── Particles ─────────────────────────────────────────────────────────────────
struct Particle{ float x,y,vx,vy,life,maxLife,size; BYTE r,g,b; };
std::vector<Particle> particles;
void SpawnBurst(float x,float y){
    for(int i=0;i<20;i++){
        Particle p; p.x=x; p.y=y;
        float a=(rand()%360)*3.14159f/180.f, s=1.2f+(rand()%30)*0.12f;
        p.vx=cosf(a)*s; p.vy=sinf(a)*s;
        p.maxLife=p.life=25.f+rand()%20; p.size=2.f+(rand()%4);
        p.r=80+rand()%80; p.g=50+rand()%80; p.b=200+rand()%55;
        particles.push_back(p);
    }
}

// ── Notification ──────────────────────────────────────────────────────────────
bool showNotif=false; float notifAlpha=0.f,notifDir=0.f; int notifHold=0;
std::wstring notifMsg;
void Notify(const wchar_t* m){
    notifMsg=m; notifAlpha=0.f; notifDir=1.f; notifHold=0; showNotif=true;
}

// ════════════════════════════════════════════════════════════════════════════
//  WINHTTP HELPERS  (run on background thread so UI never blocks)
// ════════════════════════════════════════════════════════════════════════════
//  WINHTTP HELPERS  (run on background thread so UI never blocks)
// ════════════════════════════════════════════════════════════════════════════

// Core GET — caller specifies host, port, path, and whether to use HTTPS
static std::string WinHttpGet(const wchar_t* host, INTERNET_PORT port,
                               const wchar_t* path, bool useHttps){
    std::string result;
    HINTERNET hSession=WinHttpOpen(L"AuraLauncher/1.0",
        WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,0);
    if(!hSession) return result;
    HINTERNET hConn=WinHttpConnect(hSession,host,port,0);
    if(!hConn){WinHttpCloseHandle(hSession);return result;}
    DWORD flags=useHttps?WINHTTP_FLAG_SECURE:0;
    HINTERNET hReq=WinHttpOpenRequest(hConn,L"GET",path,NULL,
        WINHTTP_NO_REFERER,WINHTTP_DEFAULT_ACCEPT_TYPES,flags);
    if(!hReq){WinHttpCloseHandle(hConn);WinHttpCloseHandle(hSession);return result;}
    // Short timeout for local probe (2s), longer for remote (8s)
    DWORD timeout = useHttps ? 8000 : 2000;
    WinHttpSetOption(hReq,WINHTTP_OPTION_CONNECT_TIMEOUT,&timeout,sizeof(timeout));
    WinHttpSetOption(hReq,WINHTTP_OPTION_RECEIVE_TIMEOUT,&timeout,sizeof(timeout));
    if(WinHttpSendRequest(hReq,WINHTTP_NO_ADDITIONAL_HEADERS,0,
        WINHTTP_NO_REQUEST_DATA,0,0,0) && WinHttpReceiveResponse(hReq,NULL)){
        DWORD avail=0;
        while(WinHttpQueryDataAvailable(hReq,&avail)&&avail>0){
            std::vector<char> buf(avail+1,0);
            DWORD read=0;
            WinHttpReadData(hReq,buf.data(),avail,&read);
            result.append(buf.data(),read);
        }
    }
    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSession);
    return result;
}

// Try localhost:3000 first → fall back to Railway over HTTPS
static std::string WinHttpGetFallback(const wchar_t* path){
    // 1. Try local server first (HTTP, port 3000) — fast 2s timeout
    std::string r = WinHttpGet(API_LOCAL, 3000, path, false);
    if(!r.empty()) return r;
    // 2. Fall back to Railway (HTTPS, port 443)
    return WinHttpGet(API_REMOTE, INTERNET_DEFAULT_HTTPS_PORT, path, true);
}

// Simple JSON int extract: {"count":42} → 42
static int ParseCount(const std::string& json){
    auto pos=json.find("\"count\"");
    if(pos==std::string::npos) return 0;
    pos=json.find(':',pos);
    if(pos==std::string::npos) return 0;
    return atoi(json.c_str()+pos+1);
}

// Parse updates JSON array (minimal, no external lib)
// Expected: [{"date":"...","title":"...","author":"..."},...]
static std::vector<UpdateEntry> ParseUpdates(const std::string& json){
    std::vector<UpdateEntry> out;
    auto getVal=[&](const std::string& src,const std::string& key)->std::wstring{
        auto p=src.find("\""+key+"\"");
        if(p==std::string::npos) return L"";
        p=src.find(':',p); if(p==std::string::npos) return L"";
        p=src.find('"',p); if(p==std::string::npos) return L"";
        auto e=src.find('"',p+1); if(e==std::string::npos) return L"";
        std::string v=src.substr(p+1,e-p-1);
        int sz=MultiByteToWideChar(CP_UTF8,0,v.c_str(),-1,NULL,0);
        std::wstring ws(sz,0);
        MultiByteToWideChar(CP_UTF8,0,v.c_str(),-1,&ws[0],sz);
        return ws;
    };
    size_t pos=0;
    while((pos=json.find('{',pos))!=std::string::npos){
        auto end=json.find('}',pos);
        if(end==std::string::npos) break;
        std::string obj=json.substr(pos,end-pos+1);
        UpdateEntry e;
        e.date=getVal(obj,"date");
        e.title=getVal(obj,"title");
        e.author=getVal(obj,"author");
        if(!e.title.empty()) out.push_back(e);
        pos=end+1;
    }
    return out;
}

// Thread procs
// Parse friends JSON: [{"name":"...","status":"...","online":true},...]
static std::vector<FriendEntry> ParseFriends(const std::string& json){
    std::vector<FriendEntry> out;
    auto getStr=[&](const std::string& src,const std::string& key)->std::wstring{
        auto p=src.find("\""+key+"\"");
        if(p==std::string::npos) return L"";
        p=src.find(':',p); if(p==std::string::npos) return L"";
        p=src.find('"',p); if(p==std::string::npos) return L"";
        auto e=src.find('"',p+1); if(e==std::string::npos) return L"";
        std::string v=src.substr(p+1,e-p-1);
        int sz=MultiByteToWideChar(CP_UTF8,0,v.c_str(),-1,NULL,0);
        std::wstring ws(sz,0);
        MultiByteToWideChar(CP_UTF8,0,v.c_str(),-1,&ws[0],sz);
        return ws;
    };
    auto getBool=[&](const std::string& src,const std::string& key)->bool{
        auto p=src.find("\""+key+"\"");
        if(p==std::string::npos) return false;
        p=src.find(':',p); if(p==std::string::npos) return false;
        // skip whitespace
        while(p<src.size()&&(src[p]==':'||src[p]==' ')) p++;
        return src.substr(p,4)=="true";
    };
    size_t pos=0;
    while((pos=json.find('{',pos))!=std::string::npos){
        auto end=json.find('}',pos);
        if(end==std::string::npos) break;
        std::string obj=json.substr(pos,end-pos+1);
        FriendEntry e;
        e.name=getStr(obj,"name");
        e.status=getStr(obj,"status");
        e.online=getBool(obj,"online");
        if(!e.name.empty()) out.push_back(e);
        pos=end+1;
    }
    return out;
}

static DWORD WINAPI FetchFriendsThread(LPVOID){
    wchar_t compName[256]={}; DWORD sz=256;
    GetComputerNameW(compName,&sz);
    char idBuf[512]={};
    WideCharToMultiByte(CP_UTF8,0,compName,-1,idBuf,512,NULL,NULL);
    std::string path=std::string("/friends?id=")+idBuf;
    int wlen=MultiByteToWideChar(CP_UTF8,0,path.c_str(),-1,NULL,0);
    std::wstring wpath(wlen,0);
    MultiByteToWideChar(CP_UTF8,0,path.c_str(),-1,&wpath[0],wlen);
    std::string r=WinHttpGetFallback(wpath.c_str());
    if(!r.empty()) liveFriends=ParseFriends(r);
    friendsFetched=true;
    PostMessage(hWnd,WM_USER+3,0,0);
    return 0;
}

static DWORD WINAPI FetchPlayersThread(LPVOID){
    std::string r=WinHttpGetFallback(API_PATH);
    int c=ParseCount(r);
    livePlayerCount=c;
    playerFetchDone=true;
    PostMessage(hWnd,WM_USER+1,0,0);
    return 0;
}
static DWORD WINAPI FetchUpdatesThread(LPVOID){
    std::string r=WinHttpGetFallback(UPDATE_PATH);
    if(!r.empty()) liveUpdates=ParseUpdates(r);
    updatesFetched=true;
    PostMessage(hWnd,WM_USER+2,0,0);
    return 0;
}
static void StartFetches(){
    CreateThread(NULL,0,FetchPlayersThread,NULL,0,NULL);
    CreateThread(NULL,0,FetchUpdatesThread,NULL,0,NULL);
    CreateThread(NULL,0,FetchFriendsThread,NULL,0,NULL);
}

// ════════════════════════════════════════════════════════════════════════════
//  DRAW HELPERS
// ════════════════════════════════════════════════════════════════════════════
static void RR(Graphics& g,Pen* pen,Brush* br,float x,float y,float w,float h,float r){
    GraphicsPath p;
    p.AddArc(x,y,r*2,r*2,180,90); p.AddArc(x+w-r*2,y,r*2,r*2,270,90);
    p.AddArc(x+w-r*2,y+h-r*2,r*2,r*2,0,90); p.AddArc(x,y+h-r*2,r*2,r*2,90,90);
    p.CloseFigure();
    if(br) g.FillPath(br,&p); if(pen) g.DrawPath(pen,&p);
}
static void AuraBtn(Graphics& g,float x,float y,float w,float h,
                    const wchar_t* txt,bool hov,float sc=1.f,bool primary=true){
    float ox=w*(1-sc)/2,oy=h*(1-sc)/2,nx=x+ox,ny=y+oy,nw=w*sc,nh=h*sc;
    if(hov) for(int i=5;i>0;i--){
        SolidBrush gb(Color((BYTE)(14*i),primary?88:50,primary?60:100,primary?200:255));
        Pen gp(&gb,(float)(i*2)); RR(g,&gp,nullptr,nx-i,ny-i,nw+i*2,nh+i*2,8);
    }
    Color f1=hov?(primary?Color(255,55,38,140):Color(255,30,60,160))
                :(primary?Color(255,30,22,80) :Color(255,18,35,90));
    Color f2=hov?(primary?Color(255,35,24,100):Color(255,20,40,120))
                :(primary?Color(255,18,13,55) :Color(255,12,22,65));
    LinearGradientBrush fill(PointF(nx,ny),PointF(nx,ny+nh),f1,f2);
    RR(g,nullptr,&fill,nx,ny,nw,nh,7);
    Color bc1=hov?(primary?Color(255,140,100,255):Color(255,80,160,255))
                 :(primary?Color(255,88,60,200)  :Color(255,50,120,220));
    Color bc2=hov?(primary?Color(255,80,160,255) :Color(255,140,100,255))
                 :(primary?Color(255,50,120,220) :Color(255,88,60,200));
    LinearGradientBrush bGr(PointF(nx,ny),PointF(nx+nw,ny),bc1,bc2);
    Pen bp(&bGr,1.5f); RR(g,&bp,nullptr,nx,ny,nw,nh,7);
    FontFamily ff(L"Arial"); Font fnt(&ff,10,FontStyleBold,UnitPixel);
    SolidBrush tb(Color(255,220,215,255));
    StringFormat sf; sf.SetAlignment(StringAlignmentCenter); sf.SetLineAlignment(StringAlignmentCenter);
    g.DrawString(txt,-1,&fnt,RectF(nx,ny,nw,nh),&sf,&tb);
}

// ════════════════════════════════════════════════════════════════════════════
//  LOADING SCREEN
// ════════════════════════════════════════════════════════════════════════════
static void DrawLoading(Graphics& g,int W,int H){
    Color bg1(255,5,4,14),bg2(255,10,8,22);
    LinearGradientBrush bgGr(Point(0,0),Point(0,H),bg1,bg2);
    g.FillRectangle(&bgGr,0,0,W,H);
    float cx=(float)W/2,cy=(float)H/2;
    for(int i=10;i>0;i--){
        SolidBrush rb(Color((BYTE)(5*i),88,60,200));
        g.FillEllipse(&rb,cx-200.f*i/10,cy-150.f*i/10,400.f*i/10,300.f*i/10);
    }
    srand(77);
    for(int i=0;i<100;i++){
        float sx=(float)(rand()%W),sy=(float)(rand()%H),sr=0.3f+(rand()%3)*0.3f;
        int al=(int)(25+55*fabsf(sinf(tick*0.03f+i*0.5f)));
        SolidBrush sb(Color((BYTE)al,120,90,220));
        g.FillEllipse(&sb,sx-sr,sy-sr,sr*2,sr*2);
    }
    FontFamily ff(L"Arial"),ffb(L"Arial Black");
    Font aF(&ff,10,FontStyleBold,UnitPixel);
    SolidBrush aC(Color(255,110,85,210));
    StringFormat csf; csf.SetAlignment(StringAlignmentCenter);
    g.DrawString(L"A U R A  \u00B7  OG LAUNCHER",-1,&aF,RectF(0,cy-148,(float)W,20),&csf,&aC);
    Font tF(&ffb,46,FontStyleBold,UnitPixel);
    for(int i=5;i>0;i--){ SolidBrush gl(Color((BYTE)(pulse*38),88,60,200));
        g.DrawString(L"OG FORTNITE",-1,&tF,PointF(cx-222-i,cy-112-i),&gl); }
    SolidBrush tC(Color(255,220,215,255));
    g.DrawString(L"OG FORTNITE",-1,&tF,PointF(cx-222,cy-112),&tC);
    Font sF(&ff,10,FontStyleRegular,UnitPixel);
    SolidBrush sC(Color(255,120,110,165));
    g.DrawString(L"Chapter 5  \u00B7  Season 2  \u00B7  The OG Experience",-1,&sF,
        RectF(0,cy-50,(float)W,22),&csf,&sC);
    float bw=360,bh=6,bx=cx-bw/2,by=cy+58;
    SolidBrush trBr(Color(255,20,16,40)); Pen trP(Color(255,45,38,80),1.f);
    RR(g,&trP,&trBr,bx,by,bw,bh,3);
    float filled=bw*loadProgress;
    if(filled>4){
        Color pf1(255,120,80,255),pf2(255,50,120,255);
        LinearGradientBrush pfGr(PointF(bx,by),PointF(bx+filled,by),pf1,pf2);
        RR(g,nullptr,&pfGr,bx,by,filled,bh,3);
        float sw=50,spos=bx+fmodf(shimmer,filled+sw)-sw;
        if(spos>bx&&spos<bx+filled){
            Color sh1(0,200,180,255),sh2(90,200,180,255);
            LinearGradientBrush shGr(PointF(spos,by),PointF(spos+sw,by),sh1,sh2);
            RR(g,nullptr,&shGr,std::max(bx,spos),by,std::min(sw,bx+filled-spos),bh,3);
        }
    }
    Font pF(&ff,9,FontStyleBold,UnitPixel); SolidBrush pC(Color(255,130,115,195));
    std::wstring pStr=std::to_wstring((int)(loadProgress*100))+L"%";
    g.DrawString(pStr.c_str(),-1,&pF,RectF(0,by+10,(float)W,18),&csf,&pC);
    Font mF(&ff,9,FontStyleRegular,UnitPixel); SolidBrush mC(Color(255,95,85,145));
    g.DrawString(loadMsgs[loadStage],-1,&mF,RectF(0,by+26,(float)W,18),&csf,&mC);
    for(int i=0;i<12;i++){
        float a=(float)i/12*6.2832f+tick*0.07f,dr=26;
        float dx=cosf(a)*dr,dy=sinf(a)*dr;
        float age=(float)((tick+i*3)%36)/36.f;
        SolidBrush db(Color((BYTE)(age*175),110,75,245));
        g.FillEllipse(&db,cx+dx-2.5f,by+78+dy-2.5f,5.f,5.f);
    }
    Font cpF(&ff,8,FontStyleRegular,UnitPixel); SolidBrush cpC(Color(70,120,110,175));
    g.DrawString(L"Aura Launcher  \u00B7  OG Fortnite Edition  \u00B7  2026",-1,&cpF,
        RectF(0,(float)(H-20),(float)W,16),&csf,&cpC);
}

// ════════════════════════════════════════════════════════════════════════════
//  SHARED CHROME (sidebar + titlebar) — drawn on every main screen
// ════════════════════════════════════════════════════════════════════════════
static void DrawChrome(Graphics& g,int W,int H){
    FontFamily ff(L"Arial"),ffb(L"Arial Black");

    // Sidebar
    SolidBrush sbBr(Color(255,10,8,22));
    g.FillRectangle(&sbBr,0,0,58,H);
    Color sbl1(0,88,60,200),sbl2(160,88,60,200);
    LinearGradientBrush sblGr(PointF(58,0),PointF(58,(float)H),sbl1,sbl2);
    Pen sblP(&sblGr,1.f); g.DrawLine(&sblP,58,0,58,H);

    // Logo
    Font lf(&ffb,20,FontStyleBold,UnitPixel);
    StringFormat csf2; csf2.SetAlignment(StringAlignmentCenter); csf2.SetLineAlignment(StringAlignmentCenter);
    for(int i=3;i>0;i--){ SolidBrush gl(Color((BYTE)(pulse*45),88,60,200));
        g.DrawString(L"\u2605",-1,&lf,RectF(4-i,8-i,50+i*2,42+i*2),&csf2,&gl); }
    SolidBrush logoC(Color(255,155,125,255));
    g.DrawString(L"\u2605",-1,&lf,RectF(4,8,50,42),&csf2,&logoC);

    // Nav items — different names & icons
    struct Nav{ const wchar_t* icon; const wchar_t* label; AppState state; };
    Nav nav[]={
        {L"\u2302", L"Home",      STATE_HOME},
        {L"\u25A6", L"Library",   STATE_LIBRARY},
        {L"\u2665", L"Friends",   STATE_FRIENDS},
        {L"\u2699", L"Settings",  STATE_SETTINGS},
    };
    for(int i=0;i<4;i++){
        bool active=(sideState==nav[i].state);
        float iy=60.f+i*54.f;
        if(active){
            SolidBrush hb(Color(255,88,60,200));
            g.FillRectangle(&hb,0,(int)(iy+4),3,40);
            SolidBrush hbg(Color(40,88,60,200));
            RR(g,nullptr,&hbg,3,iy,55,48,5);
        }
        bool hov=(hoveredBtn==(BtnId)(BTN_SIDE0+i));
        Font icf(&ff,15,FontStyleRegular,UnitPixel);
        Font lbf(&ff,7,FontStyleRegular,UnitPixel);
        StringFormat sf; sf.SetAlignment(StringAlignmentCenter); sf.SetLineAlignment(StringAlignmentCenter);
        SolidBrush ic(active||hov?Color(255,175,145,255):Color(255,85,75,135));
        g.DrawString(nav[i].icon,-1,&icf,RectF(3,iy+2,52,28),&sf,&ic);
        g.DrawString(nav[i].label,-1,&lbf,RectF(3,iy+30,52,14),&sf,&ic);
    }

    // Title bar
    SolidBrush tbBr(Color(255,12,9,24));
    g.FillRectangle(&tbBr,58,0,W-58,36);
    Color tbl1(0,88,60,200),tbl2(150,88,60,200);
    LinearGradientBrush tblGr(PointF(58,36),PointF((float)W,36),tbl1,tbl2);
    Pen tblP(&tblGr,1.f); g.DrawLine(&tblP,58,36,W,36);

    Font titleF(&ffb,11,FontStyleBold,UnitPixel);
    SolidBrush titleGl(Color((BYTE)(pulse*38),120,90,220));
    g.DrawString(L"AURA  \u00B7  OG FORTNITE",-1,&titleF,PointF(74,10),&titleGl);
    SolidBrush titleC(Color(255,210,205,255));
    g.DrawString(L"AURA  \u00B7  OG FORTNITE",-1,&titleF,PointF(72,10),&titleC);
    Font verF(&ff,8,FontStyleRegular,UnitPixel);
    SolidBrush verC(Color(255,75,68,125));
    g.DrawString(L"Chapter 5  Season 2",-1,&verF,PointF(72,24),&verC);

    // Window controls
    auto ctrl=[&](float x,bool hov,const wchar_t* sym,bool red){
        Color base=red?(hov?Color(255,200,50,50):Color(255,60,22,22))
                      :(hov?Color(255,65,50,125):Color(255,28,22,58));
        SolidBrush cb(base); g.FillEllipse(&cb,x,10.f,16.f,16.f);
        if(hov){ Color gc=red?Color(120,200,50,50):Color(120,88,60,200);
            Pen gp(gc,1.5f); g.DrawEllipse(&gp,x,10.f,16.f,16.f); }
        Font cf(&ff,9,FontStyleBold,UnitPixel);
        SolidBrush cx2(Color(hov?255:180,200,195,240));
        StringFormat sf; sf.SetAlignment(StringAlignmentCenter); sf.SetLineAlignment(StringAlignmentCenter);
        g.DrawString(sym,-1,&cf,RectF(x,10,16,16),&sf,&cx2);
    };
    ctrl((float)W-26,hoveredBtn==BTN_CLOSE,L"X",true);
    ctrl((float)W-48,hoveredBtn==BTN_MIN,  L"\u2212",false);
    ctrl((float)W-70,hoveredBtn==BTN_MAX,  L"\u25A1",false);

    // Outer border
    Pen winB(Color(255,38,30,72),1.5f);
    g.DrawRectangle(&winB,1,1,W-3,H-3);
}

// ════════════════════════════════════════════════════════════════════════════
//  NOTIFICATION TOAST
// ════════════════════════════════════════════════════════════════════════════
static void DrawNotif(Graphics& g,int W,int H){
    if(!showNotif||notifAlpha<=0.01f) return;
    FontFamily ff(L"Arial");
    float nw=320,nh=40,nx=(float)W/2-nw/2;
    float ny=(float)H-nh-14+(1.f-notifAlpha)*18.f;
    SolidBrush nF(Color((BYTE)(notifAlpha*240),16,13,32));
    Pen nP(Color((BYTE)(notifAlpha*255),88,60,200),1.5f);
    RR(g,&nP,&nF,nx,ny,nw,nh,8);
    Color ac1(Color((BYTE)(notifAlpha*255),120,80,255));
    Color ac2(Color((BYTE)(notifAlpha*255),50,120,255));
    LinearGradientBrush acGr(PointF(nx,ny),PointF(nx,ny+nh),ac1,ac2);
    RR(g,nullptr,&acGr,nx,ny,4,nh,2);
    Font nF2(&ff,10,FontStyleBold,UnitPixel);
    SolidBrush nTC(Color((BYTE)(notifAlpha*255),210,205,255));
    StringFormat nsf; nsf.SetAlignment(StringAlignmentCenter); nsf.SetLineAlignment(StringAlignmentCenter);
    g.DrawString(notifMsg.c_str(),-1,&nF2,RectF(nx,ny,nw,nh),&nsf,&nTC);
}

// ════════════════════════════════════════════════════════════════════════════
//  HOME SCREEN
// ════════════════════════════════════════════════════════════════════════════
static void DrawHome(Graphics& g,int W,int H){
    FontFamily ff(L"Arial"),ffb(L"Arial Black");
    int cx2=68,cy2=46,cw=W-cx2-14;

    // BG
    Color bg1(255,8,6,18),bg2(255,14,11,28);
    LinearGradientBrush bgGr(Point(0,0),Point(0,H),bg1,bg2);
    g.FillRectangle(&bgGr,0,0,W,H);
    for(int i=8;i>0;i--){ SolidBrush rb(Color((BYTE)(4*i),88,60,200));
        g.FillEllipse(&rb,(float)W-200.f*i/8,-75.f*i/8,400.f*i/8,300.f*i/8); }
    srand(42);
    for(int i=0;i<80;i++){
        float sx=(float)(rand()%W),sy=(float)(rand()%H),sr=0.3f+(rand()%3)*0.3f;
        int al=(int)(18+42*fabsf(sinf(tick*0.03f+i*0.5f)));
        SolidBrush sb(Color((BYTE)al,110,85,210));
        g.FillEllipse(&sb,sx-sr,sy-sr,sr*2,sr*2);
    }
    for(auto& p:particles){ float a=p.life/p.maxLife;
        SolidBrush pb(Color((BYTE)(a*200),p.r,p.g,p.b));
        g.FillEllipse(&pb,p.x-p.size/2,p.y-p.size/2,p.size,p.size); }

    // Greeting
    Font grF(&ff,13,FontStyleRegular,UnitPixel);
    Font grFB(&ffb,13,FontStyleBold,UnitPixel);
    SolidBrush grC(Color(255,125,115,168)),grW(Color(255,220,215,255));
    g.DrawString(L"Good afternoon, ",-1,&grF,PointF((float)cx2,(float)cy2),&grC);
    RectF bb; g.MeasureString(L"Good afternoon, ",-1,&grF,PointF((float)cx2,(float)cy2),&bb);
    g.DrawString(L"Player",-1,&grFB,PointF((float)cx2+bb.Width,(float)cy2),&grW);

    // Live player count pill
    std::wstring onlStr;
    if(playerFetchDone)
        onlStr=(livePlayerCount>0)?std::to_wstring(livePlayerCount)+L" Players Online":L"Server Offline";
    else onlStr=L"Connecting...";
    Font onlF(&ff,8,FontStyleRegular,UnitPixel);
    SolidBrush onlBg(Color(200,16,13,32)); Pen onlPen(Color(255,45,38,80),1.f);
    RR(g,&onlPen,&onlBg,(float)cx2,(float)cy2+18,128,17,4);
    Color dotCol=livePlayerCount>0?Color(255,60,220,120):Color(255,200,80,80);
    SolidBrush greenDot(dotCol);
    g.FillEllipse(&greenDot,(float)cx2+6,(float)cy2+24,7.f,7.f);
    SolidBrush onlC(Color(255,170,162,208));
    g.DrawString(onlStr.c_str(),-1,&onlF,PointF((float)cx2+18,(float)cy2+20),&onlC);

    // Hero banner
    int bx=cx2,by=cy2+42,bw=cw,bh=192;
    float t2=tick*0.016f;
    Color ban1(255,(int)(18+8*sinf(t2)),(int)(14+6*sinf(t2+1)),(int)(42+18*sinf(t2+0.5f)));
    Color ban2(255,10,8,20);
    LinearGradientBrush banGr(Point(bx,by),Point(bx,by+bh),ban1,ban2);
    SolidBrush banBB(Color(255,52,40,98)); Pen banP(&banBB,1.5f);
    RR(g,&banP,&banGr,(float)bx,(float)by,(float)bw,(float)bh,10);
    Pen shP(Color(13,130,95,250),1.5f);
    for(int i=0;i<8;i++){
        float off=fmodf(shimmer+i*80.f,(float)(bw+bh));
        g.SetClip(RectF((float)bx,(float)by,(float)bw,(float)bh));
        g.DrawLine(&shP,(float)bx+off-bh,(float)by+bh,(float)bx+off,(float)by);
        g.ResetClip();
    }
    Pen gridP(Color(9,110,85,195),1.f);
    for(int i=1;i<5;i++) g.DrawLine(&gridP,bx,by+i*38,bx+bw,by+i*38);

    // Season badge
    Color bc1(200,88,60,200),bc2(200,50,120,255);
    LinearGradientBrush badgeGr(PointF((float)bx+16,(float)by+14),PointF((float)bx+140,(float)by+14),bc1,bc2);
    RR(g,nullptr,&badgeGr,(float)bx+16,(float)by+14,124,20,4);
    Font badgeF(&ff,8,FontStyleBold,UnitPixel);
    SolidBrush badgeTxt(Color(255,220,215,255));
    StringFormat bsf; bsf.SetAlignment(StringAlignmentCenter); bsf.SetLineAlignment(StringAlignmentCenter);
    g.DrawString(L"\u2605  CHAPTER 5  \u00B7  SEASON 2",-1,&badgeF,
        RectF((float)bx+16,(float)by+14,124,20),&bsf,&badgeTxt);

    Font bigF(&ffb,34,FontStyleBold,UnitPixel);
    for(int i=5;i>0;i--){ SolidBrush gl(Color((BYTE)(pulse*32),88,60,200));
        g.DrawString(L"OG FORTNITE",-1,&bigF,PointF((float)bx+16-i,(float)by+46-i),&gl); }
    SolidBrush bigBlue(Color((BYTE)(pulse*55),50,120,255));
    g.DrawString(L"OG FORTNITE",-1,&bigF,PointF((float)bx+18,(float)by+46),&bigBlue);
    SolidBrush bigC(Color(255,220,215,255));
    g.DrawString(L"OG FORTNITE",-1,&bigF,PointF((float)bx+16,(float)by+46),&bigC);

    Font tagF(&ff,10,FontStyleRegular,UnitPixel);
    SolidBrush tagC(Color(255,125,115,168));
    g.DrawString(L"The original island. The original experience. Drop in.",-1,&tagF,
        PointF((float)bx+16,(float)by+92),&tagC);

    AuraBtn(g,(float)bx+16,(float)by+118,128,36,L"\u25B6   PLAY NOW",
            hoveredBtn==BTN_PLAY,btnScale[BTN_PLAY],true);

    for(int i=0;i<3;i++){
        float a=(i==0)?0.5f+pulse*0.5f:0.3f;
        SolidBrush db(i==0?Color((BYTE)(a*255),110,75,245):Color(55,75,65,135));
        g.FillEllipse(&db,(float)(bx+bw-70+i*24),(float)(by+bh-14),10.f,10.f);
    }

    // Bottom row
    int rowY=by+bh+12,rowH=H-rowY-12;
    int col1W=cw*57/100,col2W=cw-col1W-10,c2x=bx+col1W+10;

    // Updates card
    SolidBrush c1F(Color(255,14,11,28)); Pen c1P(Color(255,38,32,70),1.f);
    RR(g,&c1P,&c1F,(float)bx,(float)rowY,(float)col1W,(float)rowH,8);
    Font iconF(&ff,12,FontStyleRegular,UnitPixel);
    SolidBrush iconC(Color(255,110,90,195));
    g.DrawString(L"\u2299",-1,&iconF,PointF((float)bx+12,(float)rowY+9),&iconC);
    FontFamily ffb2(L"Arial Black"); Font cTF(&ffb2,9,FontStyleBold,UnitPixel);
    SolidBrush cTBr(Color(255,210,205,255));
    g.DrawString(L"Launcher Updates",-1,&cTF,PointF((float)bx+28,(float)rowY+11),&cTBr);
    Pen divP(Color(48,88,60,200),1.f);
    g.DrawLine(&divP,(int)(bx+12),(int)(rowY+28),(int)(bx+col1W-12),(int)(rowY+28));

    // Show live updates if fetched, else fallback
    std::vector<UpdateEntry> toShow;
    if(updatesFetched && liveUpdates.size()>=2){
        toShow.push_back(liveUpdates[0]);
        toShow.push_back(liveUpdates[1]);
    } else {
        toShow.push_back({L"Fetching...",L"Loading updates",L"by Aura"});
        toShow.push_back({L"Fetching...",L"Loading updates",L"by Aura"});
    }
    int uw=(col1W-30)/2;
    for(int i=0;i<2;i++){
        float ux=(float)(bx+10+i*(uw+8)),uy=(float)(rowY+34),uh=(float)(rowH-44);
        SolidBrush uBr(Color(255,18,14,36)); Pen uPen(Color(255,38,32,70),1.f);
        RR(g,&uPen,&uBr,ux,uy,(float)uw,uh,6);
        Font dateF(&ff,8,FontStyleRegular,UnitPixel);
        Font titF(&ff,9,FontStyleBold,UnitPixel);
        Font authF(&ff,8,FontStyleRegular,UnitPixel);
        SolidBrush dateC(Color(255,85,78,135)),titC(Color(255,188,182,228)),authC(Color(255,95,88,150));
        g.DrawString(toShow[i].date.c_str(),-1,&dateF,PointF(ux+8,uy+7),&dateC);
        g.DrawString(toShow[i].title.c_str(),-1,&titF,PointF(ux+8,uy+20),&titC);
        g.DrawString(toShow[i].author.c_str(),-1,&authF,PointF(ux+8,uy+uh-18),&authC);
    }

    // Support card
    SolidBrush c2F(Color(255,14,11,28)); Pen c2P(Color(255,52,40,98),1.5f);
    RR(g,&c2P,&c2F,(float)c2x,(float)rowY,(float)col2W,(float)rowH,8);
    Pen c2Pulse(Color((BYTE)(pulse*75),110,75,245),1.5f);
    RR(g,&c2Pulse,nullptr,(float)c2x,(float)rowY,(float)col2W,(float)rowH,8);
    SolidBrush heartC(Color(255,195,75,115));
    g.DrawString(L"\u2665",-1,&iconF,PointF((float)c2x+12,(float)rowY+9),&heartC);
    g.DrawString(L"SUPPORT AURA",-1,&cTF,PointF((float)c2x+28,(float)rowY+11),&cTBr);
    g.DrawLine(&divP,(int)(c2x+12),(int)(rowY+28),(int)(c2x+col2W-12),(int)(rowY+28));
    Font suppF(&ff,9,FontStyleRegular,UnitPixel);
    SolidBrush suppC(Color(255,125,115,168));
    g.DrawString(L"Donate to unlock exclusive\nperks and help us keep\nthe servers online.",-1,
        &suppF,PointF((float)c2x+12,(float)rowY+34),&suppC);
    AuraBtn(g,(float)c2x+12,(float)rowY+rowH-38,(float)col2W-24,30,
            L"Donate Now",hoveredBtn==BTN_DONATE,btnScale[BTN_DONATE],false);
}

// ════════════════════════════════════════════════════════════════════════════
//  LIBRARY SCREEN
// ════════════════════════════════════════════════════════════════════════════
static void DrawLibrary(Graphics& g,int W,int H){
    FontFamily ff(L"Arial"),ffb(L"Arial Black");
    Color bg1(255,8,6,18),bg2(255,14,11,28);
    LinearGradientBrush bgGr(Point(0,0),Point(0,H),bg1,bg2);
    g.FillRectangle(&bgGr,0,0,W,H);

    int cx2=68,cy2=46,cw=W-cx2-14;
    Font hF(&ffb,16,FontStyleBold,UnitPixel);
    SolidBrush hC(Color(255,210,205,255));
    g.DrawString(L"Your Library",-1,&hF,PointF((float)cx2,(float)cy2),&hC);
    Font subF(&ff,9,FontStyleRegular,UnitPixel);
    SolidBrush subC(Color(255,110,100,160));
    g.DrawString(L"Games installed on this machine",-1,&subF,PointF((float)cx2,(float)cy2+22),&subC);

    // Game card
    struct GameCard{ const wchar_t* name; const wchar_t* season; const wchar_t* status; bool installed; };
    GameCard games[]={
        {L"OG Fortnite",L"Chapter 5 \u00B7 Season 2",L"Ready to Play",true},
        {L"Fortnite OG Classic",L"Chapter 1 \u00B7 Season 1",L"Not Installed",false},
    };
    for(int i=0;i<2;i++){
        float gx=(float)cx2,gy=(float)(cy2+50+i*90),gw=(float)cw,gh=78.f;
        SolidBrush gBr(Color(255,16,13,32)); Pen gPen(Color(255,42,35,78),1.f);
        RR(g,&gPen,&gBr,gx,gy,gw,gh,8);
        if(games[i].installed){
            Pen activePen(Color(255,88,60,200),1.5f);
            RR(g,&activePen,nullptr,gx,gy,gw,gh,8);
        }
        // Left color bar
        Color barC=games[i].installed?Color(255,88,60,200):Color(255,45,38,80);
        SolidBrush barBr(barC);
        RR(g,nullptr,&barBr,gx,gy,4,gh,2);
        // Icon placeholder
        SolidBrush iconBg(Color(255,28,22,55));
        RR(g,nullptr,&iconBg,gx+14,gy+14,50,50,6);
        Font starF(&ff,22,FontStyleRegular,UnitPixel);
        SolidBrush starC(Color(255,games[i].installed?155:80,games[i].installed?125:65,games[i].installed?255:140));
        StringFormat sf; sf.SetAlignment(StringAlignmentCenter); sf.SetLineAlignment(StringAlignmentCenter);
        g.DrawString(L"\u2605",-1,&starF,RectF(gx+14,gy+14,50,50),&sf,&starC);
        // Text
        Font nameF(&ffb,11,FontStyleBold,UnitPixel);
        Font seasonF(&ff,9,FontStyleRegular,UnitPixel);
        SolidBrush nameC(Color(255,210,205,255)),seasonC(Color(255,110,100,160));
        g.DrawString(games[i].name,-1,&nameF,PointF(gx+74,gy+14),&nameC);
        g.DrawString(games[i].season,-1,&seasonF,PointF(gx+74,gy+30),&seasonC);
        // Status badge
        Color stC=games[i].installed?Color(200,60,220,120):Color(200,80,75,130);
        SolidBrush stBr(stC);
        RR(g,nullptr,&stBr,gx+74,gy+46,games[i].installed?90.f:85.f,16,4);
        Font stF(&ff,8,FontStyleBold,UnitPixel);
        SolidBrush stTxt(Color(255,220,215,255));
        StringFormat stSF; stSF.SetAlignment(StringAlignmentCenter); stSF.SetLineAlignment(StringAlignmentCenter);
        g.DrawString(games[i].status,-1,&stF,
            RectF(gx+74,gy+46,games[i].installed?90.f:85.f,16),&stSF,&stTxt);
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  FRIENDS SCREEN
// ════════════════════════════════════════════════════════════════════════════
static void DrawFriends(Graphics& g,int W,int H){
    FontFamily ff(L"Arial"),ffb(L"Arial Black");
    Color bg1(255,8,6,18),bg2(255,14,11,28);
    LinearGradientBrush bgGr(Point(0,0),Point(0,H),bg1,bg2);
    g.FillRectangle(&bgGr,0,0,W,H);

    int cx2=68,cy2=46,cw=W-cx2-14;
    Font hF(&ffb,16,FontStyleBold,UnitPixel);
    SolidBrush hC(Color(255,210,205,255));
    g.DrawString(L"Friends",-1,&hF,PointF((float)cx2,(float)cy2),&hC);

    // Live count from server
    std::wstring countStr=playerFetchDone?
        (livePlayerCount>0?std::to_wstring(livePlayerCount)+L" players online on Aura OG":L"Server offline")
        :L"Fetching player count...";
    Font subF(&ff,9,FontStyleRegular,UnitPixel);
    SolidBrush subC(Color(255,60,220,120));
    g.DrawString(countStr.c_str(),-1,&subF,PointF((float)cx2,(float)cy2+22),&subC);

    // Build display list from live data or show loading state
    struct FriendRow{ std::wstring name,status; bool online; };
    std::vector<FriendRow> rows;
    if(friendsFetched && !liveFriends.empty()){
        for(auto& f:liveFriends) rows.push_back({f.name,f.status,f.online});
    } else if(!friendsFetched){
        rows.push_back({L"Loading...",L"Fetching friends list",false});
    } else {
        rows.push_back({L"No friends online",L"Be the first to join!",false});
    }

    int maxRows=std::min((int)rows.size(),6); // cap at 6 visible
    for(int i=0;i<maxRows;i++){
        float fx=(float)cx2,fy=(float)(cy2+50+i*58),fw=(float)cw,fh=48.f;
        SolidBrush fBr(Color(255,16,13,32)); Pen fPen(Color(255,38,32,70),1.f);
        RR(g,&fPen,&fBr,fx,fy,fw,fh,7);
        if(rows[i].online){
            Pen onPen(Color(60,88,60,200),1.f);
            RR(g,&onPen,nullptr,fx,fy,fw,fh,7);
        }
        // Avatar circle
        Color avC=rows[i].online?Color(255,88,60,200):Color(255,42,36,78);
        SolidBrush avBr(avC);
        g.FillEllipse(&avBr,fx+12,fy+9,30.f,30.f);
        Font avF(&ff,13,FontStyleBold,UnitPixel);
        SolidBrush avTxt(Color(255,220,215,255));
        StringFormat sf; sf.SetAlignment(StringAlignmentCenter); sf.SetLineAlignment(StringAlignmentCenter);
        wchar_t letter[2]={rows[i].name.empty()?L'?':rows[i].name[0],0};
        g.DrawString(letter,-1,&avF,RectF(fx+12,fy+9,30,30),&sf,&avTxt);
        // Online dot
        if(rows[i].online){ SolidBrush dot(Color(255,60,220,120)); g.FillEllipse(&dot,fx+34,fy+31,10.f,10.f); }
        Font nameF(&ff,10,FontStyleBold,UnitPixel);
        Font statF(&ff,8,FontStyleRegular,UnitPixel);
        SolidBrush nameC(Color(255,210,205,255));
        SolidBrush statC(rows[i].online?Color(255,130,120,200):Color(255,78,72,128));
        g.DrawString(rows[i].name.c_str(),-1,&nameF,PointF(fx+52,fy+9),&nameC);
        g.DrawString(rows[i].status.c_str(),-1,&statF,PointF(fx+52,fy+25),&statC);
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  SETTINGS SCREEN
// ════════════════════════════════════════════════════════════════════════════
static void DrawSettings(Graphics& g,int W,int H){
    FontFamily ff(L"Arial"),ffb(L"Arial Black");
    Color bg1(255,8,6,18),bg2(255,14,11,28);
    LinearGradientBrush bgGr(Point(0,0),Point(0,H),bg1,bg2);
    g.FillRectangle(&bgGr,0,0,W,H);

    int cx2=68,cy2=46,cw=W-cx2-14;
    Font hF(&ffb,16,FontStyleBold,UnitPixel);
    SolidBrush hC(Color(255,210,205,255));
    g.DrawString(L"Settings",-1,&hF,PointF((float)cx2,(float)cy2),&hC);

    struct Setting{ const wchar_t* label; const wchar_t* value; };
    Setting settings[]={
        {L"Game Path",       L"C:\\Fortnite\\FortniteGame\\Binaries\\Win64"},
        {L"Server Region",   L"Auto (Nearest)"},
        {L"Season",          L"Chapter 5 \u00B7 Season 2"},
        {L"Auto-Update",     L"Enabled"},
        {L"Player API URL",  L"https://auralauncher-aura.up.railway.app/players"},
        {L"Launcher Version",L"1.0.0"},
    };
    for(int i=0;i<6;i++){
        float sx=(float)cx2,sy=(float)(cy2+40+i*52),sw=(float)cw,sh=42.f;
        SolidBrush sBr(Color(255,16,13,32)); Pen sPen(Color(255,38,32,70),1.f);
        RR(g,&sPen,&sBr,sx,sy,sw,sh,7);
        Font lF(&ff,9,FontStyleBold,UnitPixel);
        Font vF(&ff,9,FontStyleRegular,UnitPixel);
        SolidBrush lC(Color(255,155,145,210)),vC(Color(255,210,205,255));
        g.DrawString(settings[i].label,-1,&lF,PointF(sx+14,sy+8),&lC);
        g.DrawString(settings[i].value,-1,&vF,PointF(sx+14,sy+24),&vC);
    }
}

// ════════════════════════════════════════════════════════════════════════════
//  HIT TEST
// ════════════════════════════════════════════════════════════════════════════
static BtnId HitTest(int mx,int my,int W,int H){
    int cx2=68,cy2=46,bx=cx2,by=cy2+42,bw=W-cx2-14,bh=192;
    int rowY=by+bh+12,rowH=H-rowY-12,col1W=bw*57/100,col2W=bw-col1W-10,c2x=bx+col1W+10;
    if(mx>=W-26&&mx<=W-10&&my>=10&&my<=26) return BTN_CLOSE;
    if(mx>=W-48&&mx<=W-32&&my>=10&&my<=26) return BTN_MIN;
    if(mx>=W-70&&mx<=W-54&&my>=10&&my<=26) return BTN_MAX;
    if(sideState==STATE_HOME){
        if(mx>=bx+16&&mx<=bx+144&&my>=by+118&&my<=by+154) return BTN_PLAY;
        if(mx>=c2x+12&&mx<=c2x+col2W-12&&my>=rowY+rowH-38&&my<=rowY+rowH-8) return BTN_DONATE;
    }
    // Sidebar
    for(int i=0;i<4;i++) if(mx>=3&&mx<=57&&my>=(int)(60+i*54)&&my<=(int)(108+i*54))
        return (BtnId)(BTN_SIDE0+i);
    return BTN_NONE;
}

// ════════════════════════════════════════════════════════════════════════════
//  WNDPROC
// ════════════════════════════════════════════════════════════════════════════
LRESULT CALLBACK WndProc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp){
    switch(msg){
    case WM_PAINT:{
        PAINTSTRUCT ps; HDC hdc=BeginPaint(hwnd,&ps);
        RECT rc; GetClientRect(hwnd,&rc); int W=rc.right,H=rc.bottom;
        HDC mem=CreateCompatibleDC(hdc);
        HBITMAP bmp=CreateCompatibleBitmap(hdc,W,H);
        HBITMAP old=(HBITMAP)SelectObject(mem,bmp);
        Graphics g(mem);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);

        if(appState==STATE_LOADING){
            DrawLoading(g,W,H);
            if(loadDone&&loadFade<1.f){
                SolidBrush ov(Color((BYTE)((1.f-loadFade)*255),5,4,14));
                g.FillRectangle(&ov,0,0,W,H);
            }
        } else {
            // Draw active screen
            switch(sideState){
                case STATE_HOME:     DrawHome(g,W,H);     break;
                case STATE_LIBRARY:  DrawLibrary(g,W,H);  break;
                case STATE_FRIENDS:  DrawFriends(g,W,H);  break;
                case STATE_SETTINGS: DrawSettings(g,W,H); break;
                default:             DrawHome(g,W,H);     break;
            }
            DrawChrome(g,W,H);
            DrawNotif(g,W,H);
            if(loadFade>0.f){
                SolidBrush ov(Color((BYTE)(loadFade*255),5,4,14));
                g.FillRectangle(&ov,0,0,W,H);
            }
        }
        BitBlt(hdc,0,0,W,H,mem,0,0,SRCCOPY);
        SelectObject(mem,old); DeleteObject(bmp); DeleteDC(mem);
        EndPaint(hwnd,&ps); return 0;
    }
    case WM_ERASEBKGND: return 1;

    case WM_USER+1: // player count fetched
    case WM_USER+2: // updates fetched
    case WM_USER+3: // friends fetched
        InvalidateRect(hwnd,NULL,FALSE); return 0;

    case WM_TIMER:
        if(wp==TIMER_PLAYERS){
        CreateThread(NULL,0,FetchPlayersThread,NULL,0,NULL);
        CreateThread(NULL,0,FetchFriendsThread,NULL,0,NULL); // refresh friends too
        return 0;
    }
        // TIMER_MAIN
        tick++; shimmer=fmodf(shimmer+2.f,700.f);
        pulse+=pulseDir*0.022f;
        if(pulse>=1.f){pulse=1.f;pulseDir=-1.f;}
        if(pulse<=0.f){pulse=0.f;pulseDir=1.f;}

        if(appState==STATE_LOADING){
            if(!loadDone){
                loadProgress+=0.0028f+(rand()%10)*0.0003f;
                if(loadProgress>=1.f){loadProgress=1.f;loadDone=true;}
                loadStage=(int)(loadProgress*4.99f); if(loadStage>4)loadStage=4;
            } else {
                loadFade-=0.04f;
                if(loadFade<=0.f){loadFade=0.f;appState=STATE_MAIN;sideState=STATE_HOME;}
            }
        } else {
            if(loadFade>0.f){loadFade-=0.04f;if(loadFade<0.f)loadFade=0.f;}
        }

        for(auto& p:particles){p.x+=p.vx;p.y+=p.vy;p.vy+=0.13f;p.life-=1.f;}
        particles.erase(std::remove_if(particles.begin(),particles.end(),
            [](const Particle& p){return p.life<=0;}),particles.end());

        if(showNotif){
            notifAlpha+=notifDir*0.06f;
            if(notifAlpha>=1.f){notifAlpha=1.f;notifDir=0;notifHold=0;}
            if(notifDir==0){notifHold++;if(notifHold>85)notifDir=-1.f;}
            if(notifAlpha<=0.f){notifAlpha=0.f;showNotif=false;}
        }

        { float tgt[5]={hoveredBtn==BTN_PLAY?1.07f:1.f,hoveredBtn==BTN_DONATE?1.07f:1.f,1,1,1};
          for(int i=0;i<5;i++) btnScale[i]+=(tgt[i]-btnScale[i])*0.2f; }

        InvalidateRect(hwnd,NULL,FALSE); return 0;

    case WM_MOUSEMOVE:{
        int mx=GET_X_LPARAM(lp),my=GET_Y_LPARAM(lp);
        RECT rc; GetClientRect(hwnd,&rc);
        hoveredBtn=HitTest(mx,my,rc.right,rc.bottom);
        if(isDragging){
            POINT cur; GetCursorPos(&cur);
            SetWindowPos(hwnd,NULL,windowRect.left+(cur.x-dragStart.x),
                windowRect.top+(cur.y-dragStart.y),0,0,SWP_NOSIZE|SWP_NOZORDER);
        }
        return 0;
    }
    case WM_LBUTTONDOWN:{
        int mx=GET_X_LPARAM(lp),my=GET_Y_LPARAM(lp);
        RECT rc; GetClientRect(hwnd,&rc);
        if(my<36&&mx>58&&mx<rc.right-75){
            isDragging=true; GetCursorPos(&dragStart);
            GetWindowRect(hwnd,&windowRect); SetCapture(hwnd);
        }
        return 0;
    }
    case WM_LBUTTONUP:{
        int mx=GET_X_LPARAM(lp),my=GET_Y_LPARAM(lp);
        RECT rc; GetClientRect(hwnd,&rc);
        isDragging=false; ReleaseCapture();
        if(appState!=STATE_MAIN) return 0;

        BtnId hit=HitTest(mx,my,rc.right,rc.bottom);
        if(hit==BTN_CLOSE) PostQuitMessage(0);
        if(hit==BTN_MIN)   ShowWindow(hwnd,SW_MINIMIZE);
        if(hit==BTN_MAX){  isMaximized=!isMaximized;
                           ShowWindow(hwnd,isMaximized?SW_MAXIMIZE:SW_RESTORE); }
        if(hit==BTN_PLAY){
            SpawnBurst(200.f,(float)(rc.bottom/2));
            // Try to launch the game
            HINSTANCE res=ShellExecute(NULL,L"open",GAME_EXE,NULL,NULL,SW_SHOWNORMAL);
            if((INT_PTR)res<=32)
                Notify(L"\u25B6  Game not found. Check Settings for game path.");
            else
                Notify(L"\u25B6  Launching OG Fortnite \u2014 Get ready to drop!");
        }
        if(hit==BTN_DONATE){
            SpawnBurst((float)(rc.right/2),(float)(rc.bottom-60));
            ShellExecute(NULL,L"open",L"https://www.paypal.com",NULL,NULL,SW_SHOWNORMAL);
            Notify(L"\u2665  Opening donation page \u2014 Thank you!");
        }
        // Sidebar navigation
        if(hit==BTN_SIDE0){ sideState=STATE_HOME;     Notify(L"\u2302  Home"); }
        if(hit==BTN_SIDE1){ sideState=STATE_LIBRARY;  Notify(L"\u25A6  Library"); }
        if(hit==BTN_SIDE2){ sideState=STATE_FRIENDS;  Notify(L"\u2665  Friends"); }
        if(hit==BTN_SIDE3){ sideState=STATE_SETTINGS; Notify(L"\u2699  Settings"); }
        return 0;
    }
    case WM_DESTROY:
        KillTimer(hwnd,TIMER_MAIN); KillTimer(hwnd,TIMER_PLAYERS);
        PostQuitMessage(0); return 0;
    }
    return DefWindowProc(hwnd,msg,wp,lp);
}

// ════════════════════════════════════════════════════════════════════════════
//  WINMAIN
// ════════════════════════════════════════════════════════════════════════════
int WINAPI WinMain(HINSTANCE hInst,HINSTANCE,LPSTR,int){
    GdiplusStartupInput gsi; GdiplusStartup(&gdiplusToken,&gsi,NULL);
    WNDCLASSEX wc={}; wc.cbSize=sizeof(wc); wc.lpfnWndProc=WndProc;
    wc.hInstance=hInst; wc.lpszClassName=L"AuraLauncher";
    wc.hCursor=LoadCursor(NULL,IDC_ARROW); wc.hbrBackground=NULL;
    wc.style=CS_HREDRAW|CS_VREDRAW; RegisterClassEx(&wc);
    int sw=GetSystemMetrics(SM_CXSCREEN),sh=GetSystemMetrics(SM_CYSCREEN);
    hWnd=CreateWindowEx(WS_EX_APPWINDOW,L"AuraLauncher",L"Aura OG Fortnite Launcher",
        WS_POPUP|WS_VISIBLE,(sw-920)/2,(sh-600)/2,920,600,NULL,NULL,hInst,NULL);
    SetTimer(hWnd,TIMER_MAIN,16,NULL);
    SetTimer(hWnd,TIMER_PLAYERS,30000,NULL); // refresh player count every 30s
    StartFetches(); // kick off background fetches immediately
    ShowWindow(hWnd,SW_SHOW); UpdateWindow(hWnd);
    MSG msg;
    while(GetMessage(&msg,NULL,0,0)){TranslateMessage(&msg);DispatchMessage(&msg);}
    GdiplusShutdown(gdiplusToken); return 0;
}
