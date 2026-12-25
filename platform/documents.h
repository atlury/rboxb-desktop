#pragma once
#include <sys/stat.h>
#define PPM "P6\n320 180\n255\n"
enum { LIMIT=4096, RGB_BYTES=320*180*3, HEADER=sizeof PPM-1 };
static inline int notes_dir(void) {
    int d=open("notes",O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    struct stat st;
    if (d>=0 && (fstat(d,&st) || st.st_uid!=geteuid() || (st.st_mode&077))) {
        close(d); return -1;
    }
    return d;
}

// Named documents are selected by the trusted role, never a path in a request.
static inline int private_read(int d,const char *name,unsigned char *buf,size_t cap) {
    int fd=openat(d,name,O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
    if (fd<0) return errno==ENOENT?-6:-1;
    struct stat st;
    int n=-1;
    if (!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_uid==geteuid() && st.st_nlink==1 &&
        !(st.st_mode&077) && st.st_size>=0 && st.st_size<=(off_t)cap &&
        read(fd,buf,cap)==st.st_size) n=st.st_size;
    close(fd);
    return n;
}

static inline int publish(int d,const char *name,const void *data,size_t n,int exclusive) {
    char tmp[40];
    snprintf(tmp,sizeof tmp,".save-%ld",(long)getpid());
    int fd=openat(d,tmp,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
    if (fd<0) return -1;
    int ok=write(fd,data,n)==(ssize_t)n && !fsync(fd);
    if (close(fd) || !ok || renameat2(d,tmp,d,name,exclusive?RENAME_NOREPLACE:0)) {
        unlinkat(d,tmp,0); return -1;
    }
    return fsync(d)?-2:0;
}


static inline const char *setting_file(int id) {
    return id==11?"Wallpaper":"Layout";
}
static inline int saved_setting(int id) {
    unsigned char value=0;
    int d=notes_dir();
    if (d<0) return 0;
    int n=private_read(d,setting_file(id),&value,1);
    close(d);
    return n==1 && value==1;
}
