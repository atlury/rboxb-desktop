#pragma once
#include <sys/stat.h>
#include <sys/random.h>
#include <sys/file.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <errno.h>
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

static inline int locked_notes(void) {
    int d=notes_dir();
    if (d>=0 && TEMP_FAILURE_RETRY(flock(d,LOCK_EX|LOCK_NB))) { close(d); return -1; }
    return d;
}

static inline int read_full(int fd,unsigned char *p,size_t n) {
    while (n) {
        ssize_t r=TEMP_FAILURE_RETRY(read(fd,p,n));
        if (r<=0) return -1;
        p+=r; n-=r;
    }
    return 0;
}

// Named documents are selected by the trusted role, never a path in a request.
static inline int private_read(int d,const char *name,unsigned char *buf,size_t cap) {
    int fd=openat(d,name,O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
    if (fd<0) return errno==ENOENT?-6:-1;
    struct stat st;
    int n=-1;
    if (!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_uid==geteuid() && st.st_nlink==1 &&
        !(st.st_mode&077) && st.st_size>=0 && st.st_size<=(off_t)cap &&
        !read_full(fd,buf,st.st_size)) {
        unsigned char extra;
        if (!TEMP_FAILURE_RETRY(read(fd,&extra,1))) n=st.st_size;
    }
    close(fd);
    return n;
}

static inline int publish(int d,const char *name,const void *data,size_t n,int exclusive) {
    char tmp[40];
    int fd=-1;
    for (int i=0;i<4 && fd<0;i++) {
        unsigned long long nonce;
        if (TEMP_FAILURE_RETRY(getrandom(&nonce,sizeof nonce,0))!=sizeof nonce) return -1;
        snprintf(tmp,sizeof tmp,".save-%016llx",nonce);
        fd=openat(d,tmp,O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC|O_NOFOLLOW,0600);
        if (fd<0 && errno!=EEXIST) return -1;
    }
    if (fd<0) return -1;
    const unsigned char *p=data;
    while (n) {
        ssize_t written=TEMP_FAILURE_RETRY(write(fd,p,n));
        if (written<=0) break;
        p+=written; n-=written;
    }
    int ok=!n && !TEMP_FAILURE_RETRY(fsync(fd));
    if (close(fd) || !ok || renameat2(d,tmp,d,name,exclusive?RENAME_NOREPLACE:0)) {
        unlinkat(d,tmp,0); return -1;
    }
    return TEMP_FAILURE_RETRY(fsync(d))?-2:0;
}


static inline const char *setting_file(int id) {
    return id==APP_PREFS?"Wallpaper":"Layout";
}
static inline int saved_setting(int id) {
    unsigned char value=0;
    int d=notes_dir();
    if (d<0) return 0;
    int n=private_read(d,setting_file(id),&value,1);
    close(d);
    return n==1 && value<=(id==APP_KEYMAP?31:1)?value:0;
}
