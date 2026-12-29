#pragma once
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <stdio.h>
#include <wchar.h>
#include <stdlib.h>
#include <string.h>

// Task events carry a timestamp and snapshot. @order rows carry only IDs.
// Replaying requires only today's completed rows and the unfinished rows.
constexpr int MaxText = 500;
constexpr int MaxLine = MaxText*4+100;
struct Entry {
    unsigned id, done;
    wchar_t text[MaxText+1];
};
struct Event {
    unsigned date, time;
    char op; // N new, E edit, C complete, U undo, D delete, R restore
    Entry item;
};
unsigned dayOf(const SYSTEMTIME &t) { return t.wYear*10000u+t.wMonth*100u+t.wDay; }
unsigned today() { SYSTEMTIME t; GetLocalTime(&t); return dayOf(t); }
void formatDate(unsigned d,wchar_t *s) {
    swprintf(s, 16, L"%04u-%02u-%02u",d/10000,d/100%100,d%100);
}
template<typename T> struct Buffer {
    T *v=nullptr;
    int count=0, cap=0;
    void clear() { free(v);v=nullptr;count=cap=0; }
    bool space() {
        if(count<cap) return true;
        if(cap>100000000) return false;
        int c=cap?cap*2:8;
        T *next=(T*)realloc(v,size_t(c)*sizeof(T));
        if(!next) return false;
        v=next;cap=c;return true;
    }
    bool push(const T &t) { if(!space())return false;v[count++]=t;return true; }
    void erase(int i) { --count;memmove(v+i,v+i+1,(count-i)*sizeof(T)); }
};

static bool decode(char *line, Event &e) {
    unsigned y,m,d,h,mi,s;
    int n=0;
    if(sscanf(line,"%4u-%2u-%2u %2u:%2u:%2u\t%c\t%u\t%u\t%n",&y,&m,&d,&h,&mi,&s,&e.op,&e.item.id,&e.item.done,&n)!=9
       || n<25 || !line[n] || !e.item.id || !strchr("NECUDR",e.op) || strchr(line+n,'\t')) return false;
    SYSTEMTIME st={(WORD)y,(WORD)m,0,(WORD)d,(WORD)h,(WORD)mi,(WORD)s,0}; FILETIME ft;
    if(!SystemTimeToFileTime(&st,&ft))return false;
    e.date=dayOf(st);e.time=h*10000+mi*100+s;
    return MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,line+n,-1,e.item.text,MaxText+1)>1;
}
// A trailing comma requires another @order line. Keep each line bounded,
// even for a long list, and retain only the latest snapshot on startup.
constexpr int OrderChunk=128;
constexpr int MaxOrder=4194302;
static bool readOrderLine(const char *p,bool &more,Buffer<unsigned> *ids){
    if(ids&&!more)ids->count=0;
    for(int i=0;i<OrderChunk;i++){
        if(*p<'1'||*p>'9')return false;
        char *end;unsigned long id=strtoul(p,&end,10);
        if(id>=MAXDWORD||(*end&&*end!=','))return false;
        if(ids&&(ids->count>=MaxOrder||!ids->push(id)))return false;
        more=*end==',';
        if(!more||!end[1])return true;
        p=end+1;
    }
    return false;
}
struct Store {
    HANDLE file=INVALID_HANDLE_VALUE;
    Buffer<Entry> active;
    unsigned last=0, day=0;
    bool safe=false,hasOrder=false;
    int find(unsigned id) const {
        for(int i=active.count-1;i>=0;--i) if(active.v[i].id==id)return i;
        return -1;
    }
    void prune(unsigned dt) {
        day=dt;
        for(int i=active.count-1;i>=0;--i) if(active.v[i].done && active.v[i].done<dt)active.erase(i);
    }
    bool apply(const Event &e) {
        const Entry &t=e.item;
        if(t.id>last)last=t.id;
        int i=find(t.id);
        if(e.op=='D'||(t.done && t.done<day)) { if(i>=0)active.erase(i); }
        else if(i>=0)active.v[i]=t;
        else if(!active.push(t))return false;
        return true;
    }
    template<typename Visitor> bool scan(Visitor visit,Buffer<unsigned> *ids=nullptr) {
        LARGE_INTEGER zero={};
        if(!SetFilePointerEx(file,zero,nullptr,FILE_BEGIN))return false;
        char buf[32768],line[MaxLine]; int len=0; DWORD got;bool more=false;
        for(;;) {
            if(!ReadFile(file,buf,sizeof(buf),&got,nullptr))return false;
            if(!got)return len==0&&!more; // do not append onto a truncated record
            for(DWORD i=0;i<got;++i) {
                if(buf[i]=='\n') {
                    if(len && line[len-1]=='\r')--len;
                    line[len]=0; Event e={};
                    if(!strncmp(line,"@order\t",7)){
                        if(!readOrderLine(line+7,more,ids))return false;
                    }else if(more||!decode(line,e)||!visit(e))return false;
                    len=0;
                } else {
                    if(!buf[i] || len>=MaxLine-1)return false;
                    line[len++]=buf[i];
                }
            }
        }
    }
    bool open(const wchar_t *path,unsigned dt) {
        day=dt;last=0;hasOrder=false;
        file=CreateFileW(path,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)return false;
        Buffer<unsigned> ids;
        safe=scan([this](const Event &e){return apply(e);},&ids);
        if(safe&&ids.count){hasOrder=true;safe=applyOrder(ids.v,ids.count);}
        ids.clear();
        return safe;
    }
    void close() {
        if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
        file=INVALID_HANDLE_VALUE;active.clear();safe=false;
    }
    bool append(const char *data,DWORD bytes){
        DWORD wrote=0;LARGE_INTEGER zero={},end;
        if(!safe||!SetFilePointerEx(file,zero,&end,FILE_END))return false;
        if(WriteFile(file,data,bytes,&wrote,nullptr)&&wrote==bytes&&FlushFileBuffers(file))return true;
        if(!SetFilePointerEx(file,end,nullptr,FILE_BEGIN)||!SetEndOfFile(file)||!FlushFileBuffers(file))safe=false;
        return false;
    }
    // Active rows are stored bottom-first. Commit the entire drag in one write.
    bool writeOrder(const Entry *rows,int n){
        if(!safe||n<=0||n!=active.count||n>MaxOrder)return false;
        size_t cap=size_t(n)*11+((n+OrderChunk-1)/OrderChunk)*9+1;
        char *data=(char*)malloc(cap);if(!data)return false;
        size_t used=0;
        for(int i=0;i<n;i++){
            if(i%OrderChunk==0){memcpy(data+used,"@order\t",7);used+=7;}
            int len=snprintf(data+used,cap-used,"%u",rows[n-1-i].id);
            if(len<=0||len>10){free(data);return false;}
            used+=len;
            if(i+1<n)data[used++]=',';
            if((i+1)%OrderChunk==0||i+1==n){data[used++]='\r';data[used++]='\n';}
        }
        bool ok=append(data,(DWORD)used);free(data);
        if(ok)hasOrder=true;
        return ok;
    }
    // Rank IDs instead of repeatedly moving 1 KiB text records. Ignore removed
    // tasks, and leave newer tasks ahead of the saved order.
    bool applyOrder(const unsigned *ids,int n){
        int count=active.count;if(!count||!n)return true;
        struct Rank {unsigned id;int pos;};
        auto compare=[](const void *a,const void *b){
            auto x=((const Rank*)a)->id,y=((const Rank*)b)->id;return (x>y)-(x<y);
        };
        auto lookup=(Rank*)malloc(count*sizeof(Rank));auto rows=(Entry*)malloc(count*sizeof(Entry));
        if(!lookup||!rows){free(lookup);free(rows);return false;}
        for(int i=0;i<count;i++)lookup[i]={active.v[i].id,i};
        qsort(lookup,count,sizeof(Rank),compare);
        int k=0;
        for(int j=n-1;j>=0;j--){
            Rank key={ids[j],0};auto match=(Rank*)bsearch(&key,lookup,count,sizeof(Rank),compare);
            if(!match||match->pos<0)continue;
            auto &src=active.v[match->pos];rows[k++]=src;src.id=0;match->pos=-1;
        }
        for(int i=0;i<count;i++)if(active.v[i].id)rows[k++]=active.v[i];
        free(lookup);free(active.v);active.v=rows;active.cap=count;return true;
    }
    bool commit(char op,unsigned id,const wchar_t *text,const SYSTEMTIME &when) {
        if(!safe)return false;
        int i=find(id); Event e={}; e.date=dayOf(when);e.op=op;
        if(op=='N'||op=='R') {
            if((op=='N' && (last>=0xfffffffe || id)) || (op=='R' && (!id || id>last || (i>=0 && !active.v[i].done))))return false;
            e.item.id=op=='N'?last+1:id;
        } else {
            if(i<0 || !op || !strchr("ECUD",op))return false;
            e.item=active.v[i];
            if(op=='C') { if(e.item.done)return false;e.item.done=e.date; }
            if(op=='U') { if(!e.item.done)return false;e.item.done=0; }
        }
        if(op=='N'||op=='R'||op=='E') {
            if(!text||wcslen(text)>MaxText)return false;
            while(*text && *text<=32)++text;
            wcscpy(e.item.text,text);
            int n=(int)wcslen(text);while(n && e.item.text[n-1]<=32)e.item.text[--n]=0;
            if(!n)return false;
            for(int k=0;k<n;k++)if(e.item.text[k]<32)e.item.text[k]=L' ';
        }
        if(i<0 && !active.space())return false;
        char line[MaxLine];
        int n=snprintf(line,sizeof(line),"%04u-%02u-%02u %02u:%02u:%02u\t%c\t%u\t%u\t",
            when.wYear,when.wMonth,when.wDay,when.wHour,when.wMinute,when.wSecond,op,e.item.id,e.item.done);
        if(n<0 || n>80)return false;
        int m=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,e.item.text,-1,line+n,MaxLine-n-2,nullptr,nullptr);
        if(m<=1)return false;
        n+=m-1;line[n++]='\r';line[n++]='\n';
        return append(line,(DWORD)n)&&apply(e);
    }
};

// The history window retains one page only. Scan backwards in display order
// by taking a slice of the chronological file, never trimming old events.
constexpr int PageSize=7;
struct History {
    Event rows[PageSize];
    int total=0,count=0,page=0;
    unsigned date=0;
    char kind=0;
    wchar_t query[MaxText+1]={};
    bool matches(const Event &e)const {
        return (e.op=='C'||e.op=='D') && (!kind||e.op==kind) && (!date||date==e.date)
            && (!*query||FindNLSStringEx(LOCALE_NAME_USER_DEFAULT,FIND_FROMSTART|NORM_IGNORECASE,e.item.text,-1,query,-1,nullptr,nullptr,nullptr,0)>=0);
    }
    bool load(Store &db,int requested) {
        total=count=0;
        if(!db.scan([this](const Event &e){ if(matches(e))++total;return true; }))return false;
        page=total?(total-1)/PageSize:0;
        if(requested<page)page=requested<0?0:requested;
        int index=total-1-page*PageSize;
        return db.scan([&](const Event &e){
            if(matches(e)) {
                if(index>=0&&index<PageSize) { rows[index]=e;++count; }
                --index;
            }
            return true;
        });
    }
};
