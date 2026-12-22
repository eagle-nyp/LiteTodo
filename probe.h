// Test-only harness. Never shows a window, binds to the shell or registers a
// tray icon. The DIB is rendered directly from synthetic data, not the screen.
void measure(const char *label){
    PROCESS_MEMORY_COUNTERS_EX pm={};pm.cb=sizeof(pm);
    if(!GetProcessMemoryInfo(GetCurrentProcess(),(PROCESS_MEMORY_COUNTERS*)&pm,sizeof(pm)))return;
    auto ws=(PSAPI_WORKING_SET_INFORMATION*)malloc(512*1024);
    double privateMiB=-1;
    if(ws&&QueryWorkingSet(GetCurrentProcess(),ws,512*1024)){
        size_t pages=0;
        for(size_t i=0;i<ws->NumberOfEntries;i++)if(!ws->WorkingSetInfo[i].Shared)++pages;
        privateMiB=pages/256.;
    }
    free(ws);
    printf("%s: private WS %.2f MiB, working set %.2f MiB, private commit %.2f MiB, GDI %lu\n",label,privateMiB,pm.WorkingSetSize/1048576.,pm.PrivateUsage/1048576.,GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS));
}
bool render(const wchar_t *filename=nullptr,HWND pane=nullptr,bool withHand=false){
    int w=width(pane?pane:board),h=height(pane?pane:board);HDC dc=CreateCompatibleDC(nullptr);
    BITMAPINFO bi={};auto &hd=bi.bmiHeader;hd.biSize=sizeof(hd);hd.biWidth=px(w);hd.biHeight=-px(h);hd.biPlanes=1;hd.biBitCount=32;hd.biCompression=BI_RGB;
    void *bits=nullptr;HBITMAP bmp=CreateDIBSection(dc,&bi,DIB_RGB_COLORS,&bits,nullptr,0);auto old=SelectObject(dc,bmp);
    compose(dc,(DWORD*)bits,px(w),px(h),pane?pane:board);
    auto data=(DWORD*)bits;bool ok=data[0]==0;
    if(withHand){
        int x=158,y=Top+Row/2,n=px(HandSize);auto hand=rowCursor(x,y);
        ICONINFO info={};BITMAP bm={};
        ok=ok&&hand&&GetIconInfo(hand,&info)&&!info.fIcon&&GetObjectW(info.hbmColor,sizeof(bm),&bm);
        printf("%s: %ld x %ld, hotspot %lu,%lu, depth %u\n",hand==heldHand?"hold":"open",bm.bmWidth,bm.bmHeight,info.xHotspot,info.yHotspot,bm.bmBitsPixel);
        ok=ok&&bm.bmWidth==n&&bm.bmHeight==n&&bm.bmBitsPixel==32&&abs((int)info.xHotspot-n/2)<=1&&abs((int)info.yHotspot-n/2)<=2;
        ok=ok&&DrawIconEx(dc,px(x)-info.xHotspot,px(y)-info.yHotspot,hand,0,0,0,nullptr,DI_NORMAL);
        GdiFlush();DeleteObject(info.hbmColor);DeleteObject(info.hbmMask);
    }
    if(!collapsed&&!(pane==editor&&quick)){
        // Compare an empty patch with the configured premultiplied panel color,
        // not just the alpha of the editor in isolation.
        int tone=((cfg.night?24:250)*cfg.alpha+127)/255;
        DWORD expected=(DWORD(cfg.alpha)<<24)|tone*0x10101u;
        DWORD sample=data[px(22)*px(w)+px(8)];
        if(sample!=expected)printf("surface mismatch: %s got %08lx expected %08lx\n",pane==editor&&pane?"dialog":pane?"history":"board",sample,expected);
        ok=ok&&sample==expected;
        if(!pane&&drafting&&!quick){
            RECT r;GetWindowRect(editor,&r);MapWindowPoints(nullptr,board,(POINT*)&r,2);
            int l=clamp(r.left+px(14),0,px(w)),right=clamp(r.right-px(14),0,px(w));
            int top=clamp(r.top+px(1),0,px(h)),bottom=clamp(r.bottom-px(1),0,px(h));
            for(int y=top;y<bottom&&ok;++y)for(int x=l;x<right;++x)if(data[y*px(w)+x]){ok=false;break;}
        }
    }
    if(pane&&pane==editor&&quick){
        int partial=0;
        for(int y=0;y<px(10);y++)for(int x=0;x<px(10);x++){
            unsigned alpha=data[y*px(w)+x]>>24;if(alpha>0&&alpha<255)++partial;
        }
        ok=ok&&partial>=px(5)&&(data[px(w)/2]>>24)==255;
    }
    if(pane&&pane==editor&&cfg.night){
        int pixels=0;RECT r;GetWindowRect(edit,&r);MapWindowPoints(nullptr,editor,(POINT*)&r,2);
        for(int y=r.top;y<r.bottom;++y)for(int x=r.left;x<r.right;++x)if((data[y*px(w)+x]&255)>135)++pixels;
        ok=ok&&pixels>8;
    }
    if(filename){
        BITMAPFILEHEADER fh={};fh.bfType=0x4d42;fh.bfOffBits=sizeof(fh)+sizeof(hd);fh.bfSize=fh.bfOffBits+px(w)*px(h)*4;
        wchar_t path[MAX_PATH];GetTempPathW(MAX_PATH,path);wcscat(path,filename);
        HANDLE out=CreateFileW(path,GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr);DWORD n;
        if(out!=INVALID_HANDLE_VALUE){ok=ok&&WriteFile(out,&fh,sizeof(fh),&n,nullptr)&&n==sizeof(fh)&&WriteFile(out,&hd,sizeof(hd),&n,nullptr)&&n==sizeof(hd)&&WriteFile(out,bits,fh.bfSize-fh.bfOffBits,&n,nullptr)&&n==fh.bfSize-fh.bfOffBits;CloseHandle(out);}
        else ok=false;
    }
    SelectObject(dc,old);DeleteObject(bmp);DeleteDC(dc);return ok;
}
struct FakeRun {
    wchar_t value[MAX_PATH]={};int writes=0;bool denied=false;
    LSTATUS read(wchar_t *out,DWORD *bytes){if(!*value)return ERROR_FILE_NOT_FOUND;wcscpy(out,value);*bytes=(DWORD)((wcslen(value)+1)*sizeof(wchar_t));return ERROR_SUCCESS;}
    LSTATUS write(const wchar_t *s){if(denied)return ERROR_ACCESS_DENIED;++writes;wcscpy(value,s?s:L"");return ERROR_SUCCESS;}
};
void pressAt(int x,int y){
    LPARAM pt=MAKELPARAM(px(x),px(y));SendMessageW(board,WM_MOUSEMOVE,0,pt);
    SendMessageW(board,WM_LBUTTONDOWN,MK_LBUTTON,pt);SendMessageW(board,WM_LBUTTONUP,0,pt);
}
#define ASSERT_UI(x) do { if(!(x)){printf("FAIL %d %s err=%lu\n",__LINE__,#x,GetLastError());return 1;} } while(0)
int launchChecks(const wchar_t *tmp){
    const wchar_t target[]=L"\"C:\\便携 软件\\LiteTodo-1.0.1.exe\"",old[]=L"\"D:\\已移动\\LiteTodo-0.3.exe\"";
    FakeRun r;ASSERT_UI(upgradeStartup(r,target)&&!r.writes);
    wcscpy(r.value,old);r.denied=true;ASSERT_UI(!upgradeStartup(r,target)&&!wcscmp(r.value,old));
    r.denied=false;ASSERT_UI(upgradeStartup(r,target)&&r.writes==1&&!wcscmp(r.value,target));
    ASSERT_UI(upgradeStartup(r,target)&&r.writes==1);
    wcscpy(r.value,L"\"D:\\another\\LiteTodo-1.0.0.exe\"");
    ASSERT_UI(!toggleStartup(r,target,Startup::Other,old)&&r.writes==1);
    ASSERT_UI(upgradeStartup(r,target)&&r.writes==2);
    ASSERT_UI(!liteCommand(L"\"D:\\other\\LiteTodo-1.0.1.exe\"",true));
    wcscpy(r.value,L"\"D:\\other\\LiteTodo-1.0.2.exe\"");
    ASSERT_UI(upgradeStartup(r,target)&&r.writes==2);
    wchar_t previous[MAX_PATH];wcscpy(previous,r.value);
    ASSERT_UI(toggleStartup(r,target,Startup::Other,previous)&&r.writes==3);
    wcscpy(r.value,L"\"D:\\other\\not-LiteTodo.exe\"");
    ASSERT_UI(upgradeStartup(r,target)&&!toggleStartup(r,target,Startup::Other,r.value)&&r.writes==3);
    ASSERT_UI(!liteCommand(L"\"D:\\LiteTodo-0.5.exe\" /arg")&&liteCommand(L"\"C:\\LiteTodo.exe\"",true));
    printf("PASS: off, old, failed write, no repeat, newer, explicit switch, stale state and unrelated value\n");
    wchar_t dir[MAX_PATH],exe[MAX_PATH],path[MAX_PATH],settings[MAX_PATH],extra[MAX_PATH],self[MAX_PATH];
    ASSERT_UI(wcslen(tmp)<MAX_PATH-60&&GetModuleFileNameW(nullptr,self,MAX_PATH));
    swprintf(dir,MAX_PATH,L"%ls快捷 验证\\",tmp);ASSERT_UI(CreateDirectoryW(dir,nullptr));
    swprintf(exe,MAX_PATH,L"%lsLiteTodo-1.0.1.exe",dir);ASSERT_UI(CopyFileW(self,exe,TRUE));
    swprintf(path,MAX_PATH,L"%ls轻待办.lnk",dir);swprintf(extra,MAX_PATH,L"%ls轻待办 (2).lnk",dir);
    swprintf(settings,MAX_PATH,L"%lslayout-v2.ini",dir);
    ASSERT_UI(WritePrivateProfileStringW(L"Board",L"layout",L"unchanged",settings));
    ASSERT_UI(ensureLocalLink(settings,exe,false)&&ensureLocalLink(settings,exe,false));
    ASSERT_UI(GetFileAttributesW(path)!=INVALID_FILE_ATTRIBUTES&&GetFileAttributesW(extra)==INVALID_FILE_ATTRIBUTES);
    ASSERT_UI(SUCCEEDED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)));
    IShellLinkW *link=nullptr;IPersistFile *file=nullptr;
    ASSERT_UI(SUCCEEDED(CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_IShellLinkW,(void**)&link)));
    ASSERT_UI(SUCCEEDED(link->QueryInterface(IID_IPersistFile,(void**)&file))&&SUCCEEDED(file->Load(path,STGM_READ)));
    wchar_t buf[MAX_PATH]={};int idx=-1;
    ASSERT_UI(link->GetPath(buf,MAX_PATH,nullptr,SLGP_RAWPATH)==S_OK&&!_wcsicmp(buf,exe));
    ASSERT_UI(SUCCEEDED(link->GetIconLocation(buf,MAX_PATH,&idx))&&idx==0&&!_wcsicmp(buf,exe));
    ASSERT_UI(SUCCEEDED(link->GetWorkingDirectory(buf,MAX_PATH))&&!_wcsicmp(buf,dir));
    file->Release();link->Release();
    ASSERT_UI(MoveFileW(path,extra)&&ensureLocalLink(settings,exe,false)&&GetFileAttributesW(path)==INVALID_FILE_ATTRIBUTES);
    ASSERT_UI(ensureLocalLink(settings,exe,true)&&GetFileAttributesW(path)!=INVALID_FILE_ATTRIBUTES);
    CoUninitialize();
    wchar_t third[MAX_PATH],other[MAX_PATH];shortcutPath(third,dir,3);
    ASSERT_UI(ensureLocalLink(settings,exe,true)&&GetFileAttributesW(third)==INVALID_FILE_ATTRIBUTES);
    swprintf(other,MAX_PATH,L"%lsLiteTodo-1.0.2.exe",dir);ASSERT_UI(CopyFileW(self,other,TRUE));
    ASSERT_UI(ensureLocalLink(settings,other,false)&&GetFileAttributesW(third)!=INVALID_FILE_ATTRIBUTES);
    ASSERT_UI(GetFileAttributesW(path)!=INVALID_FILE_ATTRIBUTES&&GetFileAttributesW(extra)!=INVALID_FILE_ATTRIBUTES);
    ASSERT_UI(GetPrivateProfileStringW(L"Board",L"layout",L"",buf,MAX_PATH,settings)&&!wcscmp(buf,L"unchanged"));
    printf("PASS: Windows .lnk target, icon, working directory, move, regenerate, collision, layout preserved\n");return 0;
}
int interactionChecks(){
    ASSERT_UI(change('N',0,L"挑选周末的照片")&&change('N',0,L"核对实验器材")&&change('N',0,L"准备明天的教案"));
    lock();
    auto point=[](int row){return MAKELPARAM(px(90),px(Top+row*Row+16));};
    ASSERT_UI(openHand&&heldHand&&openHand!=heldHand);
    ASSERT_UI(rowCursor(18,Top+16)==openHand&&rowCursor(90,Top+16)==openHand);
    ASSERT_UI(!rowCursor(actionStart(width(board))+12,Top+16)&&!rowCursor(90,QuickY+16)&&!rowCursor(90,Top+4*Row));
    moveOver(158,Top+16);ASSERT_UI(render(L"plain06.bmp")&&render(L"open06.bmp",nullptr,true));
    SendMessageW(board,WM_LBUTTONDOWN,MK_LBUTTON,point(2));
    ASSERT_UI(GetCapture()==board&&rowCursor(90,Top+2*Row+16)==heldHand);
    SendMessageW(board,WM_MOUSEMOVE,MK_LBUTTON,point(0));
    bool preview=drag.active&&previewIndex(0)==2;
    ASSERT_UI(rowCursor(-12,-12)==heldHand&&render(L"move06.bmp")&&render(L"held06.bmp",nullptr,true));
    SendMessageW(board,WM_LBUTTONUP,0,point(0));
    ASSERT_UI(rowCursor(90,Top+16)==openHand&&!rowCursor(-12,-12));
    bool moved=preview&&db.active.v[order.v[0]].id==1;
    SendMessageW(board,WM_LBUTTONDBLCLK,MK_LBUTTON,point(4));
    RECT r,e;GetWindowRect(board,&r);GetWindowRect(editor,&e);
    bool centered=drafting&&!quick&&abs(r.left+r.right-e.left-e.right)<=1&&abs(r.top+r.bottom-e.top-e.bottom)<=1&&e.left>=r.left&&e.right<=r.right;
    ASSERT_UI(render(L"modal061.bmp",editor)&&render(L"under061.bmp"));
    const int levels[]={64,102,128,153,191,217,242,255};
    for(int night=0;night<=1;night++){
        cfg.night=night;theme();
        for(int alpha:levels){cfg.alpha=alpha;ASSERT_UI(render()&&render(nullptr,editor));}
    }
    cfg.alpha=102;
    ASSERT_UI(SetWindowPos(editor,nullptr,e.left+px(48),e.top+px(34),0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE));
    ASSERT_UI(render(L"moved061.bmp")&&render(nullptr,editor));
    finishEditing();ASSERT_UI(render(L"restored061.bmp"));
    beginEditing(&db.active.v[order.v[1]]);
    ASSERT_UI(editing&&render(L"edit061.bmp",editor)&&render(L"editBase061.bmp"));
    for(int night=0;night<=1;night++){
        cfg.night=night;theme();
        for(int alpha:levels){cfg.alpha=alpha;ASSERT_UI(render()&&render(nullptr,editor));}
    }
    cfg.alpha=102;
    printf("PASS: shared surfaces, both themes, eight levels, add/edit, clipped overlap and restore\n");
    finishEditing();pressAt(60,QuickY+15);SetWindowTextW(edit,L"打印周五的课堂练习");
    ASSERT_UI(render(L"focus05.bmp",editor)&&render(L"base05.bmp"));
    SendMessageW(editor,WM_ACTIVATE,WA_INACTIVE,0);
    bool saved=!quick&&db.active.count==4&&db.active.v[order.v[0]].id==4&&!*quickDraft&&!GetWindowTextLengthW(edit);
    printf("text drag=%d; panel centered=%d; blur saved=%d\n",moved,centered,saved);
    ASSERT_UI(render(L"saved05.bmp"));
    SendMessageW(editor,WM_ACTIVATE,WA_INACTIVE,0);ASSERT_UI(db.active.count==4);
    db.close();ASSERT_UI(db.open(journal,today())&&loadOrder());refresh();
    auto id=[](int j){return db.active.v[order.v[j]].id;};
    ASSERT_UI(id(0)==4&&id(1)==1&&id(2)==3&&id(3)==2&&!wcscmp(db.active.v[order.v[0]].text,L"打印周五的课堂练习"));
    lock();SendMessageW(board,WM_LBUTTONDOWN,MK_LBUTTON,point(0));
    SendMessageW(board,WM_MOUSEMOVE,MK_LBUTTON,point(2));SendMessageW(board,WM_LBUTTONUP,0,point(2));
    ASSERT_UI(id(2)==4&&id(0)==1);
    pressAt(60,QuickY+15);SetWindowTextW(edit,L"点击行尾先保存");pressAt(actionStart(width(board))+Action*2+10,Top+15);
    ASSERT_UI(!quick&&id(0)==5&&id(1)==1&&db.active.count==5);
    pressAt(60,QuickY+15);SetWindowTextW(edit,L"  　 ");pressAt(60,Top+Row*6);
    ASSERT_UI(!quick&&db.active.count==5&&!*quickDraft);
    pressAt(60,QuickY+15);SetWindowTextW(edit,L"中文选词");SendMessageW(edit,WM_IME_STARTCOMPOSITION,0,0);
    SendMessageW(edit,WM_CHAR,VK_RETURN,0);SendMessageW(editor,WM_ACTIVATE,WA_INACTIVE,0);
    ASSERT_UI(quick&&composing&&db.active.count==5);
    SendMessageW(edit,WM_IME_ENDCOMPOSITION,0,0);
    auto pump=[](){MSG m;while(PeekMessageW(&m,editor,CommitBlur,CommitBlur,PM_REMOVE))DispatchMessageW(&m);};
    pump();ASSERT_UI(!quick&&db.active.count==6);
    pressAt(60,QuickY+15);SetWindowTextW(edit,L"不要重复保存");SendMessageW(edit,WM_CHAR,VK_RETURN,0);
    SendMessageW(editor,WM_ACTIVATE,WA_INACTIVE,0);ASSERT_UI(!quick&&db.active.count==7);
    pressAt(60,QuickY+15);SetWindowTextW(edit,L"切换焦点");SendMessageW(edit,WM_KILLFOCUS,0,0);pump();
    ASSERT_UI(!quick&&db.active.count==8);
    for(int i=0;i<6;i++)ASSERT_UI(change('N',0,L"滚动列表测试"));
    first=maxFirst();ASSERT_UI(first>0);pressAt(60,QuickY+15);SetWindowTextW(edit,L"回到首行");pressAt(9,QuickY+10);
    ASSERT_UI(!first&&justAdded==id(0)&&id(0)==15&&!quick);
    SendMessageW(board,WM_TIMER,5,0);ASSERT_UI(!justAdded);
    SendMessageW(board,WM_LBUTTONDOWN,MK_LBUTTON,point(0));SendMessageW(board,WM_MOUSEMOVE,MK_LBUTTON,point(2));
    SendMessageW(board,WM_CANCELMODE,0,0);ASSERT_UI(drag.from<0&&GetCapture()!=board&&id(0)==15&&rowCursor(90,Top+16)==openHand);
    ASSERT_UI(SetWindowPos(board,nullptr,0,0,px(376),px(438),SWP_NOACTIVATE|SWP_NOZORDER));
    SendMessageW(board,WM_LBUTTONDBLCLK,MK_LBUTTON,point(1));GetWindowRect(board,&r);GetWindowRect(editor,&e);
    ASSERT_UI(editing==id(1)&&abs(r.left+r.right-e.left-e.right)<=1&&abs(r.top+r.bottom-e.top-e.bottom)<=1);
    finishEditing();
    ASSERT_UI(SetWindowPos(board,nullptr,px(21),px(31),px(254),px(166),SWP_NOACTIVATE|SWP_NOZORDER));
    beginEditing(&db.active.v[order.v[0]]);GetWindowRect(board,&r);GetWindowRect(editor,&e);
    ASSERT_UI(abs(r.left+r.right-e.left-e.right)<=1&&abs(r.top+r.bottom-e.top-e.bottom)<=1&&e.left>r.left&&e.right<r.right);
    finishEditing();ASSERT_UI(!IsWindowVisible(board)&&!IsWindowVisible(editor));
    printf("PASS: restart, unlock, blur deduplication, action guard, whitespace, IME messages, minimum panel\n");
    DestroyWindow(board);release();ASSERT_UI(DeleteFileW(journal));if(moved)ASSERT_UI(DeleteFileW(sortFile));
    return moved&&centered&&saved?0:1;
}
int main(int argc,char **argv){
    setvbuf(stdout,nullptr,_IONBF,0);
    wchar_t tmp[MAX_PATH];GetTempPathW(MAX_PATH,tmp);
    if(argc==2&&!strcmp(argv[1],"launch"))return launchChecks(tmp);
    ASSERT_UI(GetTempFileNameW(tmp,L"ltt",0,journal));
    wcscpy(sortFile,journal);wcscat(sortFile,L".ord");ASSERT_UI(loadOrder());
    ASSERT_UI(setup());if(argc>=2)dpi=clamp(atoi(argv[1]),96,288);printf("test dpi: %d\n",dpi);
    ASSERT_UI(db.open(journal,today()));ASSERT_UI(createBoard(box(0,0,376,438),nullptr));
    if(argc==3){ASSERT_UI(SetWindowPos(board,nullptr,0,0,px(308),px(438),SWP_NOACTIVATE|SWP_NOZORDER));return interactionChecks();}
    ASSERT_UI(badgeIcon&&trayIcon&&!IsWindowVisible(board));measure("hidden window");
    ASSERT_UI(SetWindowPos(board,nullptr,0,0,px(402),px(480),SWP_NOACTIVATE|SWP_NOZORDER));
    ASSERT_UI(width(board)==402&&height(board)==480);
    ASSERT_UI(SetWindowPos(board,nullptr,0,0,px(376),px(438),SWP_NOACTIVATE|SWP_NOZORDER));
    ASSERT_UI(render()&&!editor&&!drafting);measure("empty after paint");
    FakeRun reg;wchar_t cmd[MAX_PATH];ASSERT_UI(startupCommand(cmd)&&cmd[0]=='"'&&cmd[wcslen(cmd)-1]=='"');
    ASSERT_UI(readStartup(reg,cmd)==Startup::Off&&reg.writes==0);
    ASSERT_UI(toggleStartup(reg,cmd,Startup::Off)&&readStartup(reg,cmd)==Startup::On);
    ASSERT_UI(!toggleStartup(reg,L"other",Startup::On)&&reg.writes==1);
    ASSERT_UI(toggleStartup(reg,cmd,Startup::On)&&readStartup(reg,cmd)==Startup::Off);
    reg.denied=true;ASSERT_UI(!toggleStartup(reg,cmd,Startup::Off)&&reg.writes==2);
    const wchar_t oldRun[]=L"\"D:\\旧位置\\LiteTodo-0.3.exe\"";
    reg.denied=false;wcscpy(reg.value,oldRun);
    ASSERT_UI(readStartup(reg,cmd)==Startup::Other);
    ASSERT_UI(toggleStartup(reg,cmd,Startup::Other,oldRun)&&readStartup(reg,cmd)==Startup::On);
    ASSERT_UI(SetWindowPos(board,nullptr,0,0,px(308),px(438),SWP_NOACTIVATE|SWP_NOZORDER));
    ASSERT_UI(visible()==10);int plus=toolStart(width(board))+Tool/2,check=actionStart(width(board))+Action/2;
    ASSERT_UI(SendMessageW(board,WM_NCHITTEST,0,MAKELPARAM(px(50),px(QuickY+12)))==HTCLIENT);
    pressAt(80,Top+15);ASSERT_UI(!drafting);
    pressAt(plus,20);ASSERT_UI(drafting&&editor&&edit);SendMessageW(edit,WM_CHAR,VK_ESCAPE,0);ASSERT_UI(!drafting&&db.active.count==0);
    pressAt(plus+Tool,20);ASSERT_UI(cfg.locked);
    pressAt(48,QuickY+12);ASSERT_UI(quick&&drafting&&height(editor)==FieldH);
    for(auto ch:L"放弃草稿")if(ch)SendMessageW(edit,WM_CHAR,ch,1);
    ASSERT_UI(GetWindowTextLengthW(edit)==4&&SendMessageW(edit,EM_POSFROMCHAR,3,0)>SendMessageW(edit,EM_POSFROMCHAR,0,0));
    SendMessageW(edit,WM_CHAR,VK_ESCAPE,0);ASSERT_UI(!quick&&!*quickDraft&&db.active.count==0);
    pressAt(60,QuickY+12);ASSERT_UI(quick&&!GetWindowTextLengthW(edit));
    SendMessageW(editor,WM_ACTIVATE,WA_INACTIVE,0);ASSERT_UI(!quick&&db.active.count==0);
    ASSERT_UI(SendMessageW(board,WM_NCHITTEST,0,MAKELPARAM(px(55),px(20)))==HTCLIENT);
    auto doubleClick=[](int x,int y){
        LPARAM p=MAKELPARAM(px(x),px(y));pressAt(x,y);
        SendMessageW(board,WM_LBUTTONDBLCLK,MK_LBUTTON,p);SendMessageW(board,WM_LBUTTONUP,0,p);
    };
    ASSERT_UI(GetClassLongPtrW(board,GCL_STYLE)&CS_DBLCLKS);
    doubleClick(100,Top+15);ASSERT_UI(drafting&&!editing&&GetWindowTextLengthW(edit)==0);
    SendMessageW(edit,WM_CHAR,VK_ESCAPE,0);ASSERT_UI(!drafting&&db.active.count==0);
    pressAt(plus,20);ASSERT_UI(drafting);
    ASSERT_UI(IsWindowEnabled(edit)&&!(GetWindowLongPtrW(edit,GWL_STYLE)&ES_READONLY));
    SetWindowTextW(edit,L"整理课堂笔记");SendMessageW(edit,WM_CHAR,VK_RETURN,0);ASSERT_UI(db.active.count==1&&!drafting);
    pressAt(18,Top+16);pressAt(90,Top+16);ASSERT_UI(!drafting&&!db.active.v[0].done);
    doubleClick(65,Top+16);ASSERT_UI(drafting&&editing==1);finishEditing();
    doubleClick(110,Top+Row+14);ASSERT_UI(drafting&&!editing&&GetWindowTextLengthW(edit)==0);finishEditing();
    pressAt(check+Action,Top+16);ASSERT_UI(editing==1);SetWindowTextW(edit,L"整理本周的课堂笔记");submit();
    ASSERT_UI(!wcscmp(db.active.v[0].text,L"整理本周的课堂笔记"));
    pressAt(check,Top+16);ASSERT_UI(db.active.v[0].done==today());
    pressAt(check,Top+16);ASSERT_UI(!db.active.v[0].done);
    doubleClick(80,Top+16);SetWindowTextW(edit,L"整理课堂笔记，发给同学");submit();pressAt(check,Top+16);
    doubleClick(110,Top+2*Row);SetWindowTextW(edit,L"检查课程表");submit();ASSERT_UI(db.active.count==2);
    pressAt(check+2*Action,Top+16);ASSERT_UI(db.active.count==1);
    pressAt(52,QuickY+10);SetWindowTextW(edit,L"挑选周末的照片");SendMessageW(edit,WM_CHAR,VK_RETURN,0);
    ASSERT_UI(quick&&!GetWindowTextLengthW(edit)&&db.active.count==2);
    SetWindowTextW(edit,L"准备明天的教案");SendMessageW(editor,WM_LBUTTONUP,0,MAKELPARAM(px(width(editor)-14),px(17)));
    ASSERT_UI(quick&&db.active.count==3);finishEditing();
    ASSERT_UI(order.count==3&&order.v[2]==0);
    SendMessageW(board,WM_MOUSELEAVE,0,0);ASSERT_UI(render(L"idle05.bmp"));
    moveOver(check,Top+16);ASSERT_UI(render(L"hover05.bmp"));measure("three tasks after offscreen render");
    doubleClick(65,Top+16);ASSERT_UI(drafting&&!quick&&render(L"editor05.bmp",editor));
    ASSERT_UI(presentWindow(editor)&&height(editor)==123);
    auto editHit=[](int x,int y){SendMessageW(editor,WM_LBUTTONUP,0,MAKELPARAM(px(x),px(y)));};
    editHit(width(editor)-43,99);ASSERT_UI(!drafting&&db.active.count==3);
    pressAt(plus,20);ASSERT_UI(!quick&&render(L"add05.bmp",editor));
    cfg.alpha=64;ASSERT_UI(render()&&render(nullptr,editor));cfg.alpha=102;
    editHit(width(editor)-96,99);ASSERT_UI(!drafting&&db.active.count==3);
    HWND child=CreateWindowExW(WS_EX_LAYERED,HistoryClass,L"test",WS_POPUP|WS_CLIPCHILDREN,0,0,px(546),px(LogH),nullptr,nullptr,app,nullptr);
    ASSERT_UI(child&&searchBox&&history.count==3&&history.rows[0].op=='D');
    ASSERT_UI(presentWindow(child));
    for(int night=0;night<=1;night++){
        cfg.night=night;theme();int levels[]={64,102,128,153,191,217,242,255};
        for(int alpha:levels){cfg.alpha=alpha;ASSERT_UI(render(nullptr,child));}
    }
    cfg.alpha=102;
    ASSERT_UI(dateList.count==1&&dateAt(1)==today());measure("history open");
    auto hit=[&](int x,int y){SendMessageW(child,WM_LBUTTONUP,0,MAKELPARAM(px(x),px(y)));};
    hit(420,73);ASSERT_UI(calendarOpen);hit(417,DateTop+DateRow+4);ASSERT_UI(!calendarOpen&&history.date==today());
    hit(450,23);ASSERT_UI(history.kind=='D'&&history.count==1);hit(304,27);ASSERT_UI(!history.kind);
    hit(80,HistTop+10);ASSERT_UI(detail==0);hit(477,HistTop+15);ASSERT_UI(detail<0);
    SetWindowTextW(searchBox,L"课程表");loadLog(0);ASSERT_UI(history.count==1);
    hit(478,HistTop+20);ASSERT_UI(db.active.count==4);hit(478,HistTop+20);ASSERT_UI(db.active.count==4);
    DestroyWindow(child);measure("history closed");
    auto idAt=[](int i){return db.active.v[order.v[i]].id;};
    auto rowMsg=[](UINT msg,int row){SendMessageW(board,msg,msg==WM_LBUTTONUP?0:MK_LBUTTON,MAKELPARAM(px(18),px(Top+row*Row+16)));};
    ASSERT_UI(cfg.locked&&idAt(0)==2&&idAt(1)==4&&idAt(2)==3&&idAt(3)==1);
    LARGE_INTEGER before,after;ASSERT_UI(GetFileSizeEx(db.file,&before));
    rowMsg(WM_LBUTTONDOWN,2);rowMsg(WM_MOUSEMOVE,0);ASSERT_UI(drag.active&&previewIndex(0)==2&&render(L"drag05.bmp"));
    rowMsg(WM_LBUTTONUP,0);ASSERT_UI(!drag.active&&idAt(0)==3&&idAt(1)==2&&idAt(2)==4&&idAt(3)==1);
    ASSERT_UI(GetFileSizeEx(db.file,&after)&&before.QuadPart==after.QuadPart);
    db.close();ASSERT_UI(db.open(journal,today())&&loadOrder());refresh();ASSERT_UI(idAt(0)==3&&idAt(1)==2&&idAt(2)==4&&idAt(3)==1);
    rowMsg(WM_LBUTTONDOWN,0);rowMsg(WM_MOUSEMOVE,3);ASSERT_UI(drag.to==2);rowMsg(WM_LBUTTONUP,3);
    ASSERT_UI(idAt(0)==2&&idAt(2)==3&&idAt(3)==1);
    rowMsg(WM_LBUTTONDOWN,1);rowMsg(WM_MOUSEMOVE,0);SendMessageW(board,WM_CAPTURECHANGED,0,0);ASSERT_UI(drag.from<0&&idAt(0)==2);
    RECT expanded,restored;GetWindowRect(board,&expanded);
    pressAt(plus+Tool*3,20);ASSERT_UI(collapsed&&width(board)==Badge&&height(board)==Badge&&render(L"badge05.bmp"));
    LPARAM pt=MAKELPARAM(px(17),px(17));SendMessageW(board,WM_MOUSEMOVE,0,pt);ASSERT_UI(render(L"hot05.bmp"));
    SendMessageW(board,WM_LBUTTONDOWN,MK_LBUTTON,pt);SendMessageW(board,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(px(17),px(81)));
    SendMessageW(board,WM_LBUTTONUP,0,pt);ASSERT_UI(collapsed&&dockMoved&&nearestEdge(dockPoint).x==dockPoint.x);
    pressAt(17,17);GetWindowRect(board,&restored);ASSERT_UI(!collapsed&&EqualRect(&expanded,&restored)&&!IsWindowVisible(board));
    printf("PASS: locked drag, restart, journal unchanged, group boundary, capture loss, badge dock & restore\n");
    pressAt(50,QuickY+14);SetWindowTextW(edit,L"草稿回车按钮");finishEditing(true);
    pressAt(width(board)-Margin-18,QuickY+14);ASSERT_UI(quick&&db.active.count==5&&!*quickDraft);finishEditing();
    db.close();ASSERT_UI(db.open(journal,today())&&loadOrder());refresh();
    ASSERT_UI(idAt(0)==5&&idAt(1)==2&&idAt(2)==4&&idAt(3)==3&&idAt(4)==1);
    DWORD gdi=GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS);
    for(int i=0;i<40;i++)ASSERT_UI(render());
    measure("after 40 repaints");
    ASSERT_UI(GetGuiResources(GetCurrentProcess(),GR_GDIOBJECTS)<=gdi+1);
    lock();ASSERT_UI(SendMessageW(board,WM_NCHITTEST,0,MAKELPARAM(px(55),px(20)))==HTCAPTION);
    doubleClick(82,Top+5*Row);ASSERT_UI(drafting&&!editing);finishEditing();
    const wchar_t *examples[]={L"备份本周资料",L"核对教室安排",L"上传课程素材",L"检查投影设备",L"整理上次测验的错题",L"打印旧版课表",L"确认下周的实验安排",L"挑选相册封面",L"更新班级通讯录",L"提交本月教学计划"};
    SYSTEMTIME t;GetLocalTime(&t);FILETIME ft;ASSERT_UI(SystemTimeToFileTime(&t,&ft));ULARGE_INTEGER start={};
    start.LowPart=ft.dwLowDateTime;start.HighPart=ft.dwHighDateTime;
    for(int i=0;i<10;++i){
        ULARGE_INTEGER d=start;d.QuadPart-=(10-i)*864000000000ULL;ft={d.LowPart,d.HighPart};ASSERT_UI(FileTimeToSystemTime(&ft,&t));
        t.wHour=10+i%6;t.wMinute=8+5*i;
        ASSERT_UI(db.commit('N',0,examples[i],t)&&db.commit(i==5?'D':'C',db.last,nullptr,t));
    }
    child=CreateWindowExW(WS_EX_LAYERED,HistoryClass,L"test",WS_POPUP|WS_CLIPCHILDREN,0,0,px(546),px(LogH),nullptr,nullptr,app,nullptr);
    ASSERT_UI(child&&history.total==13&&history.count==7);
    printf("history: %d events, %d dates\n",history.total,dateList.count);
    hit(510,LogH-25);ASSERT_UI(history.page==1&&history.count==6);hit(394,LogH-25);ASSERT_UI(!history.page);
    hit(422,73);SendMessageW(child,WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA),0);ASSERT_UI(calendarOpen&&dateOffset==1);
    hit(415,DateTop+10);ASSERT_UI(history.count==1&&history.date==dateAt(1));
    wmemset(history.rows[0].item.text,L'测',MaxText);history.rows[0].item.text[MaxText]=0;
    hit(78,HistTop+15);ASSERT_UI(render(nullptr,child)&&detail==0&&detailMax>0);
    SendMessageW(child,WM_MOUSEWHEEL,MAKEWPARAM(0,-WHEEL_DELTA),0);ASSERT_UI(detailLine>0);
    history.date=0;loadLog(0);
    // The dated fixtures were appended after the interaction tests; show the real date order here.
    Event recent[3]={};ASSERT_UI(history.load(db,1));
    for(int i=0;i<3;++i)recent[i]=history.rows[3+i];
    ASSERT_UI(history.load(db,0));
    for(int i=6;i>=3;--i)history.rows[i]=history.rows[i-3];
    for(int i=0;i<3;++i){history.rows[i]=recent[i];history.rows[i].time=143000-i*10000;}
    ASSERT_UI(render(L"history05.bmp",child));DestroyWindow(child);
    refresh();ASSERT_UI(change('N',0,L"确认周五的教室安排")&&change('N',0,L"检查实验器材"));
    ASSERT_UI(change('C',db.last)&&change('D',5));moveOver(check,Top+16);ASSERT_UI(render(L"list05.bmp"));
    for(int i=0;i<12;++i)ASSERT_UI(change('N',0,L"长列表排序"));
    rowMsg(WM_LBUTTONDOWN,0);rowMsg(WM_MOUSEMOVE,visible());SendMessageW(board,WM_TIMER,4,0);
    ASSERT_UI(first==1&&drag.active);stopDrag();ASSERT_UI(idAt(0)==db.last);
    db.close();ASSERT_UI(db.open(journal,today()+1)&&loadOrder());refresh();ASSERT_UI(db.find(5)<0&&db.find(1)<0&&idAt(0)==db.last);
    ASSERT_UI(idAt(order.count-1)==3&&idAt(order.count-2)==4&&idAt(order.count-3)==2);
    cfg.night=0;theme();ASSERT_UI(render());ASSERT_UI(!IsWindowVisible(board)&&!IsWindowVisible(editor));
    DestroyWindow(board);release();ASSERT_UI(DeleteFileW(journal)&&DeleteFileW(sortFile));printf("PASS: compact UI, editor, click targets, history, startup mock + 40 repaints\n");return 0;
}
