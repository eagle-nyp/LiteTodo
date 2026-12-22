// The edge icon reuses the board's desktop layer. Never persist its bounds as the list bounds.
POINT nearestEdge(POINT p){
    MONITORINFO mi={};mi.cbSize=sizeof(mi);GetMonitorInfoW(MonitorFromPoint(p,MONITOR_DEFAULTTONEAREST),&mi);
    RECT r=mi.rcWork;int gap=px(6),size=px(Badge);
    int l=r.left+gap,t=r.top+gap,right=r.right-size-gap,bottom=r.bottom-size-gap;
    int x=clamp(p.x,l,right),y=clamp(p.y,t,bottom);
    int nearX=x-l<right-x?l:right,nearY=y-t<bottom-y?t:bottom;
    if(abs(x-nearX)<=abs(y-nearY))x=nearX;else y=nearY;
    return {x,y};
}
void placeBadge(POINT p){
    dockPoint=nearestEdge(p);dockKnown=true;
    SetWindowPos(board,nullptr,dockPoint.x,dockPoint.y,px(Badge),px(Badge),SWP_NOZORDER|SWP_NOACTIVATE);
    presentBoard();repaint(board);
}
void foldBoard(){
    if(collapsed||drafting||logWin)return;
    stopDrag();GetWindowRect(board,&expandedRect);
    if(!dockKnown){
        wchar_t pos[64]={};
        if(!ready||!GetPrivateProfileStringW(L"Board",L"dock",L"",pos,64,ini)||swscanf(pos,L"%ld %ld",&dockPoint.x,&dockPoint.y)!=2){
            MONITORINFO mi={};mi.cbSize=sizeof(mi);GetMonitorInfoW(MonitorFromWindow(board,MONITOR_DEFAULTTONEAREST),&mi);
            dockPoint={mi.rcWork.right-px(Badge+6),(expandedRect.top+expandedRect.bottom-px(Badge))/2};
        }
    }
    collapsed=true;tracking=overCaption=overQuick=false;hover=hotTool=hotAction=-1;
    placeBadge(dockPoint);saveLayout();settle();
}
void showBoard(){
    if(collapsed){
        collapsed=dockHeld=dockMoved=tracking=false;
        auto r=expandedRect;SetWindowPos(board,nullptr,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_NOACTIVATE|SWP_NOZORDER);
        presentBoard();
    }
    if(ready)ShowWindow(board,SW_SHOWNOACTIVATE);
    repaint(board);settle();
}
bool badgeMessage(HWND w,UINT m,LPARAM b){
    switch(m){
    case WM_GETMINMAXINFO:((MINMAXINFO*)b)->ptMinTrackSize={px(Badge),px(Badge)};return true;
    case WM_MOUSEWHEEL:case WM_LBUTTONDBLCLK:return true;
    case WM_LBUTTONDOWN:dockHeld=true;dockMoved=false;grab={GET_X_LPARAM(b),GET_Y_LPARAM(b)};SetCapture(w);return true;
    case WM_MOUSEMOVE:
        if(!tracking){track(w,tracking);repaint(w);}
        if(dockHeld){
            int dx=GET_X_LPARAM(b)-grab.x,dy=GET_Y_LPARAM(b)-grab.y;
            if(dockMoved||abs(dx)+abs(dy)>px(4)){
                RECT r;GetWindowRect(w,&r);dockMoved=true;
                SetWindowPos(w,nullptr,r.left+dx,r.top+dy,0,0,SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER);
            }
        }return true;
    case WM_LBUTTONUP:
        if(dockHeld){bool moved=dockMoved;dockHeld=false;if(GetCapture()==w)ReleaseCapture();
            if(moved){RECT r;GetWindowRect(w,&r);placeBadge({r.left,r.top});saveLayout();settle();}else showBoard();}
        return true;
    case WM_CAPTURECHANGED:if(dockHeld){dockHeld=false;placeBadge(dockPoint);}return true;
    case WM_DISPLAYCHANGE:expandedRect=getLayout(false);placeBadge(dockPoint);return true;
    default:return false;
    }
}
