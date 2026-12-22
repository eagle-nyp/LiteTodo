#pragma once
#include <shobjidl.h>

// All releases write a single quoted executable with no arguments. Recognize
// old registrations even when their directory has already been removed.
bool liteCommand(const wchar_t *s,bool olderOnly=false){
    size_t len=wcslen(s);
    if(len<8||s[0]!=L'"'||wcschr(s+1,L'"')!=s+len-1)return false;
    if(!((s[2]==L':'&&s[3]==L'\\')||(s[1]==L'\\'&&s[2]==L'\\')))return false;
    const wchar_t *p=wcsrchr(s,L'\\')+1;
    if(!_wcsicmp(p,L"LiteTodo.exe\""))return true;
    if(_wcsnicmp(p,L"LiteTodo-",9))return false;
    p+=9;int parts[3]={};
    for(int j=0;j<3;++j){
        if(*p<L'0'||*p>L'9')return false;
        do{parts[j]=parts[j]*10+(*p++-L'0');if(parts[j]>65535)return false;}while(*p>=L'0'&&*p<=L'9');
        if(j>=1&&!_wcsicmp(p,L".exe\"")){
            return !olderOnly||(parts[0]==0&&(parts[1]<6||(parts[1]==6&&parts[2]<2)));
        }
        if(*p++!=L'.')return false;
    }
    return false;
}

// Create a portable Shell Link beside the executable, not in the user's
// Desktop or Startup folder. Avoid loading or replacing unrelated links.
bool saveLocalLink(const wchar_t *exe,const wchar_t *dir,const wchar_t *file){
    IShellLinkW *link=nullptr;IPersistFile *persist=nullptr;
    HRESULT hr=CoCreateInstance(CLSID_ShellLink,nullptr,CLSCTX_INPROC_SERVER,IID_IShellLinkW,(void**)&link);
    if(FAILED(hr))return false;
    bool ok=SUCCEEDED(link->SetPath(exe))&&SUCCEEDED(link->SetWorkingDirectory(dir))&&
        SUCCEEDED(link->SetIconLocation(exe,0))&&SUCCEEDED(link->SetDescription(L"轻待办 · LiteTodo"))&&
        SUCCEEDED(link->QueryInterface(IID_IPersistFile,(void**)&persist))&&SUCCEEDED(persist->Save(file,TRUE));
    if(persist)persist->Release();
    link->Release();return ok;
}
// Use a binary profile value so an ANSI layout file cannot lose characters
// from the path and create a new link on every launch.
struct ShortcutStamp {wchar_t exe[MAX_PATH];int slot;};
void shortcutPath(wchar_t *file,const wchar_t *folder,int slot){
    if(slot==1)swprintf(file,MAX_PATH,L"%ls轻待办.lnk",folder);
    else swprintf(file,MAX_PATH,L"%ls轻待办 (%d).lnk",folder,slot);
}
bool ensureLocalLink(const wchar_t *settings,const wchar_t *exe,bool force){
    wchar_t folder[MAX_PATH]={},file[MAX_PATH]={};
    if(wcslen(exe)>=MAX_PATH)return false;
    wcscpy(folder,exe);auto name=wcsrchr(folder,L'\\');if(!name)return false;name[1]=0;
    if(wcslen(folder)>MAX_PATH-24)return false;
    ShortcutStamp prior={};
    if(GetPrivateProfileStructW(L"Launcher",L"CreatedFor",&prior,sizeof(prior),settings)&&
       prior.slot>0&&prior.slot<=32&&!prior.exe[MAX_PATH-1]&&!_wcsicmp(prior.exe,exe)){
        shortcutPath(file,folder,prior.slot);
        if(!force||GetFileAttributesW(file)!=INVALID_FILE_ATTRIBUTES)return true;
    }
    HRESULT hr=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if(FAILED(hr)&&hr!=RPC_E_CHANGED_MODE)return false;
    // Save to a unique file first, then publish without overwriting a user's file.
    wchar_t temp[MAX_PATH]={};ShortcutStamp stamp={};wcscpy(stamp.exe,exe);
    bool created=GetTempFileNameW(folder,L"lsh",0,temp)!=0;
    if(created&&saveLocalLink(exe,folder,temp)){
        for(int i=1;i<=32;i++){
            shortcutPath(file,folder,i);
            if(MoveFileW(temp,file)){stamp.slot=i;break;}
            DWORD err=GetLastError();if(err!=ERROR_ALREADY_EXISTS&&err!=ERROR_FILE_EXISTS)break;
        }
    }
    if(SUCCEEDED(hr))CoUninitialize();
    if(!stamp.slot){if(created)DeleteFileW(temp);return false;}
    return WritePrivateProfileStructW(L"Launcher",L"CreatedFor",&stamp,sizeof(stamp),settings)!=FALSE;
}
bool localShortcut(const wchar_t *settings,bool force){
    wchar_t exe[MAX_PATH]={};DWORD n=GetModuleFileNameW(nullptr,exe,MAX_PATH);
    return n&&n<MAX_PATH&&ensureLocalLink(settings,exe,force);
}
