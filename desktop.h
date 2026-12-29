// The icon view is itself layered on Windows 11. Use siblings above it,
// not children of the icon list, and never reparent or restyle shell windows.
HWND surface,controller;
#ifdef PROBE
HWND testSurface;
#endif
HWND desktopSurface(){
#ifdef PROBE
    return testSurface;
#else
    HWND shell=GetShellWindow();DWORD pid=0;
    if(!shell||!GetWindowThreadProcessId(shell,&pid))return nullptr;
    auto usable=[pid](HWND h){
        DWORD owner=0;
        if(!h||!IsWindowVisible(h)||GetAncestor(h,GA_ROOT)!=h||
           !GetWindowThreadProcessId(h,&owner)||owner!=pid)return false;
        HWND view=FindWindowExW(h,nullptr,L"SHELLDLL_DefView",nullptr);
        return view&&GetWindowThreadProcessId(view,&owner)&&owner==pid&&
               FindWindowExW(view,nullptr,L"SysListView32",nullptr);
    };
    if(usable(shell))return shell;
    HWND worker=nullptr;
    while((worker=FindWindowExW(nullptr,worker,L"WorkerW",nullptr)))
        if(usable(worker))return worker;
    return nullptr;
#endif
}
constexpr DWORD paneStyle=WS_CHILD|WS_CLIPSIBLINGS|WS_CLIPCHILDREN;
#include "composition.h"
constexpr DWORD paneEx=WS_EX_NOREDIRECTIONBITMAP|WS_EX_LAYERED|WS_EX_NOPARENTNOTIFY|WS_EX_TOOLWINDOW;
bool composedPane(HWND w){
    return w&&(w==board||w==editor);
}
bool attachedPane(HWND w){
    return w&&surface&&GetParent(w)==surface&&GetAncestor(w,GA_ROOT)==surface&&
        (GetWindowLongPtrW(w,GWL_STYLE)&(WS_POPUP|WS_CHILD))==WS_CHILD;
}
bool aboveIcons(HWND w){
    if(!attachedPane(w))return false;
#ifdef PROBE
    HWND view=FindWindowExW(surface,nullptr,L"STATIC",nullptr);
    if(!view)return true; // The single-process fixture has no icon sibling.
#else
    HWND view=FindWindowExW(surface,nullptr,L"SHELLDLL_DefView",nullptr);
    if(!view)return false;
#endif
    for(HWND h=GetWindow(w,GW_HWNDNEXT);h;h=GetWindow(h,GW_HWNDNEXT))if(h==view)return true;
    return false;
}
HWND createPane(const wchar_t *cls,int x,int y,int width,int height){
    if(!surface||!IsWindow(surface))return nullptr;
    // Create the pane as a direct child in the host's DPI context from birth.
    auto hostDpi=GetWindowDpiAwarenessContext(surface);
    if(!hostDpi){displayError("HostDpi",GetLastError());return nullptr;}
    auto previous=SetThreadDpiAwarenessContext(hostDpi);
    if(!previous){displayError("ThreadDpi",GetLastError());return nullptr;}
    SetLastError(0);
    HWND w=CreateWindowExW(paneEx,cls,L"轻待办",paneStyle,x,y,width,height,surface,nullptr,app,nullptr);
    DWORD error=GetLastError();SetThreadDpiAwarenessContext(previous);
    if(!w){displayError("CreateChild",error);return nullptr;}
    auto fail=[w](const char *stage,DWORD code)->HWND{
        displayError(stage,code);DestroyWindow(w);return nullptr;
    };
    if(!AreDpiAwarenessContextsEqual(GetWindowDpiAwarenessContext(w),hostDpi))return fail("DpiMismatch",0);
    if(!attachedPane(w))return fail("ChildParent",0);
    // A non-layered child clips out the wallpaper under its entire rectangle.
    // Keep HWND opacity at 100%; only DComp pixels control background vs. text.
    if(!SetLayeredWindowAttributes(w,0,255,LWA_ALPHA))return fail("LayerAlpha",GetLastError());
    if(!SetWindowPos(w,HWND_TOP,0,0,0,0,SWP_NOSIZE|SWP_NOMOVE|SWP_NOACTIVATE|SWP_NOOWNERZORDER))
        return fail("Position",GetLastError());
    if(!aboveIcons(w))return fail("IconOrder",0);
    return w;
}
bool revealPane(HWND w){
    if(attachedPane(w)&&SetWindowPos(w,HWND_TOP,0,0,0,0,SWP_SHOWWINDOW|SWP_NOACTIVATE|SWP_NOOWNERZORDER|
        SWP_NOMOVE|SWP_NOSIZE)&&aboveIcons(w))return true;
    if(w)ShowWindow(w,SW_HIDE);
    return false;
}
// The layout file, monitor bounds, cursor and GetWindowRect use screen pixels.
// Only child placement is relative to the desktop host (possibly negative origin).
bool placePane(HWND pane,int x,int y,int w,int h,UINT extra=0){
    POINT pt={x,y};
    if(!attachedPane(pane)||!ScreenToClient(surface,&pt))return false;
    return SetWindowPos(pane,nullptr,pt.x,pt.y,w,h,SWP_NOZORDER|SWP_NOACTIVATE|extra)!=FALSE;
}
// A hidden window of our own receives broadcasts and owns tray menus/dialogs.
// Giving a desktop child to MessageBox could disable its Explorer root.
LRESULT CALLBACK controlProc(HWND w,UINT m,WPARAM a,LPARAM b){
    if(ready&&board&&(m==TrayMsg||m==WM_DISPLAYCHANGE||m==WM_TIMECHANGE||
       m==WM_POWERBROADCAST||m==WM_CLOSE||(explorerMsg&&m==explorerMsg)))
        return SendMessageW(board,m,a,b);
    return DefWindowProcW(w,m,a,b);
}
