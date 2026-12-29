#include "store.h"
#include <windowsx.h>
#include <shellapi.h>
#include <math.h>
#ifdef PROBE
#include <psapi.h>
#endif

constexpr wchar_t ClassName[]=L"LiteTodo.Board.1", HistoryClass[]=L"LiteTodo.Log.1";
constexpr UINT TrayMsg=WM_APP+1, SaveText=WM_APP+3, CommitBlur=WM_APP+4;
constexpr int Row=32, Top=100, HistTop=112, HistRow=51, Tool=29, Action=27;
constexpr int QuickY=55,FieldH=36,Margin=14,EditorH=123,LogH=HistTop+HistRow*PageSize+51,Badge=34;
constexpr wchar_t EditorClass[]=L"LiteTodo.Editor.2";
int clamp(int v,int lo,int hi){return v<lo?lo:v>hi?hi:v;}
int dpi=96;
int px(int x){return MulDiv(x,dpi,96);}
int dip(int x){return MulDiv(x,96,dpi);}
struct Colors {COLORREF bg,field,fg,muted,accent,tint,border,hover,danger;};
const Colors light={RGB(250,251,252),RGB(240,243,246),RGB(30,39,47),RGB(91,104,117),RGB(13,113,90),RGB(215,242,231),RGB(218,224,228),RGB(237,241,244),RGB(174,65,57)};
const Colors dark={RGB(29,32,38),RGB(40,44,51),RGB(246,248,250),RGB(168,177,188),RGB(142,228,198),RGB(42,69,66),RGB(62,68,78),RGB(37,41,48),RGB(247,159,149)};
Colors c=light;
struct Settings {int x,y,w=308,h=438,locked=0,night=1,alpha=255,size=14;} cfg;
HWND board,edit,editor,logWin,searchBox;
HINSTANCE app;
HBRUSH fieldBrush;
HICON icon,badgeIcon,trayIcon;
constexpr int HandSize=20; // DIP canvas; visible open hand is about half of a 32 DIP row.
HCURSOR openHand,heldHand;
HFONT body,strike,small,title,symbol,heading,caption,glyph,counter,entryFont;
WNDPROC defaultEdit;
Store db;
History history;
Buffer<unsigned> dateList;
Buffer<int> order;
wchar_t journal[MAX_PATH],ini[MAX_PATH],sortFile[MAX_PATH];
unsigned editing,justAdded;
bool blurPending,saving;
int first,hover=-1,logHover=-1,hotTool=-1,hotAction=-1;
bool drafting,collapsed,overCaption,quick,calendarOpen,overQuick;
RECT expandedRect;
POINT dockPoint,grab;
bool dockKnown,dockHeld,dockMoved;
struct Drag {int from=-1,to=-1,startY=0,scroll=0;bool active=false;} drag;
wchar_t quickDraft[MaxText+1]={};
int dateOffset,calendarHover=-1,detail=-1,detailLine,detailMax,logHot=-1,editorHot=-1;
int logRowH=HistRow;
bool editorTracking;
UINT explorerMsg;
bool ready,tracking,logTracking,composing;
bool resizing;
POINT resizeStart;
RECT resizeRect;
#include "desktop.h"

HFONT font(int height,int weight=400,bool line=false,const wchar_t *face=L"Microsoft YaHei UI") {
    return CreateFontW(-px(height),0,0,0,weight,FALSE,FALSE,line,DEFAULT_CHARSET,0,0,ANTIALIASED_QUALITY,0,face);
}
void fonts(bool destroy=false) {
    HFONT prev[]={body,strike,small,title,symbol,heading,caption,glyph,counter,entryFont};
    if(!destroy){
        body=font(cfg.size);strike=font(cfg.size,400,true);small=font(13);
        title=font(14,600);symbol=font(12,400,false,L"Segoe MDL2 Assets");heading=font(16,600);
        counter=font(9,400,false,L"Segoe UI");entryFont=font(cfg.size<15?15:cfg.size);
        caption=font(12);glyph=font(15,400,false,L"Segoe MDL2 Assets");
        if(edit)SendMessageW(edit,WM_SETFONT,(WPARAM)body,TRUE);
        if(searchBox)SendMessageW(searchBox,WM_SETFONT,(WPARAM)small,TRUE);
    }
    for(auto f:prev)if(f)DeleteObject(f);
}
void theme(){
    c=cfg.night?dark:light;
    if(fieldBrush)DeleteObject(fieldBrush);
    fieldBrush=CreateSolidBrush(c.field);
    if(board)RedrawWindow(board,nullptr,nullptr,RDW_INVALIDATE|RDW_ALLCHILDREN);
}
RECT box(int x,int y,int w,int h){return {px(x),px(y),px(x+w),px(y+h)};}
void block(HDC dc,int x,int y,int w,int h,COLORREF color,int radius=0,COLORREF edge=CLR_INVALID){
    RECT r=box(x,y,w,h);auto brush=CreateSolidBrush(color);
    if(!radius)FillRect(dc,&r,brush);
    else {
        HPEN pen=CreatePen(PS_SOLID,1,edge==CLR_INVALID?color:edge);
        auto p=SelectObject(dc,pen),b=SelectObject(dc,brush);
        RoundRect(dc,r.left,r.top,r.right,r.bottom,px(radius*2),px(radius*2));
        SelectObject(dc,b);SelectObject(dc,p);DeleteObject(pen);
    }
    DeleteObject(brush);
}
void text(HDC dc,HFONT f,COLORREF color,const wchar_t *s,int x,int y,int w,int h,UINT align=DT_LEFT){
    RECT r=box(x,y,w,h);auto old=SelectObject(dc,f);SetTextColor(dc,color);
    DrawTextW(dc,s,-1,&r,DT_SINGLELINE|DT_VCENTER|DT_NOPREFIX|DT_END_ELLIPSIS|align);
    SelectObject(dc,old);
}
int width(HWND w){RECT r;GetClientRect(w,&r);return dip(r.right);}
int height(HWND w){RECT r;GetClientRect(w,&r);return dip(r.bottom);}
int visible(){return clamp((height(board)-Top-9)/Row,1,200);}
int maxFirst(){int n=order.count-visible();return n>0?n:0;}
void repaint(HWND w){if(w)InvalidateRect(w,nullptr,FALSE);}
void warn(HWND owner,const wchar_t *s){
    if(owner&&(owner==board||owner==editor))owner=controller;
    MessageBoxW(owner,s,L"轻待办  ·  LiteTodo",MB_OK|MB_ICONWARNING);
}

// Read legacy order once. Never create, overwrite or remove a user's old file.
bool importLegacyOrder(){
    if(db.hasOrder||!db.active.count)return true;
    HANDLE f=CreateFileW(sortFile,GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,0,nullptr);
    if(f==INVALID_HANDLE_VALUE)return GetLastError()==ERROR_FILE_NOT_FOUND;
    LARGE_INTEGER len={};DWORD got=0;bool ok=false;
    if(GetFileSizeEx(f,&len)&&len.QuadPart>=8&&len.QuadPart%4==0&&len.QuadPart<=16*1024*1024){
        DWORD bytes=len.LowPart;auto data=(unsigned*)malloc(bytes);
        if(data&&ReadFile(f,data,bytes,&got,nullptr)&&got==bytes&&data[0]==0x314f544c&&data[1]==bytes/4-2){
            ok=db.applyOrder(data+2,(int)data[1])&&db.writeOrder(db.active.v,db.active.count);
        }
        free(data);
    }
    CloseHandle(f);return ok;
}
int previewIndex(int pos){
    if(!drag.active)return pos;
    if(pos==drag.to)return drag.from;
    if(pos>=drag.from&&pos<drag.to)return pos+1;
    if(pos>drag.to&&pos<=drag.from)return pos-1;
    return pos;
}
bool saveOrder(){
    int n=order.count;if(!n||n!=db.active.count||n>MaxOrder)return false;
    auto rows=(Entry*)malloc(n*sizeof(Entry));if(!rows)return false;
    for(int i=0;i<n;i++)rows[n-1-i]=db.active.v[order.v[previewIndex(i)]];
    if(!db.writeOrder(rows,n)){free(rows);return false;}
    free(db.active.v);db.active.v=rows;db.active.cap=n;return true;
}
HCURSOR rowCursor(int x,int y);
void stopDrag(){
    if(drag.from<0)return;
    drag={};KillTimer(board,4);if(GetCapture()==board)ReleaseCapture();repaint(board);
    if(ready&&GetCursor()==heldHand){
        POINT p;HCURSOR next=nullptr;
        if(GetCursorPos(&p)&&WindowFromPoint(p)==board&&ScreenToClient(board,&p))next=rowCursor(dip(p.x),dip(p.y));
        SetCursor(next?next:LoadCursorW(nullptr,IDC_ARROW));
    }
}
void refresh(){
    stopDrag();
    order.count=0;
    for(int done=0;done<=1;++done){
        for(int i=db.active.count-1;i>=0;--i)if((db.active.v[i].done!=0)==done && !order.push(i)){
            warn(board,L"内存不足，无法显示全部待办。数据已保留，请重新打开轻待办。");break;
        }
    }
    first=clamp(first,0,maxFirst());hover=hotAction=-1;repaint(board);
}
int toolStart(int w){return w-10-4*Tool;}
int actionStart(int w){return w-10-3*Action;}
void toolGlyph(HDC dc,int x,int y,int side,const wchar_t *glyph,bool hot,COLORREF ink){
    if(hot)block(dc,x+2,y+2,side-4,side-4,cfg.night?RGB(74,74,74):RGB(208,210,211),6);
    text(dc,symbol,ink,glyph,x,y,side,side,DT_CENTER);
}
// Shared visual primitives for the desktop, entry dialog and history window.
void closeButton(HDC dc,int w,bool hot){toolGlyph(dc,w-45,14,30,L"\uE711",hot,hot?c.danger:c.muted);}
void paneTitle(HDC dc,const wchar_t *iconText,const wchar_t *label,int w,bool hot){
    text(dc,glyph,c.accent,iconText,18,13,21,32,DT_CENTER);
    text(dc,title,c.fg,label,47,12,110,33);closeButton(dc,w,hot);
}
void quickField(HDC dc,int x,int y,int w,bool focused){
    block(dc,x,y,w,FieldH,c.field);
    text(dc,symbol,c.accent,L"\uE710",x+6,y,23,FieldH,DT_CENTER);
    if(!focused)text(dc,*quickDraft?body:small,*quickDraft?c.fg:c.muted,*quickDraft?quickDraft:L"快速添加待办",x+32,y,w-68,FieldH);
    text(dc,symbol,focused||*quickDraft?c.accent:c.muted,L"\uE751",x+w-31,y,25,FieldH,DT_CENTER);
}
int numberWidth(){return order.count>=1000?48:order.count>=100?39:32;}
bool covered(const RECT &r,int y,int height){return r.bottom>px(y)&&r.top<px(y+height);}
void drawBoard(HDC dc,int w,int h,const RECT &overlay){
    COLORREF normal=cfg.night?RGB(206,211,218):RGB(71,78,88);
    if(!covered(overlay,8,24))text(dc,heading,c.fg,L"今日待办",16,8,toolStart(w)-18,24);
    SYSTEMTIME now;GetLocalTime(&now);wchar_t date[48];
    swprintf(date,48,L"%u 月 %u 日   周%lc",now.wMonth,now.wDay,L"日一二三四五六"[now.wDayOfWeek]);
    if(!covered(overlay,30,19))text(dc,caption,normal,date,16,30,w-32,19);
    if(!quick&&!covered(overlay,QuickY,FieldH))quickField(dc,Margin,QuickY,w-2*Margin,false);
    if((tracking||overCaption||!order.count)&&!covered(overlay,7,Tool)){
        const wchar_t *icons[]={L"\uE710",cfg.locked?L"\uE77A":L"\uE718",L"\uE81C",L"\uE711"};
        for(int k=0;k<4;++k){
            COLORREF ink=hotTool==k?(k==3?c.danger:c.fg):(k==1&&cfg.locked?c.accent:normal);
            toolGlyph(dc,toolStart(w)+k*Tool,7,Tool,icons[k],hotTool==k,ink);
        }
    }
    for(int j=0;j<visible()&&j+first<order.count;j++){
        int y=Top+j*Row,pos=first+j,index=previewIndex(pos),left=numberWidth();auto &e=db.active.v[order.v[index]];
        // Ignore empty row padding when deciding which text the dialog covers.
        int pad=(Row-cfg.size)/2-1;
        if(covered(overlay,y+pad,Row-2*pad))continue;
        bool hot=j==hover&&!drag.active,moving=drag.active&&pos==drag.to;
        if(hot)block(dc,7,y+1,w-14,Row-2,cfg.night?RGB(48,48,48):RGB(226,226,226),7);
        bool added=justAdded==e.id&&!hot&&!drag.active;
        if(added)block(dc,7,y+1,w-14,Row-2,c.tint,7);
        if(moving){
            block(dc,9,y+2,w-16,Row-4,c.tint,7,c.accent);
            int lineY=drag.to>drag.from?y+Row:y-1;
            block(dc,12,lineY,w-24,1,c.accent);block(dc,10,lineY-1,4,4,c.accent,2);
        }
        wchar_t num[16];swprintf(num,16,L"%d",index+1);
        text(dc,caption,e.done?c.muted:c.accent,num,8,y,left-10,Row,DT_CENTER);
        text(dc,e.done?strike:body,e.done?c.muted:c.fg,e.text,left,y,(hot?actionStart(w)-4:moving||added?w-38:w-14)-left,Row);
        if(added)text(dc,symbol,c.accent,L"\uE73E",w-38,y,26,Row,DT_CENTER);
        if(moving)for(int k=0;k<6;k++)block(dc,w-27+4*(k%2),y+11+4*(k/2),2,2,c.accent,1);
        if(hot){
            const wchar_t *actions[]={e.done?L"\uE7A7":L"\uE73E",L"\uE70F",L"\uE74D"};
            for(int k=0;k<3;++k){
                COLORREF ink=hotAction==k?(k==0?c.accent:k==2?c.danger:c.fg):normal;
                toolGlyph(dc,actionStart(w)+k*Action,y+3,Action,actions[k],hotAction==k,ink);
            }
        }
    }
    if(maxFirst()&&tracking){
        int track=visible()*Row,thumb=clamp(track*visible()/order.count,14,track);
        block(dc,w-5,Top+(track-thumb)*first/maxFirst(),2,thumb,c.muted,1);
    }
    if(!cfg.locked&&(tracking||overCaption))for(int j=0;j<3;j++)block(dc,w-8-j*3,h-8+j,1,1,c.muted);
}
constexpr int DateRows=9,DateTop=107,DateRow=31;
unsigned dateAt(int i){return i==0?0:dateList.v[dateList.count-i];}
int dateCount(){return clamp(dateList.count+1,1,DateRows);}
void dateLabel(unsigned d,wchar_t *label){if(d)formatDate(d,label);else wcscpy(label,L"全部日期");}
void drawCalendar(HDC dc,int w){
    int x=w-178,n=dateCount();
    block(dc,x,DateTop-5,158,n*DateRow+10,c.field,10,c.border);
    for(int i=0;i<n;i++){
        unsigned d=dateAt(i+dateOffset);bool chosen=d==history.date;int y=DateTop+i*DateRow;
        if(chosen||i==calendarHover)block(dc,x+5,y,146,DateRow-1,chosen?c.tint:c.hover,6);
        wchar_t label[16];dateLabel(d,label);text(dc,small,chosen?c.accent:c.fg,label,x+15,y,105,DateRow);
        if(chosen)text(dc,symbol,c.accent,L"\uE73E",x+120,y,22,DateRow,DT_CENTER);
    }
    if(n<dateList.count+1){int track=n*DateRow,thumb=clamp(track*n/(dateList.count+1),12,track);
        block(dc,w-25,DateTop+(track-thumb)*dateOffset/(dateList.count+1-n),2,thumb,c.muted,1);}
}
// Explicit line breaks also handle a single unbroken URL or 500 Chinese characters.
void drawDetail(HDC dc,const wchar_t *s,int w,int h){
    auto old=SelectObject(dc,small);SetTextColor(dc,c.fg);
    int starts[MaxText+1]={},lines=0,remaining=(int)wcslen(s);
    while(remaining>0){
        int fit=0;SIZE size={};
        GetTextExtentExPointW(dc,s+starts[lines],remaining,px(w-56),&fit,nullptr,&size);
        if(fit<1)fit=1;
        if(fit<remaining&&IS_HIGH_SURROGATE(s[starts[lines]+fit-1]))fit=fit>1?fit-1:2;
        starts[lines+1]=starts[lines]+fit;++lines;remaining-=fit;
    }
    int top=HistTop+64,available=(h-top-53)/21;
    detailMax=clamp(lines-available,0,MaxText);detailLine=clamp(detailLine,0,detailMax);
    for(int i=detailLine;i<lines&&i<detailLine+available;++i)
        TextOutW(dc,px(25),px(top+21*(i-detailLine)),s+starts[i],starts[i+1]-starts[i]);
    if(detailMax){int track=available*21,thumb=track*available/lines;
        block(dc,w-20,top+(track-thumb)*detailLine/detailMax,2,thumb,c.muted,1);}
    SelectObject(dc,old);
}
void drawLog(HDC dc,int w,int h){
    paneTitle(dc,L"\uE81C",L"待办历史",w,logHot==1);
    const wchar_t *labels[]={L"全部",L"已完成",L"已删除"};
    const char filter[]={0,'C','D'};
    block(dc,w-258,13,198,32,c.field,9);
    for(int i=0;i<3;++i){int x=w-255+i*64;bool on=history.kind==filter[i];
        if(on||logHot==10+i)block(dc,x,16,64,26,on?c.tint:c.hover,7);
        text(dc,small,on?c.accent:c.muted,labels[i],x,16,64,26,DT_CENTER);
    }
    block(dc,20,59,w-208,FieldH,c.field);
    text(dc,symbol,c.muted,L"\uE721",27,59,23,36,DT_CENTER);
    block(dc,w-178,59,158,FieldH,c.field);
    wchar_t date[16];dateLabel(history.date,date);
    text(dc,symbol,c.muted,L"\uE787",w-169,59,23,36,DT_CENTER);
    text(dc,small,c.fg,date,w-142,59,98,36);
    text(dc,symbol,c.muted,calendarOpen?L"\uE70E":L"\uE70D",w-49,59,20,36,DT_CENTER);
    if(!history.count){
        text(dc,glyph,c.muted,L"\uE81C",0,h/2-23,w,30,DT_CENTER);
        text(dc,small,c.muted,history.total||*history.query||history.date||history.kind?L"没有匹配的记录":L"完成和删除的待办会保留在这里",0,h/2+7,w,31,DT_CENTER);
    }
    for(int j=0;j<history.count;++j){
        auto &e=history.rows[j];int y=HistTop+j*logRowH;bool done=e.op=='C';
        if(detail>=0&&j!=detail)continue;
        if(detail>=0)y=HistTop;
        if(j==logHover&&detail<0)block(dc,12,y,w-24,logRowH,c.hover,9);
        if(j>0&&j!=logHover&&j-1!=logHover&&detail<0)block(dc,62,y,w-83,1,c.border);
        block(dc,21,y+11,29,29,done?c.tint:(cfg.night?RGB(67,47,49):RGB(252,231,228)),14);
        text(dc,symbol,done?c.accent:c.danger,done?L"\uE73E":L"\uE74D",21,y+11,29,29,DT_CENTER);
        text(dc,small,c.fg,detail<0?e.item.text:L"记录详情",62,y+4,w-172,23);
        wchar_t buf[64];formatDate(e.date,date);
        swprintf(buf,64,L"%ls    %ls   %02u:%02u",done?L"已完成":L"已删除",date,e.time/10000,e.time/100%100);
        text(dc,caption,c.muted,buf,62,y+25,w-160,21);
        int i=db.find(e.item.id);bool present=i>=0&&!db.active.v[i].done;
        if(detail>=0){
            drawDetail(dc,e.item.text,w,h);
            text(dc,small,c.accent,L"返回列表",w-94,y+9,74,32,DT_CENTER);
        }else if(present)text(dc,small,c.muted,L"待办中",w-92,y+10,72,30,DT_CENTER);
        else {
            if(logHot==20+j)block(dc,w-92,y+11,72,29,c.tint,8);
            text(dc,symbol,c.accent,L"\uE7A7",w-84,y+10,20,31,DT_CENTER);
            text(dc,caption,c.accent,L"恢复",w-59,y+10,38,31);
        }
    }
    block(dc,20,h-47,w-40,1,c.border);
    wchar_t count[56];swprintf(count,56,L"共 %d 条记录",history.total);
    text(dc,caption,c.muted,count,22,h-41,w-210,30);
    if(detail<0){
        swprintf(count,56,L"%d  /  %d",history.page+1,history.total?(history.total-1)/PageSize+1:1);
        text(dc,small,c.muted,count,w-131,h-41,78,30,DT_CENTER);
        toolGlyph(dc,w-162,h-41,30,L"\uE76B",logHot==3&&history.page,history.page?c.fg:c.muted);
        toolGlyph(dc,w-51,h-41,30,L"\uE76C",logHot==4&&(history.page+1)*PageSize<history.total,(history.page+1)*PageSize<history.total?c.fg:c.muted);
    }
    if(calendarOpen)drawCalendar(dc,w);
}
// Draw into a premultiplied DIB, so a faint panel can still have white text.
// No wallpaper capture, blur service, persistent backbuffer or polling loop.
void drawPane(HDC dc,bool isEditor,int w,int h);
DWORD mixPixel(DWORD a,DWORD b,int weight){
    DWORD rb=((a&0xff00ff)*(256-weight)+(b&0xff00ff)*weight+0x800080)>>8;
    DWORD ag=(((a>>8)&0xff00ff)*(256-weight)+((b>>8)&0xff00ff)*weight+0x800080);
    return (rb&0xff00ff)|(ag&0xff00ff00);
}
// Replace the square fill's perimeter in premultiplied space. The two coverage
// ramps are separated by 1.25 DIP on focus, including around the four corners.
void roundOutline(DWORD *bits,int w,int h,RECT bounds,float radius,float pen,DWORD line,DWORD outside){
    int l=bounds.left,t=bounds.top,r=bounds.right,b=bounds.bottom;
    if(l<0||t<0||r>w||b>h||r<=l||b<=t)return;
    int band=(int)ceilf(radius);
    for(int y=t;y<b;y++){
        float ey=(y-t<b-1-y?y-t:b-1-y)+.5f;
        for(int x=l;x<r;x++){
            float ex=(x-l<r-1-x?x-l:r-1-x)+.5f;
            if(x==l+band&&r-l>2*band+1&&ey>=pen+.5f){x=r-1-band;continue;}
            float d=ex<ey?ex:ey;
            if(ex<radius&&ey<radius){float dx=radius-ex,dy=radius-ey;d=radius-sqrtf(dx*dx+dy*dy);}
            if(d>=pen+.5f)continue;
            DWORD &p=bits[y*w+x];
            int outer=clamp(int((d+.5f)*256),0,256),inner=clamp(int((d-pen+.5f)*256),0,256);
            p=mixPixel(outside,mixPixel(line,p,inner),outer);
        }
    }
}
DWORD solid(COLORREF color){return 0xff000000u|RGB(GetBValue(color),GetGValue(color),GetRValue(color));}
void outlineField(DWORD *bits,int w,int h,RECT bounds,bool focused,DWORD outside){
    float scale=dpi/96.f;
    roundOutline(bits,w,h,bounds,9.5f*scale,focused?1.25f*scale:1.f,solid(focused?c.accent:c.border),outside);
}
// Both HWNDs are layered. Draw the backdrop only once at the dialog's actual
// screen position; stacking two 40% backgrounds would produce 64% opacity.
void clearUnderDialog(DWORD *bits,int w,int h,const RECT &r,float radius){
    int bottom=clamp(r.bottom,0,h);
    for(int y=clamp(r.top,0,h);y<bottom;y++){
        float edge=(y-r.top<r.bottom-1-y?y-r.top:r.bottom-1-y)+.5f;
        float dy=radius-edge;
        int inset=dy>0?(int)ceilf(radius-sqrtf(radius*radius-dy*dy)):0;
        int left=clamp(r.left+inset,0,w),right=clamp(r.right-inset,0,w);
        if(right>left)memset(bits+y*w+left,0,(right-left)*sizeof(DWORD));
    }
}
void compose(HDC dc,DWORD *bits,int w,int h,HWND win){
    if(win==board&&collapsed){
        memset(bits,0,w*h*4);
        DrawIconEx(dc,0,0,badgeIcon?badgeIcon:icon,w,h,0,nullptr,DI_NORMAL);GdiFlush();
        if(!tracking&&!dockHeld)for(int i=0;i<w*h;i++)bits[i]=mixPixel(0,bits[i],207);
        return;
    }
    bool inlineBox=win==editor&&quick,modal=win==editor&&!quick;
    bool night=cfg.night;
    int opacity=cfg.alpha;
    RECT overlay={};
    if(win==board&&drafting&&!quick&&GetWindowRect(editor,&overlay)){
        MapWindowPoints(nullptr,board,(POINT*)&overlay,2);
        if(overlay.right<=0||overlay.left>=w||overlay.bottom<=0||overlay.top>=h)overlay={};
    }
    int base=night?24:250;
    RECT all={0,0,w,h};auto brush=CreateSolidBrush(RGB(base,base,base));
    FillRect(dc,&all,brush);DeleteObject(brush);SetBkMode(dc,TRANSPARENT);
    if(win==board)drawBoard(dc,dip(w),dip(h),overlay);else drawPane(dc,win==editor,dip(w),dip(h));
    GdiFlush();
    int fieldTop=px(win==board?QuickY:win==editor?38:59),fieldBottom=fieldTop+px(win==editor?42:FieldH);
    int inset=px(win==board?Margin:win==editor?15:20);
    int dropTop=px(DateTop-5),dropBottom=px(DateTop+dateCount()*DateRow+5),dropLeft=w-px(178);
    DWORD plain=base*0x10101u,flat=(DWORD(opacity)<<24)+((base*opacity+127)/255)*0x10101u;
    for(int y=0;y<h;y++){
        for(int x=0;x<w;x++){
            DWORD &v=bits[y*w+x];
            if((v&0xffffffu)==plain){v=flat;continue;}
            int r=(v>>16)&255,g=(v>>8)&255,b=v&255;
            int peak=night?clamp(r,g,255):clamp(r,0,g);
            peak=night?clamp(peak,b,255):clamp(peak,0,b);
            int ink=clamp(abs(peak-base)*255/190,0,255);
            int floor=opacity;
            if(inlineBox||(y>=fieldTop&&y<fieldBottom&&x>=inset&&x<w-inset))floor=clamp(floor,154,255);
            if(win==logWin&&calendarOpen&&x>=dropLeft&&y>=dropTop&&y<dropBottom)floor=clamp(floor,228,255);
            int alpha=floor+(255-floor)*ink/255;
            int offset=base*(255-alpha)/255;
            v=(DWORD(alpha)<<24)|(clamp(r-offset,0,alpha)<<16)|(clamp(g-offset,0,alpha)<<8)|clamp(b-offset,0,alpha);
        }
    }
    int dw=dip(w);
    if(inlineBox)outlineField(bits,w,h,all,true,0);
    else if(modal)outlineField(bits,w,h,box(15,38,dw-30,42),drafting,flat);
    else if(win==logWin){
        outlineField(bits,w,h,box(20,59,dw-208,FieldH),GetFocus()==searchBox,flat);
        outlineField(bits,w,h,box(dw-178,59,158,FieldH),calendarOpen||logHot==2,flat);
    }else if(!quick){
        if(!covered(overlay,QuickY,FieldH))outlineField(bits,w,h,box(Margin,QuickY,dw-2*Margin,FieldH),overQuick,flat);
        if(drafting)for(int i=0;i<w*h;i++)if(bits[i]!=flat)bits[i]=mixPixel(bits[i],flat,64);
    }
    if(!inlineBox){
        DWORD line=night?0xff535e6c:0xffc1c9d0;
        line=mixPixel(0,line,clamp(opacity+70,145,256));
        float radius=13.f*dpi/96;
        roundOutline(bits,w,h,all,radius,.65f*dpi/96,line,0);
        if(overlay.bottom>overlay.top)clearUnderDialog(bits,w,h,overlay,radius);
    }
}
bool presentWindow(HWND win){
    if(composedPane(win)&&!attachedPane(win)){
        if(IsWindowVisible(win))ShowWindow(win,SW_HIDE);
        return false;
    }
    // The graphics device may still be unavailable for a moment after resume.
    if(composedPane(win)&&!gpu.compositor.p&&!gpu.start()){gpu.stop();return false;}
    RECT r;GetWindowRect(win,&r);SIZE s={r.right-r.left,r.bottom-r.top};
    if(s.cx<=0||s.cy<=0||IsIconic(win))return false;
    BITMAPINFO bi={};auto &hdr=bi.bmiHeader;hdr.biSize=sizeof(hdr);hdr.biWidth=s.cx;
    hdr.biHeight=-s.cy;hdr.biPlanes=1;hdr.biBitCount=32;
    HDC dc=CreateCompatibleDC(nullptr);void *pixels=nullptr;
    auto image=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&pixels,nullptr,0);
    if(!image){DeleteDC(dc);return false;}
    auto prev=SelectObject(dc,image);auto bits=(DWORD*)pixels;
    compose(dc,bits,s.cx,s.cy,win);
    bool result=false;
    if(composedPane(win)){
        result=(win==board?boardFrame:editFrame).submit(win,bits,s.cx,s.cy);
    }else{
        POINT from={0,0};BLENDFUNCTION blend={AC_SRC_OVER,0,255,AC_SRC_ALPHA};
        result=UpdateLayeredWindow(win,nullptr,nullptr,&s,dc,&from,0,&blend,ULW_ALPHA)!=FALSE;
    }
    SelectObject(dc,prev);DeleteObject(image);DeleteDC(dc);return result;
}
bool presentBoard(){return presentWindow(board);}
// Commit and Present only verify submission, not final desktop visibility.
bool initialFrame(){
    if(!aboveIcons(board)||!IsWindowVisible(board))return displayError("VisibleAboveIcons",0);
    if(!presentBoard())return displayError("VisibleFrame",0);
    HRESULT hr=gpu.compositor->WaitForCommitCompletion();
    if(FAILED(hr))return displayError("WaitForCommit",hr);
    return true;
}
void drawEditor(HDC dc,int w){
    if(quick){quickField(dc,0,0,w,true);return;}
    text(dc,symbol,c.accent,editing?L"\uE70F":L"\uE710",12,5,18,30,DT_CENTER);
    text(dc,caption,c.fg,editing?L"编辑待办":L"添加待办",34,5,w-80,30);
    toolGlyph(dc,w-34,5,30,L"\uE711",editorHot==1,editorHot==1?c.danger:c.muted);
    block(dc,15,38,w-30,42,c.field);
    wchar_t n[24];swprintf(n,24,L"%d / %d",GetWindowTextLengthW(edit),MaxText);
    text(dc,counter,c.muted,n,17,86,w-155,26);
    block(dc,w-69,86,54,26,editorHot==2?c.accent:c.tint,7);
    text(dc,caption,editorHot==2?c.bg:c.accent,L"保存",w-69,86,54,26,DT_CENTER);
    if(editorHot==3)block(dc,w-119,86,46,26,c.field,7);
    text(dc,caption,editorHot==3?c.fg:c.muted,L"取消",w-119,86,46,26,DT_CENTER);
}
// UpdateLayeredWindow does not composite child HWNDs. Keep the native EDIT for
// keyboard/IME, selection and scrolling; mirror its measured contents into the DIB.
void drawInput(HDC dc,HWND child){
    if(!child)return;
    RECT r;GetWindowRect(child,&r);MapWindowPoints(nullptr,GetParent(child),(POINT*)&r,2);
    wchar_t s[MaxText+1];int n=GetWindowTextW(child,s,MaxText+1);bool focused=GetFocus()==child;
    int saved=SaveDC(dc);IntersectClipRect(dc,r.left,r.top,r.right,r.bottom);
    SelectObject(dc,(HFONT)SendMessageW(child,WM_GETFONT,0,0));
    TEXTMETRICW tm;GetTextMetricsW(dc,&tm);int y=(r.top+r.bottom-tm.tmHeight)/2;
    DWORD a=0,b=0;SendMessageW(child,EM_GETSEL,(WPARAM)&a,(LPARAM)&b);
    int origin=r.left+1;
    if(n){
        auto pos=SendMessageW(child,EM_POSFROMCHAR,0,0);if(pos!=-1)origin=r.left+GET_X_LPARAM(pos);
        SetTextColor(dc,c.fg);TextOutW(dc,origin,y,s,n);
        if(focused&&b>a&&b<=(DWORD)n){
            SIZE left={},right={};GetTextExtentPoint32W(dc,s,a,&left);GetTextExtentPoint32W(dc,s,b,&right);
            RECT sel={origin+left.cx,y,origin+right.cx,y+tm.tmHeight};
            SetBkColor(dc,c.accent);SetTextColor(dc,c.bg);ExtTextOutW(dc,origin,y,ETO_CLIPPED|ETO_OPAQUE,&sel,s,n,nullptr);
        }
    }else{
        const wchar_t *hint=child==searchBox?L"搜索历史记录":quick?L"快速添加待办":L"输入待办内容";
        SetTextColor(dc,c.muted);TextOutW(dc,r.left+px(focused?4:1),y,hint,(int)wcslen(hint));
    }
    if(focused&&a==b){
        POINT pt={};GetCaretPos(&pt);int x=clamp(r.left+pt.x,r.left,r.right-px(1));
        RECT caret={x,y+1,x+px(1),y+tm.tmHeight-1};auto brush=CreateSolidBrush(c.accent);FillRect(dc,&caret,brush);DeleteObject(brush);
    }
    RestoreDC(dc,saved);
}
void drawPane(HDC dc,bool isEditor,int w,int h){
    if(isEditor)drawEditor(dc,w);else drawLog(dc,w,h);
    drawInput(dc,isEditor?edit:searchBox);
}
void paint(HWND w){
    PAINTSTRUCT ps={};BeginPaint(w,&ps);
    EndPaint(w,&ps);
    if(w==editor&&!drafting)return;
    if(!presentWindow(w)&&composedPane(w)&&IsWindowVisible(w))ShowWindow(w,SW_HIDE);
}

void finishEditing(bool preserve=false){
    if(!drafting)return;
    bool wasQuick=quick;
    if(quick){overQuick=false;if(preserve)GetWindowTextW(edit,quickDraft,MaxText+1);else quickDraft[0]=0;}
    drafting=quick=blurPending=false;editing=0;composing=false;editorHot=-1;SetWindowTextW(edit,L"");
    if(!wasQuick){EnableWindow(board,TRUE);if(ready)presentBoard();}
    ShowWindow(editor,SW_HIDE);editFrame.upload.reset();repaint(board);
}
void beginEditing(const Entry *e,bool inlineAdd=false){
    if(drafting||logWin)return;
    RECT r;GetWindowRect(board,&r);
    int w=width(board)-2*Margin,h=inlineAdd?FieldH:EditorH;
    if(!inlineAdd&&w>448)w=448;
    MONITORINFO mi={};mi.cbSize=sizeof(mi);GetMonitorInfoW(MonitorFromWindow(board,MONITOR_DEFAULTTONEAREST),&mi);
    int x=inlineAdd?r.left+px(Margin):clamp((r.left+r.right-px(w))/2,mi.rcWork.left,mi.rcWork.right-px(w));
    int y=inlineAdd?r.top+px(QuickY):clamp((r.top+r.bottom-px(h))/2,mi.rcWork.top,mi.rcWork.bottom-px(h));
    if(!editor){
        if(!createPane(EditorClass,0,0,px(w),px(h))){
            warn(board,L"无法打开输入框。");return;
        }
    }
    editing=e?e->id:0;drafting=true;quick=inlineAdd;hover=hotTool=hotAction=-1;
    SetWindowTextW(edit,e?e->text:quick?quickDraft:L"");SetWindowTextW(editor,e?L"编辑待办":L"添加待办");
    if(!placePane(editor,x,y,px(w),px(h))){finishEditing();warn(board,L"无法定位桌面输入框。");return;}
    SendMessageW(edit,WM_SETFONT,(WPARAM)(quick?body:entryFont),TRUE);
    int line=cfg.size+8,pad=quick?32:27;
    MoveWindow(edit,px(pad),px((quick?FieldH/2:59)-line/2),px(w-2*pad),px(line),TRUE);
    if(!presentWindow(editor)){finishEditing();warn(board,L"无法绘制桌面输入框。");return;}
    if(!quick){EnableWindow(board,FALSE);if(ready)presentBoard();}
    if(ready){
        if(!revealPane(editor)){finishEditing();warn(board,L"无法显示桌面输入框。");return;}
        SetFocus(edit);
    }
    SendMessageW(edit,EM_SETSEL,quick?GetWindowTextLengthW(edit):0,-1);repaint(editor);repaint(board);
}
void changeDay(){
    unsigned day=today();if(day==db.day)return;
    db.prune(day);
    if(editing && db.find(editing)<0){editing=0;repaint(editor);} // keep any unsaved draft
    refresh();
}
bool change(char op,unsigned id,const wchar_t *s=nullptr){
    SYSTEMTIME now;GetLocalTime(&now);
    if(!db.commit(op,id,s,now)){
        warn(drafting?editor:logWin?logWin:board,L"未保存更改。请检查数据文件是否可写以及磁盘空间，或确认内容不是空白。原记录未被替换。");return false;
    }
    refresh();return true;
}
void submit(bool leaving=false){
    if(!drafting||saving||composing)return;
    wchar_t input[MaxText+1];GetWindowTextW(edit,input,MaxText+1);
    const wchar_t *p=input;while(*p&&(*p<=32||*p==0x3000||*p==0xa0||(*p>=0x2000&&*p<=0x200b)))++p;
    if(!*p){if(leaving)finishEditing();else if(ready)SetFocus(edit);return;}
    bool add=!editing;
    saving=true;
    if(change(add?'N':'E',editing,input)){
        if(add)first=0;
        if(leaving){
            if(SetTimer(board,5,950,nullptr))justAdded=db.last;
            finishEditing();
        }else if(quick){quickDraft[0]=0;SetWindowTextW(edit,L"");if(ready)SetFocus(edit);repaint(board);}
        else finishEditing();
    }else if(leaving)finishEditing(true);
    saving=false;
}
void leaveQuick(){
    if(!quick||saving)return;
    if(composing){blurPending=true;return;}
    submit(true);
}
LRESULT CALLBACK inputProc(HWND w,UINT m,WPARAM a,LPARAM b){
    if(m==WM_IME_STARTCOMPOSITION)composing=true;
    if(w==edit&&m==WM_SETFOCUS)blurPending=false;
    if(w==edit&&quick&&m==WM_KILLFOCUS&&(HWND)a!=editor&&IsWindowEnabled(editor))blurPending=true;
    if(m==WM_CHAR && !composing){
        if(a==VK_RETURN){if(w==edit)SendMessageW(board,SaveText,0,0);else PostMessageW(logWin,WM_TIMER,2,0);return 0;}
        if(a==VK_ESCAPE){if(w==edit)finishEditing();else SetWindowTextW(w,L"");return 0;}
        if(a==1){SendMessageW(w,EM_SETSEL,0,-1);return 0;}
    }
    LRESULT r=CallWindowProcW(defaultEdit,w,m,a,b);
    if(m==WM_IME_ENDCOMPOSITION)composing=false;
    // Let EDIT finish delivering its IME result before reading or hiding it.
    if(w==edit&&blurPending&&!composing&&(m==WM_KILLFOCUS||m==WM_IME_ENDCOMPOSITION))PostMessageW(editor,CommitBlur,0,0);
    if(m==WM_SETFOCUS||m==WM_KILLFOCUS||m==WM_KEYDOWN||m==WM_CHAR||m==EM_SETSEL||m==WM_SETTEXT||
       m==WM_LBUTTONDOWN||m==WM_LBUTTONUP||m==WM_LBUTTONDBLCLK||(m==WM_MOUSEMOVE&&(a&MK_LBUTTON))||
       m==WM_IME_COMPOSITION||m==WM_IME_ENDCOMPOSITION||m==WM_PASTE||m==WM_CUT||m==WM_UNDO||m==WM_CLEAR)
        repaint(GetParent(w));
    return r;
}
HWND input(HWND parent,HFONT f){
    HWND w=CreateWindowExW(0,L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_AUTOHSCROLL,0,0,1,1,parent,nullptr,app,nullptr);
    SendMessageW(w,EM_SETLIMITTEXT,MaxText,0);SendMessageW(w,WM_SETFONT,(WPARAM)f,TRUE);
    auto proc=(WNDPROC)SetWindowLongPtrW(w,GWLP_WNDPROC,(LONG_PTR)inputProc);if(!defaultEdit)defaultEdit=proc;
    return w;
}
LRESULT editColors(WPARAM a){auto dc=(HDC)a;SetTextColor(dc,c.fg);SetBkColor(dc,c.field);return (LRESULT)fieldBrush;}
void track(HWND w,bool &flag);
bool inside(int x,int y,int left,int top,int w,int h){return x>=left&&x<left+w&&y>=top&&y<top+h;}
int editorHit(int x,int y,int w){
    if(quick)return x>=w-32?2:0;
    if(inside(x,y,w-34,5,30,30))return 1;
    if(inside(x,y,w-69,86,54,26))return 2;
    return inside(x,y,w-119,86,46,26)?3:0;
}
LRESULT CALLBACK editorProc(HWND w,UINT m,WPARAM a,LPARAM b){
    switch(m){
#ifdef PROBE
    case WM_NCCREATE:if(((CREATESTRUCTW*)b)->hwndParent!=surface)return FALSE;break;
#endif
    case WM_CREATE:editor=w;edit=input(w,body);return edit?0:-1;
    case WM_MOUSEACTIVATE:return MA_ACTIVATE;
    case WM_CONTEXTMENU:return 0;
    case WM_MOVE:if(drafting&&!quick&&IsWindowVisible(w))presentBoard();break;
    case WM_PAINT:paint(w);return 0;
    case WM_ERASEBKGND:return 1;
    case WM_CTLCOLOREDIT:return editColors(a);
    case WM_ACTIVATE:if(quick&&LOWORD(a)==WA_INACTIVE&&IsWindowEnabled(w))leaveQuick();break;
    case CommitBlur:if(blurPending)leaveQuick();return 0;
    case WM_COMMAND:if(HIWORD(a)==EN_CHANGE)repaint(w);return 0;
    case WM_MOUSEMOVE:{
        track(w,editorTracking);int k=editorHit(dip(GET_X_LPARAM(b)),dip(GET_Y_LPARAM(b)),width(w));
        if(k!=editorHot){editorHot=k;repaint(w);}return 0;}
    case WM_MOUSELEAVE:editorTracking=false;editorHot=-1;repaint(w);return 0;
    case WM_NCHITTEST:{POINT p={GET_X_LPARAM(b),GET_Y_LPARAM(b)};ScreenToClient(w,&p);
        if(!quick&&p.y<px(37)&&p.x<px(width(w)-38))return HTCAPTION;
        return HTCLIENT;}
    case WM_SETFOCUS:if(edit)SetFocus(edit);return 0;
    case WM_LBUTTONUP:{
        int x=dip(GET_X_LPARAM(b)),y=dip(GET_Y_LPARAM(b)),ww=width(w);
        int k=editorHit(x,y,ww);
        if(k==2)submit();
        else if(k==1||k==3)finishEditing();
        else SetFocus(edit);
        return 0;}
    case WM_CLOSE:finishEditing();return 0;
    case WM_DESTROY:
        editFrame.clear();
        editor=edit=nullptr;return 0;
    }
    return DefWindowProcW(w,m,a,b);
}
void track(HWND w,bool &flag){if(!flag){TRACKMOUSEEVENT t={sizeof(t),TME_LEAVE,w,0};flag=TrackMouseEvent(&t)!=FALSE;}}

void loadLog(int page){
    KillTimer(logWin,2);GetWindowTextW(searchBox,history.query,MaxText+1);
    detail=logHot=calendarHover=-1;calendarOpen=false;
    if(!history.load(db,page))warn(logWin,L"未能完整读取历史，请检查数据文件。");
    logHover=-1;repaint(logWin);
}
void setupLog(HWND w){
    logWin=w;int ww=width(w);history.kind=0;history.date=0;dateOffset=0;
    logRowH=clamp((height(w)-HistTop-51)/PageSize,46,HistRow);
    searchBox=input(w,small);MoveWindow(searchBox,px(54),px(68),px(ww-254),px(20),TRUE);
    db.scan([](const Event &e){
        if(e.op!='C'&&e.op!='D')return true;
        for(int i=dateList.count-1;i>=0;--i)if(dateList.v[i]==e.date)return true;
        return dateList.push(e.date);
    });
    loadLog(0);
}
int logRow(int y){return y>=HistTop && (y-HistTop)/logRowH<history.count?(y-HistTop)/logRowH:-1;}
int calendarHit(int x,int y,int w){
    return inside(x,y,w-178,DateTop,158,dateCount()*DateRow)?(y-DateTop)/DateRow:-1;
}
int logHit(int x,int y,int w,int h){
    if(inside(x,y,w-45,14,30,30))return 1;
    if(inside(x,y,w-178,59,158,36))return 2;
    if(inside(x,y,w-255,13,192,32))return 10+(x-w+255)/64;
    if(detail>=0)return inside(x,y,w-94,HistTop+9,74,32)?5:0;
    if(inside(x,y,w-162,h-41,30,30))return 3;
    if(inside(x,y,w-51,h-41,30,30))return 4;
    int j=logRow(y);
    if(j>=0&&inside(x,y,w-92,HistTop+j*logRowH+10,72,31))return 20+j;
    return 0;
}
LRESULT CALLBACK logProc(HWND w,UINT m,WPARAM a,LPARAM b){
    int x=dip(GET_X_LPARAM(b)),y=dip(GET_Y_LPARAM(b));
    switch(m){
    case WM_CREATE:setupLog(w);return 0;
    case WM_PAINT:paint(w);return 0;
    case WM_ERASEBKGND:return 1;
    case WM_CTLCOLOREDIT:return editColors(a);
    case WM_NCHITTEST:{POINT p={GET_X_LPARAM(b),GET_Y_LPARAM(b)};ScreenToClient(w,&p);
        return p.y<px(51)&&p.x<px(width(w)-264)?HTCAPTION:HTCLIENT;}
    case WM_MOUSEMOVE:{
        track(w,logTracking);int j=calendarOpen?-1:logRow(y),k=logHit(x,y,width(w),height(w));
        int d=calendarOpen?calendarHit(x,y,width(w)):-1;
        if(logHover!=j||k!=logHot||d!=calendarHover){logHover=j;logHot=k;calendarHover=d;repaint(w);}return 0;}
    case WM_MOUSELEAVE:logTracking=false;logHover=logHot=calendarHover=-1;repaint(w);return 0;
    case WM_MOUSEWHEEL:{
        int step=GET_WHEEL_DELTA_WPARAM(a)<0?1:-1;
        if(calendarOpen){dateOffset=clamp(dateOffset+step,0,dateList.count+1-dateCount());repaint(w);}
        else if(detail>=0){detailLine=clamp(detailLine+step*3,0,detailMax);repaint(w);}
        else loadLog(history.page+step);
        return 0;}
    case WM_COMMAND:
        if((HWND)b==searchBox&&HIWORD(a)==EN_SETFOCUS){calendarOpen=false;repaint(w);}
        if((HWND)b==searchBox&&HIWORD(a)==EN_CHANGE){repaint(w);SetTimer(w,2,200,nullptr);}
        return 0;
    case WM_TIMER:if(a==2)loadLog(0);return 0;
    case WM_LBUTTONUP:{
        int ww=width(w),j=logRow(y),k=logHit(x,y,ww,height(w));
        if(k==1){DestroyWindow(w);return 0;}
        if(calendarOpen){
            int d=calendarHit(x,y,ww);calendarOpen=false;
            if(d>=0){history.date=dateAt(d+dateOffset);loadLog(0);return 0;}
            repaint(w);if(k<10||k>=20)return 0;
        }
        if(inside(x,y,20,59,ww-208,36)){SetFocus(searchBox);return 0;}
        if(k==2){SetFocus(w);calendarOpen=true;calendarHover=logHover=-1;repaint(w);}
        else if(k>=10&&k<=12){history.kind=k==10?0:k==11?'C':'D';loadLog(0);}
        else if(k==3||k==4)loadLog(history.page+(k==3?-1:1));
        else if(detail>=0){if(k==5){detail=-1;repaint(w);}}
        else if(j>=0){
            auto &e=history.rows[j];int i=db.find(e.item.id);
            if(x<ww-96){detail=j;detailLine=detailMax=0;repaint(w);}
            else if(k==20+j&&(i<0||db.active.v[i].done)){
                const wchar_t *s=i>=0?db.active.v[i].text:e.item.text;
                if(change('R',e.item.id,s)){first=0;repaint(w);}
            }
        }
        return 0;}
    case WM_CLOSE:DestroyWindow(w);return 0;
    case WM_DESTROY:logWin=searchBox=nullptr;logTracking=calendarOpen=false;dateList.clear();EnableWindow(board,TRUE);return 0;
    }
    return DefWindowProcW(w,m,a,b);
}
void showHistory(){
    if(logWin){SetForegroundWindow(logWin);return;}
    DWORD style=WS_POPUP|WS_CLIPCHILDREN;int w=px(546),h=px(LogH);
    MONITORINFO mi={};mi.cbSize=sizeof(mi);GetMonitorInfoW(MonitorFromWindow(board,MONITOR_DEFAULTTONEAREST),&mi);
    auto &a=mi.rcWork;
    h=px(clamp(dip(a.bottom-a.top)-6,HistTop+46*PageSize+51,LogH));
    int x=(a.left+a.right-w)/2;RECT r;GetWindowRect(board,&r);
    if(r.left>=a.left+w+px(12))x=clamp(x,a.left,r.left-w-px(12));
    else if(r.right+w+px(12)<=a.right)x=clamp(x,r.right+px(12),a.right-w);
    HWND win=CreateWindowExW(WS_EX_APPWINDOW|WS_EX_LAYERED,HistoryClass,L"轻待办  /  历史记录",style,x,(a.top+a.bottom-h)/2,w,h,nullptr,nullptr,app,nullptr);
    if(win){presentWindow(win);EnableWindow(board,FALSE);ShowWindow(win,SW_SHOW);SetForegroundWindow(win);}
}

bool tray(DWORD op){
    NOTIFYICONDATAW n={};n.cbSize=sizeof(n);n.hWnd=controller;n.uID=1;
    n.uFlags=NIF_ICON|NIF_TIP|NIF_MESSAGE;n.hIcon=trayIcon?trayIcon:icon;n.uCallbackMessage=TrayMsg;
    wcscpy(n.szTip,L"轻待办  ·  左键显示 / 右键设置");
    return Shell_NotifyIconW(op,&n)!=FALSE;
}
void saveLayout(){
    if(!ready||IsIconic(board))return;
    RECT r=expandedRect;if(!collapsed)GetWindowRect(board,&r);wchar_t buf[160];
    swprintf(buf,160,L"%ld %ld %d %d %d %d %d %d",r.left,r.top,dip(r.right-r.left),dip(r.bottom-r.top),cfg.locked,cfg.night,cfg.alpha,cfg.size);
    if(!WritePrivateProfileStringW(L"Board",L"layout",buf,ini))warn(board,L"无法保存窗口位置和外观，待办内容独立保存。");
    if(dockKnown){swprintf(buf,160,L"%ld %ld",dockPoint.x,dockPoint.y);WritePrivateProfileStringW(L"Board",L"dock",buf,ini);}
}
RECT getLayout(bool reset){
    wchar_t buf[160]={};Settings p;
    bool saved=!reset && GetPrivateProfileStringW(L"Board",L"layout",L"",buf,160,ini) &&
        swscanf(buf,L"%d %d %d %d %d %d %d %d",&p.x,&p.y,&p.w,&p.h,&p.locked,&p.night,&p.alpha,&p.size)==8;
    if(saved){cfg=p;cfg.alpha=clamp(cfg.alpha,64,255);cfg.size=clamp(cfg.size,14,20);cfg.x=clamp(cfg.x,-100000,100000);cfg.y=clamp(cfg.y,-100000,100000);}
    POINT pt={cfg.x,cfg.y};MONITORINFO mi={};mi.cbSize=sizeof(mi);
    GetMonitorInfoW(MonitorFromPoint(pt,MONITOR_DEFAULTTOPRIMARY),&mi);RECT a=mi.rcWork;
    int w=px(clamp(reset?308:cfg.w,254,dip(a.right-a.left))),h=px(clamp(reset?438:cfg.h,166,dip(a.bottom-a.top)));
    int x=clamp(saved?cfg.x:a.right-w-px(34),a.left,a.right-w),y=clamp(saved?cfg.y:a.top+px(60),a.top,a.bottom-h);
    return {x,y,x+w,y+h};
}
void lock(){cfg.locked=!cfg.locked;saveLayout();repaint(board);}
#include "launch.h"
enum class Startup {Off,On,Other,Error};
constexpr wchar_t runKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t runValue[]=L"LiteTodo.Desktop";
bool startupCommand(wchar_t *command){
    wchar_t path[MAX_PATH];DWORD n=GetModuleFileNameW(nullptr,path,MAX_PATH);
    if(!n||n>=MAX_PATH-2)return false;
    swprintf(command,MAX_PATH,L"\"%ls\"",path);return true;
}
template<class Registry> Startup readStartup(Registry &reg,const wchar_t *command,wchar_t *saved=nullptr){
    wchar_t actual[MAX_PATH]={};DWORD bytes=sizeof(actual);
    LSTATUS rc=reg.read(actual,&bytes);
    if(rc==ERROR_FILE_NOT_FOUND||rc==ERROR_PATH_NOT_FOUND)return Startup::Off;
    if(rc!=ERROR_SUCCESS||bytes>sizeof(actual)||actual[MAX_PATH-1]||bytes!=(wcslen(actual)+1)*sizeof(wchar_t))return Startup::Error;
    if(saved)wcscpy(saved,actual);
    return _wcsicmp(actual,command)==0?Startup::On:Startup::Other;
}
struct UserRun {
    LSTATUS read(wchar_t *actual,DWORD *bytes){return RegGetValueW(HKEY_CURRENT_USER,runKey,runValue,RRF_RT_REG_SZ,nullptr,actual,bytes);}
    LSTATUS write(const wchar_t *command){
        if(!command)return RegDeleteKeyValueW(HKEY_CURRENT_USER,runKey,runValue);
        return RegSetKeyValueW(HKEY_CURRENT_USER,runKey,runValue,REG_SZ,command,(DWORD)((wcslen(command)+1)*sizeof(wchar_t)));
    }
};
template<class Registry> bool toggleStartup(Registry &reg,const wchar_t *command,Startup before,const wchar_t *expected=nullptr){
    wchar_t actual[MAX_PATH]={};
    if(before==Startup::Error||readStartup(reg,command,actual)!=before)return false;
    if(before==Startup::Other&&(!expected||wcscmp(expected,actual)||!liteCommand(actual)))return false;
    // Replace in a single write. Never clear the old target before the new one exists.
    LSTATUS rc=reg.write(before==Startup::On?nullptr:command);
    return rc==ERROR_SUCCESS&&readStartup(reg,command)==(before==Startup::On?Startup::Off:Startup::On);
}
template<class Registry> bool upgradeStartup(Registry &reg,const wchar_t *command){
    wchar_t previous[MAX_PATH]={};
    if(readStartup(reg,command,previous)!=Startup::Other||!liteCommand(previous,true))return true;
    return toggleStartup(reg,command,Startup::Other,previous);
}
#include "dock.h"
#ifdef PROBE
int probeOpacityIndex=-1,probeMenuCommand=0,probeMenuCount=0;
#endif
void menu(){
    leaveQuick();
    if(logWin){SetForegroundWindow(logWin);return;}
    if(drafting){SetFocus(edit);return;}
    HMENU m=CreatePopupMenu();
    auto option=[m](int id,const wchar_t *s,bool check=false){AppendMenuW(m,check?MF_CHECKED:MF_STRING,id,s);};
    if(collapsed)option(7,L"展开今日待办");
    option(1,L"锁定位置和大小",cfg.locked);option(2,L"待办历史");
#ifdef PROBE
    Startup state=Startup::Off;
#else
    UserRun reg;wchar_t command[MAX_PATH]={},previous[MAX_PATH]={};Startup state=startupCommand(command)?readStartup(reg,command,previous):Startup::Error;
#endif
    option(6,state==Startup::Other?L"开机自启动（切换到当前版本）":L"开机自启动",state==Startup::On);
    option(8,L"在程序目录生成快捷方式");AppendMenuW(m,MF_SEPARATOR,0,nullptr);
    option(3,L"深色外观",cfg.night);
    HMENU opacity=CreatePopupMenu(),sizes=CreatePopupMenu();
    int levels[]={64,102,128,153,191,217,242,255};const wchar_t *labels[]={L"25%",L"40%",L"50%",L"60%",L"75%",L"85%",L"95%",L"100%"};
    for(int i=0;i<8;++i)AppendMenuW(opacity,cfg.alpha==levels[i]?MF_CHECKED:MF_STRING,10+i,labels[i]);
    for(int i=0;i<4;++i)AppendMenuW(sizes,cfg.size==14+i*2?MF_CHECKED:MF_STRING,20+i,i==0?L"小":i==1?L"标准":i==2?L"大":L"特大");
    AppendMenuW(m,MF_POPUP,(UINT_PTR)opacity,L"背景不透明度");AppendMenuW(m,MF_POPUP,(UINT_PTR)sizes,L"文字大小");
    option(4,L"重置位置和大小");AppendMenuW(m,MF_SEPARATOR,0,nullptr);option(5,L"退出轻待办");
#ifdef PROBE
    ++probeMenuCount;
    int k=probeOpacityIndex<0?probeMenuCommand:(int)GetMenuItemID(opacity,probeOpacityIndex);
    if(GetMenuState(m,k,MF_BYCOMMAND)==(UINT)-1)k=0;
#else
    POINT p;GetCursorPos(&p);SetForegroundWindow(controller);
    int k=TrackPopupMenu(m,TPM_RETURNCMD|TPM_RIGHTBUTTON,p.x,p.y,0,controller,nullptr);
#endif
    DestroyMenu(m);
    PostMessageW(controller,WM_NULL,0,0);
    if(!IsWindow(board)||!k)return;
    if(k==1)lock();else if(k==2)showHistory();else if(k==3){cfg.night=!cfg.night;theme();}
    else if(k==4){showBoard();RECT r=getLayout(true);placePane(board,r.left,r.top,r.right-r.left,r.bottom-r.top);}
    else if(k==5){SendMessageW(board,WM_CLOSE,0,0);return;}
#ifndef PROBE
    else if(k==6){
        if(state==Startup::Other&&!liteCommand(previous))warn(board,L"启动项内容无法识别为轻待办，未覆盖。请检查 Windows 启动设置。");
        else if(!toggleStartup(reg,command,state,previous))warn(board,L"无法确认启动项已更新，请检查权限或重新打开菜单。");
    }
    else if(k==8&&!localShortcut(ini,true))warn(board,L"无法创建快捷方式，请检查同名文件或目录权限。");
#endif
    else if(k==7)showBoard();
    else if(k>=10&&k<=17)cfg.alpha=levels[k-10];
    else if(k>=20&&k<=23){cfg.size=14+2*(k-20);fonts();}
    if(k==3||k==4||k>=10)saveLayout();
    repaint(board);
}
int rowAt(int y){int j=(y-Top)/Row;return y>=Top&&j<visible()&&j+first<order.count?j:-1;}
bool canDragRow(int x,int y){return !collapsed&&x>=5&&x<actionStart(width(board))&&rowAt(y)>=0;}
HCURSOR rowCursor(int x,int y){
    if(drag.from>=0)return heldHand;
    return canDragRow(x,y)?openHand:nullptr;
}
int toolAt(int x,int y){int a=x-toolStart(width(board));return y>=7&&y<7+Tool&&a>=0&&a<4*Tool?a/Tool:-1;}
int actionAt(int x,int y){
    int a=x-actionStart(width(board)),b=(y-Top)%Row;
    return rowAt(y)>=0&&b>=3&&b<3+Action&&a>=0&&a<3*Action?a/Action:-1;
}
void moveOver(int x,int y){
    int j=rowAt(y),t=toolAt(x,y),k=actionAt(x,y);
    bool fieldHover=inside(x,y,Margin,QuickY,width(board)-2*Margin,FieldH);
    bool dirty=!tracking||hover!=j||hotTool!=t||hotAction!=k||fieldHover!=overQuick;
    overQuick=fieldHover;
    track(board,tracking);hover=j;hotTool=t;hotAction=k;
    if(dirty)repaint(board);
}
struct Target{int code=-1;unsigned id=0;};
Target pressed;
Target targetAt(int x,int y){
    int t=toolAt(x,y);if(t>=0)return {t,0};
    if(inside(x,y,Margin,QuickY,width(board)-2*Margin,FieldH))return {(*quickDraft&&x>=width(board)-Margin-32)?8:7,0};
    int j=rowAt(y),k=actionAt(x,y);
    if(j<0||j!=hover||k<0)return {};
    return {4+k,db.active.v[order.v[first+j]].id};
}
void onClick(Target hit){
    leaveQuick();
    if(drafting||logWin)return;
    if(hit.code==7||hit.code==8){beginEditing(nullptr,true);if(hit.code==8)submit();}
    else if(hit.code==0)beginEditing(nullptr);
    else if(hit.code==1)lock();
    else if(hit.code==2)showHistory();
    else if(hit.code==3)foldBoard();
    else if(hit.id){
        int i=db.find(hit.id);if(i<0)return;
        const auto &e=db.active.v[i];
        if(hit.code==4)change(e.done?'U':'C',hit.id);
        else if(hit.code==5)beginEditing(&e);
        else if(hit.code==6)change('D',hit.id);
    }
}
void dragTo(int y){
    if(!drag.active&&abs(y-drag.startY)<4)return;
    drag.active=true;
    int target=clamp(first+(y-Top)/Row,0,order.count-1);
    bool done=db.active.v[order.v[drag.from]].done!=0;
    while(target!=drag.from&&(db.active.v[order.v[target]].done!=0)!=done)target+=target>drag.from?-1:1;
    drag.to=target;
    int step=y<Top+6?-1:y>=Top+visible()*Row-6?1:0;
    if(step!=drag.scroll){drag.scroll=step;if(step)SetTimer(board,4,130,nullptr);else KillTimer(board,4);}
    repaint(board);
}
void nextMidnight(){
    SYSTEMTIME t;GetLocalTime(&t);
    unsigned ms=((24-t.wHour)*3600-t.wMinute*60-t.wSecond)*1000u-t.wMilliseconds;
    SetTimer(board,1,ms+150,nullptr);
}
// Resume notifications can arrive together, before the shell and graphics driver
// are ready. Reuse the existing children (including a folded badge or a draft).
constexpr UINT_PTR WakeTimer=7;
int wakeAttempts=0;
bool restoreAfterWake(){
    if(!attachedPane(board)||!IsWindowVisible(surface)||IsHungAppWindow(surface))return false;
    BOOL valid=FALSE;
    if(!gpu.compositor.p||FAILED(gpu.device->GetDeviceRemovedReason())||
       FAILED(gpu.compositor->CheckDeviceState(&valid))||!valid){
        editFrame.clear();boardFrame.clear();gpu.stop();
    }
    if(!presentBoard()||!revealPane(board))return false;
    if(drafting&&(!presentWindow(editor)||!revealPane(editor)))return false;
    return IsWindowVisible(board)&&(!drafting||IsWindowVisible(editor));
}
void wakeTick(){
    KillTimer(board,WakeTimer);
    if(!wakeAttempts)return;
    --wakeAttempts;
    if(restoreAfterWake()||!wakeAttempts||!SetTimer(board,WakeTimer,1500,nullptr))wakeAttempts=0;
}
LRESULT CALLBACK boardProc(HWND w,UINT m,WPARAM a,LPARAM b){
    if(explorerMsg&&m==explorerMsg){tray(NIM_ADD);return 0;}
    if(collapsed&&m==WM_NCHITTEST)return HTCLIENT;
    if(collapsed&&badgeMessage(w,m,b))return 0;
    int x=dip(GET_X_LPARAM(b)),y=dip(GET_Y_LPARAM(b));
    switch(m){
#ifdef PROBE
    case WM_NCCREATE:if(((CREATESTRUCTW*)b)->hwndParent!=surface)return FALSE;break;
#endif
    case WM_CREATE:board=w;return 0;
    case WM_MOVE:if(drafting&&!quick)repaint(w);break;
    case WM_PAINT:paint(w);return 0;
    case WM_ERASEBKGND:return 1;
    case WM_CTLCOLOREDIT:return editColors(a);
    case WM_TIMER:
        if(a==WakeTimer){wakeTick();return 0;}
        if(a==1){changeDay();nextMidnight();}
        if(a==5){KillTimer(w,5);justAdded=0;repaint(w);}
        if(a==4&&drag.active&&drag.scroll){
            int next=clamp(drag.to+drag.scroll,0,order.count-1);
            if((db.active.v[order.v[next]].done!=0)==(db.active.v[order.v[drag.from]].done!=0)){
                first=clamp(first+drag.scroll,0,maxFirst());dragTo(drag.scroll<0?Top:Top+visible()*Row-1);
            }
        }
        return 0;
    case WM_POWERBROADCAST:
        if(a==PBT_APMRESUMEAUTOMATIC||a==PBT_APMRESUMESUSPEND||a==PBT_APMRESUMECRITICAL){
            wakeAttempts=3;
            if(!SetTimer(w,WakeTimer,750,nullptr))wakeTick();
        }else if(a==PBT_APMSUSPEND){KillTimer(w,WakeTimer);wakeAttempts=0;}
        [[fallthrough]];
    case WM_TIMECHANGE:changeDay();nextMidnight();return TRUE;
    case WM_DISPLAYCHANGE:{RECT r=getLayout(false);placePane(w,r.left,r.top,r.right-r.left,r.bottom-r.top);return 0;}
    case WM_SYSCOMMAND:
        if(cfg.locked && ((a&0xfff0)==SC_MOVE || (a&0xfff0)==SC_SIZE))return 0;
        break;
    case WM_SIZE:
        if(a==SIZE_MINIMIZED)return 0;
        first=clamp(first,0,maxFirst());repaint(w);return 0;
    case WM_MOUSEACTIVATE:return quick?MA_NOACTIVATE:MA_ACTIVATE;
    case WM_CONTEXTMENU:return 0;
    case WM_SETCURSOR:if(LOWORD(b)==HTCLIENT&&!collapsed){
        POINT p;if(!GetCursorPos(&p)||!ScreenToClient(w,&p))break;
        if(auto hand=rowCursor(dip(p.x),dip(p.y))){if(ready)SetCursor(hand);return TRUE;}
    }break;
    case WM_NCHITTEST:{
        POINT p={GET_X_LPARAM(b),GET_Y_LPARAM(b)};ScreenToClient(w,&p);
        if(!cfg.locked){
            if(p.x>=px(width(w)-12)&&p.y>=px(height(w)-12))return HTBOTTOMRIGHT;
            if(p.x<px(toolStart(width(w)))&&p.y<px(QuickY-2))return HTCAPTION;
        }
        return HTCLIENT;}
    case WM_GETMINMAXINFO:{auto info=(MINMAXINFO*)b;info->ptMinTrackSize={px(254),px(166)};return 0;}
    case WM_NCMOUSEMOVE:
        if(!overCaption){TRACKMOUSEEVENT t={sizeof(t),TME_NONCLIENT|TME_LEAVE,w,0};overCaption=TrackMouseEvent(&t)!=FALSE;repaint(w);}
        break;
    case WM_NCMOUSELEAVE:overCaption=false;repaint(w);return 0;
    case WM_NCLBUTTONDOWN:
        leaveQuick();
        if(quick)return 0;
        if(a==HTBOTTOMRIGHT && !cfg.locked){
            GetCursorPos(&resizeStart);GetWindowRect(w,&resizeRect);resizing=true;SetCapture(w);return 0;
        }break;
    case WM_CAPTURECHANGED:pressed={};stopDrag();if(resizing){resizing=false;saveLayout();}return 0;
    case WM_CANCELMODE:stopDrag();break;
    case WM_EXITSIZEMOVE:saveLayout();return 0;
    case WM_NCRBUTTONUP:case WM_RBUTTONUP:if(drag.from>=0)stopDrag();else menu();return 0;
    case WM_MOUSEMOVE:
        if(drag.from>=0){dragTo(y);return 0;}
        if(resizing){
            POINT p;GetCursorPos(&p);
            int rw=clamp(resizeRect.right-resizeRect.left+p.x-resizeStart.x,px(254),GetSystemMetrics(SM_CXVIRTUALSCREEN));
            int rh=clamp(resizeRect.bottom-resizeRect.top+p.y-resizeStart.y,px(166),GetSystemMetrics(SM_CYVIRTUALSCREEN));
            SetWindowPos(w,nullptr,0,0,rw,rh,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);return 0;
        }
        moveOver(x,y);return 0;
    case WM_MOUSELEAVE:tracking=overQuick=false;hover=hotTool=hotAction=-1;repaint(w);return 0;
    case WM_MOUSEWHEEL:if(drag.from<0){first=clamp(first-(GET_WHEEL_DELTA_WPARAM(a)>0?1:-1),0,maxFirst());hover=hotAction=-1;repaint(w);}return 0;
    case WM_LBUTTONDOWN:{
        if(quick){
            unsigned before=db.last;leaveQuick();
            if(quick){if(ready&&composing)SetFocus(w);return 0;}
            // Inserting at the top shifts every row. Don't act on a different ID.
            if(db.last!=before&&y>=Top)return 0;
        }
        if(canDragRow(x,y)){
            SetCapture(w);
            if(GetCapture()==w){
                drag.from=drag.to=first+rowAt(y);drag.startY=y;
                // Captured mouse moves do not necessarily generate WM_SETCURSOR.
                if(ready)SetCursor(rowCursor(x,y));
            }
            return 0;
        }
        pressed=targetAt(x,y);if(pressed.code>=0)SetCapture(w);return 0;}
    case WM_LBUTTONDBLCLK:{
        int j=rowAt(y);
        if(y>=Top&&j<0)beginEditing(nullptr);
        else if(j>=0&&x>=numberWidth()&&x<actionStart(width(w)))beginEditing(&db.active.v[order.v[first+j]]);
        return 0;}
    case WM_LBUTTONUP:{
        if(resizing){ReleaseCapture();return 0;}
        if(drag.from>=0){
            dragTo(y);bool changed=drag.active&&drag.from!=drag.to;
            bool ok=!changed||saveOrder();stopDrag();if(changed)refresh();
            if(!ok)warn(w,L"无法保存排序，已保留原顺序。请检查目录权限。");
            return 0;
        }
        Target down=pressed,up=targetAt(x,y);pressed={};if(GetCapture()==w)ReleaseCapture();
        if(down.code>=0&&down.code==up.code&&down.id==up.id)onClick(up);
        return 0;}
    case SaveText:submit();return 0;
    case TrayMsg:
        if(b==WM_RBUTTONUP)menu();else if(b==WM_LBUTTONUP){if(logWin)SetForegroundWindow(logWin);else if(drafting)SetFocus(edit);else showBoard();}return 0;
    case WM_CLOSE:
        if(logWin){SetForegroundWindow(logWin);return 0;}
        if(drafting){SetFocus(edit);return 0;}
        if(*quickDraft&&MessageBoxW(controller,L"快捷输入里有未保存的文字，仍要退出吗？",L"今日待办",MB_OKCANCEL|MB_DEFBUTTON2)!=IDOK)return 0;
        saveLayout();DestroyWindow(w);return 0;
    case WM_DESTROY:
        KillTimer(w,WakeTimer);wakeAttempts=0;
        if(ready)tray(NIM_DELETE);
        ready=false;
        if(editor)DestroyWindow(editor);
        boardFrame.clear();
        PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(w,m,a,b);
}
bool setup(){
    app=GetModuleHandleW(nullptr);dpi=GetDpiForSystem();
    icon=LoadIconW(app,MAKEINTRESOURCEW(1));if(!icon)icon=LoadIconW(nullptr,IDI_APPLICATION);
    WNDCLASSW wc={};wc.hInstance=app;wc.hCursor=LoadCursorW(nullptr,IDC_ARROW);wc.hIcon=icon;
    wc.style=CS_DBLCLKS;wc.lpszClassName=ClassName;wc.lpfnWndProc=boardProc;if(!RegisterClassW(&wc))return false;
    wc.style=0;wc.lpszClassName=EditorClass;wc.lpfnWndProc=editorProc;if(!RegisterClassW(&wc))return false;
    wc.lpszClassName=HistoryClass;wc.lpfnWndProc=logProc;if(!RegisterClassW(&wc))return false;
    wc.lpszClassName=L"LiteTodo.Control";wc.lpfnWndProc=controlProc;if(!RegisterClassW(&wc))return false;
    controller=CreateWindowExW(WS_EX_TOOLWINDOW,wc.lpszClassName,L"",WS_POPUP,0,0,0,0,nullptr,nullptr,app,nullptr);
    return controller!=nullptr;
}
bool createBoard(RECT r){
    surface=desktopSurface();POINT pt={r.left,r.top};
    if(!surface)return displayError("DesktopHost",0);
    if(IsHungAppWindow(surface))return displayError("HostNotResponding",0);
    if(!gpu.start())return false;
    if(!ScreenToClient(surface,&pt))return displayError("HostCoordinates",GetLastError());
    fonts();theme();
    badgeIcon=(HICON)LoadImageW(app,MAKEINTRESOURCEW(1),IMAGE_ICON,px(Badge),px(Badge),LR_DEFAULTCOLOR);
    trayIcon=(HICON)LoadImageW(app,MAKEINTRESOURCEW(1),IMAGE_ICON,px(16),px(16),LR_DEFAULTCOLOR);
    auto loadHand=[](int id){return (HCURSOR)LoadImageW(app,MAKEINTRESOURCEW(id),IMAGE_CURSOR,px(HandSize),px(HandSize),LR_DEFAULTCOLOR);};
    openHand=loadHand(2);heldHand=loadHand(3);
    if(!openHand||!heldHand){
        if(openHand)DestroyCursor(openHand);
        if(heldHand)DestroyCursor(heldHand);
        openHand=heldHand=LoadCursorW(nullptr,IDC_HAND);
    }
    HWND w=createPane(ClassName,pt.x,pt.y,r.right-r.left,r.bottom-r.top);
    if(!attachedPane(w))return false;
    refresh();return presentBoard();
}
void release(){
    editFrame.clear();boardFrame.clear();gpu.stop();
    if(controller)DestroyWindow(controller);
    db.close();order.clear();fonts(true);DeleteObject(fieldBrush);
    if(badgeIcon)DestroyIcon(badgeIcon);
    if(trayIcon)DestroyIcon(trayIcon);
    if(openHand!=heldHand){DestroyCursor(openHand);DestroyCursor(heldHand);}
}
#ifndef PROBE
int WINAPI WinMain(HINSTANCE,HINSTANCE,LPSTR,int){
    if(!setup())return 1;
    DWORD len=GetModuleFileNameW(nullptr,journal,MAX_PATH);if(!len||len>MAX_PATH-22){warn(nullptr,L"请放到路径较短的可写目录。");return 1;}
    auto name=wcsrchr(journal,L'\\');if(!name)return 1;name[1]=0;
    if(integrityOf(GetCurrentProcess())<SECURITY_MANDATORY_MEDIUM_RID){
        warn(nullptr,L"当前进程完整性级别过低，无法正常挂载桌面。请从普通应用目录运行轻待办，无需管理员权限。");return 1;
    }
    wcscpy(ini,journal);wcscat(ini,L"layout-v2.ini");wcscpy(sortFile,journal);wcscat(sortFile,L"order-v1.dat");wcscat(journal,L"tasks.tsv");
    if(!db.open(journal,today())){
        bool busy=GetLastError()==ERROR_SHARING_VIOLATION;db.close();
        warn(nullptr,busy?L"轻待办已经运行，或数据文件正被占用。请查看桌面和系统托盘。":L"无法读写待办文件，或记录不完整。为保护数据，已停止启动。请检查目录权限并备份原文件。");return 1;
    }
    if(!importLegacyOrder())warn(nullptr,L"未能将旧排序并入待办。请保留旧排序文件，检查文件和磁盘空间后再迁移。");
    if(!createBoard(getLayout(false))){
        if(IsWindow(board))DestroyWindow(board);
        release();warn(nullptr,L"无法创建或绘制桌面面板，轻待办已退出。请在桌面加载完成后重试。");
        return 1;
    }
    explorerMsg=RegisterWindowMessageW(L"TaskbarCreated");ready=true;
    bool shown=showBoard(),submitted=shown&&initialFrame();
    if(!submitted||!tray(NIM_ADD)){
        DestroyWindow(board);release();warn(nullptr,L"无法显示桌面面板或托盘退出入口，本次已退出。");return 1;
    }
    nextMidnight();
    UserRun reg;wchar_t command[MAX_PATH]={};
    if(startupCommand(command)&&!upgradeStartup(reg,command))warn(board,L"无法确认自启动已切换。请用右键菜单重试。");
    if(!localShortcut(ini,false))warn(board,L"同目录快捷方式未能生成，可稍后从右键菜单重试。待办不受影响。");
    MSG msg;while(GetMessageW(&msg,nullptr,0,0)>0){
        if(logWin&&msg.message==WM_KEYDOWN&&msg.wParam==VK_ESCAPE && !composing){
            if(calendarOpen||detail>=0){if(calendarOpen)calendarOpen=false;else detail=-1;repaint(logWin);continue;}
            if(msg.hwnd!=searchBox||!GetWindowTextLengthW(searchBox)){DestroyWindow(logWin);continue;}
        }
        TranslateMessage(&msg);DispatchMessageW(&msg);
    }
    release();return 0;
}
#else
#include "probe.h"
#endif
