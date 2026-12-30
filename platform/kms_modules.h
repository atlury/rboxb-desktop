// Both initramfs builders record the module dependency order. Validate the
// complete manifest before handing any module descriptor to the kernel.
static void load_modules(void) {
    int dir=open("/mods",O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC|O_RDONLY);
    if (dir<0) return;
    int list=openat(dir,"allowlist.txt",O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
    struct stat st;
    char names[128*256+1];
    if (list<0 || fstat(list,&st) || !S_ISREG(st.st_mode) ||
        st.st_size<=0 || (size_t)st.st_size>=sizeof names ||
        read(list,names,sizeof names)!=st.st_size || memchr(names,0,st.st_size)) goto invalid;
    char *end=names+st.st_size;
    *end=0;
    for (char *p=names; p<end;) {
        char *nl=strchr(p,'\n');
        if (!nl || nl-p<=3 || nl-p>255 || memchr(p,'/',nl-p) || memcmp(nl-3,".ko",3)) goto invalid;
        *nl=0;
        p=nl+1;
    }
    for (char *p=names; p<end; p+=strlen(p)+1) {
        int fd=openat(dir,p,O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
        if (fd<0) continue;
        if (!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_size>0 &&
            syscall(SYS_finit_module,fd,"",0)) perror(p);
        close(fd);
    }
    goto out;
invalid:
    fputs("[RBD-MOD-DENY] missing or invalid module manifest\n",stderr);
out:
    if (list>=0) close(list);
    close(dir);
}
