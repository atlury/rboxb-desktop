// Opt-in VC4 hardware test. Reuse the desktop's real atomic submission and
// retirement path. Writeback recomposes the same images on a separate CRTC.
#include "../platform/hdmi.c"
#include <linux/sync_file.h>
#include <sys/ioctl.h>

static int wait_scanout(struct pollfd *p) {
    int64_t until=millis()+2000;
    for (;;) {
        int64_t left=until-millis();
        if (left<=0) return 0;
        int n=poll(p,1,(int)left);
        if (n>=0 || errno!=EINTR) return n;
    }
}

static uint32_t tx,wb,bg,fg;
static struct page result_page;

static void require(int ok,const char *step) {
    if (!ok) { fprintf(stderr,"scanout: %s\n",step); exit(1); }
}

static void find_writeback(void) {
    if (drmSetClientCap(card,DRM_CLIENT_CAP_WRITEBACK_CONNECTORS,1)) fail("writeback cap");
    drmModeRes *r=drmModeGetResources(card);
    drmModePlaneRes *planes=drmModeGetPlaneResources(card);
    if (!r || !planes) fail("writeback resources");
    unsigned mask=0;
    for (int i=0;i<r->count_connectors && !wb;i++) {
        drmModeConnector *c=drmModeGetConnector(card,r->connectors[i]);
        if (!c) fail("connector");
        if (c->connector_type==DRM_MODE_CONNECTOR_WRITEBACK && c->count_encoders==1) {
            drmModeEncoder *e=drmModeGetEncoder(card,c->encoders[0]);
            if (!e) fail("writeback encoder");
            wb=c->connector_id;
            mask=e->possible_crtcs;
            drmModeFreeEncoder(e);
        }
        drmModeFreeConnector(c);
    }
    for (int i=0;i<r->count_crtcs && i<32;i++) if (mask==(1u<<i)) tx=r->crtcs[i];
    require(tx && tx!=crtc,"expected a dedicated writeback controller");
    for (unsigned i=0;i<planes->count_planes;i++) {
        drmModePlane *p=drmModeGetPlane(card,planes->planes[i]);
        if (!p) fail("writeback plane");
        if ((p->possible_crtcs&mask) && !p->crtc_id && p->plane_id!=scan.plane && p->plane_id!=plane) {
            uint64_t type;
            property(p->plane_id,DRM_MODE_OBJECT_PLANE,"type",&type);
            if (type==DRM_PLANE_TYPE_PRIMARY && !bg) bg=p->plane_id;
            if (type==DRM_PLANE_TYPE_OVERLAY && !fg) fg=p->plane_id;
        }
        drmModeFreePlane(p);
    }
    printf("TXP connector=%u crtc=%u primary=%u overlay=%u HDMI overlay=%u\n",wb,tx,bg,fg,scan.plane);
    drmModeFreeResources(r);
    drmModeFreePlaneResources(planes);
    require(bg && fg && scan.plane,"missing plane");
}

static void bind_plane(drmModeAtomicReq *req,uint32_t id,uint32_t fb,unsigned width,unsigned height) {
    unsigned p=DRM_MODE_OBJECT_PLANE;
    add(req,id,p,"FB_ID",fb);
    add(req,id,p,"CRTC_ID",fb?tx:0);
    if (!fb) return;
    add(req,id,p,"SRC_X",0);
    add(req,id,p,"SRC_Y",0);
    add(req,id,p,"SRC_W",width<<16);
    add(req,id,p,"SRC_H",height<<16);
    add(req,id,p,"CRTC_X",(W-width)/2);
    add(req,id,p,"CRTC_Y",(H-height)/2);
    add(req,id,p,"CRTC_W",width);
    add(req,id,p,"CRTC_H",height);
}

static void snapshot(void) {
    // Recompose the confirmed HDMI buffers. Neither input is modified until
    // the writeback fence signals success and the second CRTC is disabled.
    uint32_t blob;
    int fence=-1;
    if (drmModeCreatePropertyBlob(card,&mode,sizeof mode,&blob)) fail("writeback mode");
    for (int on=1;on>=0;on--) {
        drmModeAtomicReq *q=drmModeAtomicAlloc();
        if (!q) fail("writeback request");
        add(q,wb,DRM_MODE_OBJECT_CONNECTOR,"CRTC_ID",on?tx:0);
        add(q,tx,DRM_MODE_OBJECT_CRTC,"MODE_ID",on?blob:0);
        add(q,tx,DRM_MODE_OBJECT_CRTC,"ACTIVE",on);
        bind_plane(q,bg,on?scanning->fb:0,W,H);
        if (scan.fb) bind_plane(q,fg,on?scan.fb:0,640,480);
        if (on) {
            add(q,wb,DRM_MODE_OBJECT_CONNECTOR,"WRITEBACK_FB_ID",result_page.fb);
            add(q,wb,DRM_MODE_OBJECT_CONNECTOR,"WRITEBACK_OUT_FENCE_PTR",(uintptr_t)&fence);
        }
        unsigned flags=DRM_MODE_ATOMIC_ALLOW_MODESET;
        if (drmModeAtomicCommit(card,q,flags|DRM_MODE_ATOMIC_TEST_ONLY,NULL)) fail("TXP test");
        if (drmModeAtomicCommit(card,q,flags|(on?DRM_MODE_ATOMIC_NONBLOCK:0),NULL)) fail("TXP commit");
        drmModeAtomicFree(q);
        if (on) {
            struct pollfd p={fence,POLLIN,0};
            struct sync_file_info info={0};
            require(fence>=0 && wait_scanout(&p)==1 && p.revents==POLLIN &&
                    !ioctl(fence,SYNC_IOC_FILE_INFO,&info) && info.status==1,"writeback fence");
            close(fence);
        }
    }
    drmModeDestroyPropertyBlob(card,blob);
}

static void wait_flip(void) {
    struct pollfd p={card,POLLIN,0};
    drmEventContext ctx={.version=3,.page_flip_handler2=flipped};
    require(wait_scanout(&p)==1 && p.revents==POLLIN && !drmHandleEvent(card,&ctx) &&
            !until && scanning,"HDMI flip");
}

static void overlay(uint32_t fb) {
    drmModeAtomicReq *q=drmModeAtomicAlloc();
    if (!q) fail("overlay");
    set_overlay(q,fb,(W-640)/2,(H-480)/2);
    if (drmModeAtomicCommit(card,q,DRM_MODE_ATOMIC_TEST_ONLY,NULL) || submit(q,0)) fail("overlay commit");
    drmModeAtomicFree(q);
    scan.next=fb;
    scan.changing=1;
    wait_flip();
}

// Include a different pattern on every line, with the frame index in every
// row. No rapid full-screen brightness changes.
static uint32_t pixel(unsigned x,unsigned y,unsigned frame) {
    if (x<256) return (((frame^(frame>>1))>>(x/16))&1)?0xffc6ceb2:0xff523e28;
    return 0xff000000 | ((80+(y+frame)%80)<<16) | ((60+(x+frame)%60)<<8) | (28+(x+y+frame)%40);
}

static uint32_t game_pixel(unsigned x,unsigned y,unsigned frame) {
    return 0xff000000 | ((120+(x+frame)%90)<<16) | ((80+(y+frame)%90)<<8) | (40+frame);
}

static int compare(unsigned frame,int report) {
    unsigned ox=(W-640)/2,oy=(H-480)/2;
    for (unsigned y=0;y<H;y++) {
        uint32_t row[2560];
        memcpy(row,result_page.data+y*result_page.pitch,4*W);
        for (unsigned x=0;x<W;x++) {
            uint32_t want=pixel(x,y,frame);
            if (scan.fb && x-ox<640 && y-oy<480) {
                uint32_t g=game_pixel(x-ox,y-oy,frame);
                want=(g>>16&255)|(g&0xff00)|(g<<16);
            }
            if ((row[x]^want)&0xffffff) {
                if (report) fprintf(stderr,"frame %u (%u,%u) expected %06x got %06x\n",frame,x,y,want&0xffffff,row[x]&0xffffff);
                return 0;
            }
        }
    }
    return 1;
}

// One unique position per refresh. Restore the previous strip, damage only
// the moving region, and leave both page ownership and vblank to hdmi.c.
static void sweep(uint32_t *image) {
    unsigned prev=0;
    puts("sweep start");
    trace_flips=1;
    for (unsigned i=0;i<360;i++) {
        unsigned left=i*(W-32)/359;
        for (unsigned y=0;y<H;y++) {
            for (unsigned x=prev;x<left;x++) image[W*y+x]=pixel(x,y,32);
            for (unsigned x=left;x<left+32;x++) image[W*y+x]=0xffe8e8e8;
        }
        present((uint8_t *)image,(struct area){prev,0,left+32,H});
        wait_flip();
        prev=left;
    }
    puts("sweep end");
}

int main(int argc,char **argv) {
    if (argc!=2 || (strcmp(argv[1],"--probe") && strcmp(argv[1],"--verify")) || !geteuid()) return 2;
    setvbuf(stdout,NULL,_IONBF,0);
    direct=1;
    discover(0);
    find_writeback();
    if (!strcmp(argv[1],"--probe")) return 0;
    uint64_t active;
    property(tx,DRM_MODE_OBJECT_CRTC,"ACTIVE",&active);
    require(drmIsMaster(card) && !active && format==DRM_FORMAT_XBGR8888,"exclusive VC4 display required");
    allocate(pages);
    allocate(pages+1);
    allocate(&result_page);
    if (mprotect(result_page.data,result_page.pitch*H,PROT_READ|PROT_WRITE)) fail("writeback map");
    struct page game[2];
    W=640; H=480; format=DRM_FORMAT_XRGB8888;
    allocate(game);
    allocate(game+1);
    W=mode.hdisplay; H=mode.vdisplay; format=DRM_FORMAT_XBGR8888;
    uint32_t *image=malloc(4*W*H);
    if (!image) fail("image");
    for (unsigned f=1;f<=32;f++) {
        capture_id=f>8 && f<=24;
        for (unsigned y=0;y<H;y++)
            for (unsigned x=0;x<W;x++) image[y*W+x]=pixel(x,y,f);
        present((uint8_t *)image,(struct area){0,0,W,H});
        wait_flip();
        if (capture_id) {
            struct page *p=&game[f%2];
            require(p->fb!=scan.fb,"overlay still scanning");
            for (unsigned y=0;y<480;y++) {
                uint32_t *row=(uint32_t *)(p->data+y*p->pitch);
                for (unsigned x=0;x<640;x++) row[x]=game_pixel(x,y,f);
            }
            overlay(p->fb);
        }
        require(!!scan.fb==!!capture_id,"unexpected overlay state");
        snapshot();
        require(compare(f,1),"inconsistent pixels");
        if (f==32) {
            // Negative control on the detached writeback copy only.
            uint32_t *last=(uint32_t *)(result_page.data+(H-1)*result_page.pitch);
            last[W-1]=pixel(W-1,H-1,f-1);
            require(!compare(f,0),"missed a stale final pixel");
        }
        if (!(f%8)) printf("verified %u images\n",f);
    }
    printf("TXP complete: %u RGB pixels, %llu HDMI flips\n",32*W*H,(unsigned long long)flips);
    sweep(image);
    free(image);
    return 0;
}
