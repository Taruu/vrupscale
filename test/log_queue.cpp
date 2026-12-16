// Deliberately hold the file lock while the render-side producer fills the queue.
#include "../src/log.cpp"
#include <cassert>
namespace vu { void ControlNoteEvent(int,const char*) {} }
int main()
{
    using namespace vu;
    const auto path=L"queue-"+std::to_wstring(GetCurrentProcessId())+L".log";
    FILE *f=_wfopen(path.c_str(),L"wb");
    assert(f && _fseeki64(f,16LL*1024*1024-1,SEEK_SET)==0);
    fputc('x',f); fclose(f);
    f=nullptr;
    RotateLog(f,path,64);
    assert(f && !_ftelli64(f) && GetFileAttributesW((path+L".1").c_str())!=INVALID_FILE_ATTRIBUTES);
    for (int i=0;i<6;++i) {
        fputc('0'+i,f);
        RotateLog(f,path,16LL*1024*1024);
        assert(f);
    }
    fclose(f);
    assert(GetFileAttributesW((path+L".4").c_str())!=INVALID_FILE_ATTRIBUTES &&
           GetFileAttributesW((path+L".5").c_str())==INVALID_FILE_ATTRIBUTES);
    puts("PASS 16 MiB rotation on restart and five generations");
    LogOpen(path);
    EnterCriticalSection(&g_fileLock);
    for (int i=0;i<4096+128;++i) LogWrite(1,"record %d",i);
    for (int i=0;i<12;++i) LogMetric(true,"{}");
    assert(LogDrops()==140 && g_logQueue.size()==4096);
    LeaveCriticalSection(&g_fileLock);
    LogFlush();
    assert(g_logQueue.empty());
    LogWrite(1,"writer recovered");
    LogFlush();
    f=_wfopen(path.c_str(),L"rb");
    assert(f);
    char line[256];
    bool good=false,recovered=false;
    while (fgets(line,sizeof(line),f)) {
        assert(strlen(line)>=25 && line[4]=='-' && line[10]=='T' && line[19]=='.' && line[23]=='Z' && line[24]==' ');
        if (strstr(line,"Dropped records: 140")) good=true;
        if (strstr(line,"writer recovered")) recovered=true;
    }
    fclose(f);
    assert(good && recovered && LogDrops()==140);
    puts("PASS bounded asynchronous queue, dropped-record count and recovery");
    return 0;
}
