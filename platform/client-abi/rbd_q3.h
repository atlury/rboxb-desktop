#pragma once
// Optional ioquake3 integration. Include once in the renderer, with the
// engine's code/ on the include path. The desktop never links to this API.
#include <linux/input-event-codes.h>
#include "client/keycodes.h"
#include "qcommon/qcommon.h"

static void rbd_q3_input(unsigned type,unsigned code,int value) {
    static unsigned char down[KEY_MAX+1],refs[MAX_KEYS];
    static const char row[]="  1234567890-=  qwertyuiop[]  asdfghjkl;'  \\zxcvbnm,./";
    static const char shifted[]="  !@#$%^&*()_+  QWERTYUIOP{}  ASDFGHJKL:\"  |ZXCVBNM<>?";
    static const unsigned short keys[KEY_MAX+1]={
        [KEY_ESC]=K_ESCAPE,[KEY_ENTER]=K_ENTER,[KEY_LEFTCTRL]=K_CTRL,[KEY_RIGHTCTRL]=K_CTRL,
        [KEY_LEFTSHIFT]=K_SHIFT,[KEY_RIGHTSHIFT]=K_SHIFT,[KEY_LEFTALT]=K_ALT,[KEY_RIGHTALT]=K_ALT,
        [KEY_SPACE]=K_SPACE,[KEY_BACKSPACE]=K_BACKSPACE,[KEY_TAB]=K_TAB,[KEY_CAPSLOCK]=K_CAPSLOCK,
        [KEY_UP]=K_UPARROW,[KEY_DOWN]=K_DOWNARROW,[KEY_LEFT]=K_LEFTARROW,[KEY_RIGHT]=K_RIGHTARROW,
        [KEY_HOME]=K_HOME,[KEY_END]=K_END,[KEY_INSERT]=K_INS,[KEY_DELETE]=K_DEL,[KEY_PAUSE]=K_PAUSE,
        [KEY_PAGEUP]=K_PGUP,[KEY_PAGEDOWN]=K_PGDN,[KEY_GRAVE]=K_CONSOLE,[KEY_F11]=K_F11,
        [KEY_KPENTER]=K_KP_ENTER,[KEY_KPPLUS]=K_KP_PLUS,[KEY_KPMINUS]=K_KP_MINUS,
        [KEY_KPASTERISK]=K_KP_STAR,[KEY_KPSLASH]=K_KP_SLASH,[KEY_KPDOT]=K_KP_DEL,
        [KEY_KP7]=K_KP_HOME,[KEY_KP8]=K_KP_UPARROW,[KEY_KP9]=K_KP_PGUP,[KEY_KP4]=K_KP_LEFTARROW,
        [KEY_KP5]=K_KP_5,[KEY_KP6]=K_KP_RIGHTARROW,[KEY_KP1]=K_KP_END,[KEY_KP2]=K_KP_DOWNARROW,
        [KEY_KP3]=K_KP_PGDN,[KEY_KP0]=K_KP_INS,[KEY_NUMLOCK]=K_KP_NUMLOCK,
        [BTN_LEFT]=K_MOUSE1,[BTN_RIGHT]=K_MOUSE2,[BTN_MIDDLE]=K_MOUSE3,[BTN_SIDE]=K_MOUSE4,[BTN_EXTRA]=K_MOUSE5
    };
    if (!type) {
        if (!code) for (unsigned i=0;i<=KEY_MAX;i++) if (down[i]) rbd_q3_input(EV_KEY,i,0);
        return;
    }
    if (type==EV_REL) {
        if (code==REL_WHEEL && value) {
            int k=value>0?K_MWHEELUP:K_MWHEELDOWN;
            for (int n=0;n<16 && value;n++,value+=value>0?-1:1) {
                Com_QueueEvent(0,SE_KEY,k,1,0,NULL);
                Com_QueueEvent(0,SE_KEY,k,0,0,NULL);
            }
        } else if (code==REL_X || code==REL_Y)
            Com_QueueEvent(0,SE_MOUSE,code==REL_X?value:0,code==REL_Y?value:0,0,NULL);
        return;
    }
    if (type!=EV_KEY || code>KEY_MAX || value<0 || value>2) return;
    int printable=code<sizeof row-1 && row[code]!=' ';
    unsigned k=printable?(unsigned)row[code]:keys[code];
    if (code>=KEY_F1 && code<=KEY_F10) k=K_F1+code-KEY_F1;
    if (!k || k>=MAX_KEYS || (value==2 && !down[code])) return;
    if (!!value!=down[code]) {
        down[code]=!!value;
        if (value?refs[k]++==0:--refs[k]==0) Com_QueueEvent(0,SE_KEY,k,!!value,0,NULL);
    }
    if (value && (printable || k==K_SPACE || k==K_BACKSPACE)) {
        int ch=printable && refs[K_SHIFT]?(unsigned)shifted[code]:k;
        if (refs[K_CTRL] && k>='a' && k<='z') ch=k-'a'+1;
        Com_QueueEvent(0,SE_CHAR,k==K_BACKSPACE?8:ch,0,0,NULL);
    }
}
