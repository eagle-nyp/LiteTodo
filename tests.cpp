#include "store.h"
#define CHECK(x) do { if(!(x)){printf("FAIL line %d: %s (%lu)\n",__LINE__,#x,GetLastError());return 1;} ++checks; } while(0)
int main(){
    int checks=0;
    wchar_t temp[MAX_PATH],test[MAX_PATH];
    CHECK(GetTempPathW(MAX_PATH,temp)<MAX_PATH);
    CHECK(GetTempFileNameW(temp,L"ltt",0,test));
    SYSTEMTIME now={2026,12,0,31,23,59,50,0};
    Store s,other; History h;
    CHECK(s.open(test,dayOf(now)));CHECK(!other.open(test,dayOf(now)));
    CHECK(!s.commit('N',0,L"  ",now));
    CHECK(s.commit('N',0,L"  课程 🎉 \t ",now));
    CHECK(s.commit('N',0,L"待完成",now));
    CHECK(s.commit('E',1,L"教案修改 🐱",now));
    CHECK(s.commit('C',1,nullptr,now));CHECK(!s.commit('C',1,nullptr,now));
    CHECK(s.commit('U',1,nullptr,now));CHECK(s.commit('C',1,nullptr,now));
    CHECK(s.commit('N',0,L"第三项",now));CHECK(s.commit('C',3,nullptr,now));
    CHECK(s.commit('D',3,nullptr,now));CHECK(s.active.count==2);
    s.close();CHECK(s.open(test,20261231));CHECK(s.active.count==2 && s.active.v[0].done==20261231);
    CHECK(h.load(s,0) && h.count==4 && h.rows[0].op=='D' && h.rows[1].op=='C');
    CHECK(!wcscmp(h.rows[2].item.text,L"教案修改 🐱"));
    s.prune(20270101); CHECK(s.active.count==1 && s.find(2)==0);
    s.close();CHECK(s.open(test,20270101) && s.active.count==1);
    now={2027,1,0,1,0,1,4,0};CHECK(s.commit('R',3,L"第三项",now));CHECK(!s.commit('R',3,L"第三项",now));
    CHECK(s.commit('D',3,nullptr,now));
    h.date=20261231;h.kind='D';CHECK(h.load(s,0) && h.total==1);
    h.kind='C';wcscpy(h.query,L"教案");CHECK(h.load(s,0) && h.total==2);
    h.date=0;h.kind=0;h.query[0]=0;
    wchar_t big[MaxText+1];wmemset(big,L'测',MaxText);big[MaxText]=0;
    for(int i=0;i<24;i++){CHECK(s.commit('N',0,big,now));CHECK(s.commit('D',s.last,nullptr,now));}
    CHECK(h.load(s,1)&&h.count==7&&h.rows[0].item.id==20);
    CHECK(h.load(s,99)&&h.count==1&&h.rows[0].item.id==1);
    s.close();CHECK(s.open(test,20990101)&&s.active.count==1&&s.last==27);
    CHECK(h.load(s,0)&&h.total==29);
    LARGE_INTEGER z={},length={},after={};DWORD n;
    CHECK(SetFilePointerEx(s.file,z,nullptr,FILE_END)&&WriteFile(s.file,"partial",7,&n,nullptr));
    CHECK(GetFileSizeEx(s.file,&length));s.close();CHECK(!s.open(test,20990101));
    CHECK(!s.commit('N',0,L"not allowed",now));CHECK(GetFileSizeEx(s.file,&after)&&after.QuadPart==length.QuadPart);
    s.close();CHECK(DeleteFileW(test));
    // Cross multiple order chunks and the 32 KiB input buffer. Reordering must
    // neither insert tasks into history nor change the next ID.
    CHECK(GetTempFileNameW(temp,L"ltt",0,test)&&s.open(test,dayOf(now)));
    for(int i=0;i<2*OrderChunk+1;i++)CHECK(s.commit('N',0,L"模拟清单",now));
    CHECK(!s.hasOrder);
    for(int i=0;i<32;i++)CHECK(s.writeOrder(s.active.v,s.active.count));
    Entry first=s.active.v[0];s.active.v[0]=s.active.v[s.active.count-1];s.active.v[s.active.count-1]=first;
    CHECK(s.writeOrder(s.active.v,s.active.count));
    CHECK(s.commit('D',2,nullptr,now)&&s.commit('N',0,L"新事项",now));
    s.close();CHECK(s.open(test,dayOf(now))&&s.hasOrder);
    CHECK(s.last==2*OrderChunk+2&&s.find(s.last)==s.active.count-1&&s.find(1)==s.active.count-2&&s.find(2)<0&&s.find(s.last-1)==0);
    CHECK(h.load(s,0)&&h.total==1&&h.rows[0].item.id==2);
    const char partial[]="@order\t1,3,\r\n";
    CHECK(s.append(partial,sizeof(partial)-1));s.close();
    CHECK(!s.open(test,dayOf(now))&&!s.safe&&!s.writeOrder(s.active.v,s.active.count));
    s.close();CHECK(DeleteFileW(test));
    CHECK(GetTempFileNameW(temp,L"ltt",0,test));
    HANDLE sample=CreateFileW(test,GENERIC_WRITE,0,nullptr,TRUNCATE_EXISTING,0,nullptr);
    CHECK(sample!=INVALID_HANDLE_VALUE);
    char batch[16384];int pos=0;
    for(int i=1;i<=5000;++i){
        pos+=snprintf(batch+pos,sizeof(batch)-pos,"2025-01-01 08:30:01\tN\t%d\t0\tSample %d\r\n2025-01-01 08:31:01\tC\t%d\t20250101\tSample %d\r\n",i,i,i,i);
        if(pos>15000||i==5000){if(!WriteFile(sample,batch,pos,&n,nullptr)||n!=(DWORD)pos)return 1;pos=0;}
    }
    CloseHandle(sample);
    LARGE_INTEGER freq,a,b,c;QueryPerformanceFrequency(&freq);QueryPerformanceCounter(&a);
    CHECK(s.open(test,20270101));CHECK(s.active.count==0 && s.last==5000);QueryPerformanceCounter(&b);
    CHECK(h.load(s,0)&&h.total==5000&&h.rows[0].item.id==5000);QueryPerformanceCounter(&c);
    CHECK(h.load(s,714)&&h.count==2&&h.rows[1].item.id==1);
    printf("10k lines: replay %.1f ms, first page %.1f ms\n",(b.QuadPart-a.QuadPart)*1000./freq.QuadPart,(c.QuadPart-b.QuadPart)*1000./freq.QuadPart);
    s.close();CHECK(DeleteFileW(test));printf("PASS: %d checks\n",checks);return 0;
}
