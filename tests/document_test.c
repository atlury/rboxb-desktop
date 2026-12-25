// Inject a failed publication after the new file is synced and before the rename.
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <unistd.h>
#include <sys/syscall.h>
#include <stdio.h>
static int fail;
static int replace(int d,const char *src,int dir,const char *dst,unsigned flags) {
    if (fail) { errno=EIO; return -1; }
    return syscall(SYS_renameat2,d,src,dir,dst,flags);
}
#define renameat2 replace
#include "../platform/panel.c"
int main(void) {
    char root[]="/tmp/rbd-doc-XXXXXX";
    assert(mkdtemp(root) && !chdir(root) && !mkdir("notes",0700));
    // Exercise each role with well-formed requests for another service.
    for (unsigned id=1;id<=22;id++) {
        win.win_id=id;
        struct message m={.op=LOAD};
        if (id!=EDIT && id!=14 && id!=15) assert(serve(&m,0)==-1);
        m.op=RUN;
        memcpy(m.data,"uname",5);
        if (id!=TERM) assert(serve(&m,5)==-1);
        m.op=EXPAND;
        if (id!=18) assert(serve(&m,1)==-1);
    }
    unsigned char data[LIMIT]={0};
    assert(document("Note.txt",0,data,0)==0);
    data[0]='A';
    assert(!document("Note.txt",1,data,1));
    fail=1;
    data[0]='B';
    assert(document("Note.txt",1,data,1)==-1);
    assert(document("Note.txt",0,data,0)==1 && data[0]=='A');
    assert(!unlink("notes/Note.txt") && !symlink("missing","notes/Note.txt"));
    assert(document("Note.txt",1,data,1)<0);
    assert(!unlink("notes/Note.txt") && !rmdir("notes") && !chdir("/") && !rmdir(root));
}
