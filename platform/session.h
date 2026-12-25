#pragma once
#include <stdint.h>
#include "apps.h"
#include <stddef.h>

int rbd_under(uint8_t *pixels,size_t len,int x,int y,int w,int h,int moving);
int rbd_ticket(unsigned id,const uint8_t *token,size_t n);
int rbd_take(void);
int rbd_trim(void);
int rbd_cursor(int x,int y);
int rbd_capture(const unsigned char *rgb,size_t n);
int rbd_start(int action);
int rbd_show(const uint8_t *rgba,size_t len,int x,int y,int width,int height);
int rbd_stop(unsigned id);
int rbd_setting(unsigned id);
int rbd_resize(unsigned id,unsigned w,unsigned h);
int rbd_launch(unsigned id,unsigned w,unsigned h);
int rbd_copy(unsigned id,uint8_t *dst,size_t len,int x,int y);
int rbd_tree(unsigned id);
int rbd_hit(unsigned id,int x,int y);
int rbd_input(unsigned id,const uint8_t *data,size_t n);
int rbd_alerts(void);
int rbd_describe(const char *text,size_t n);
int rbd_minute(int mode);
int rbd_next(uint8_t *data,size_t cap);
int rbd_look(void);
int rbd_connect(void);
int rbd_size(void);
int rbd_button_action(const char *name,size_t n,const char *cmd,size_t len,int x,int y,int r,int b);
int rbd_post(int dirty);
int rbd_wait(uint8_t *data,size_t cap);
int rbd_files(const char *cmd,size_t n,const char *filter,size_t len,unsigned page,void *out,size_t cap);
int rbd_tool(const char *cmd,size_t n,void *out,size_t cap);
int rbd_note(int save,void *buf,size_t cap,size_t n);
int rbd_extract(const void *bytes,size_t n);
int rbd_frame(void *bytes,size_t n);
int rbd_fetch(const char *cmd,size_t n,void *out,size_t cap);
int rbd_game(int enable);
void rbd_grab(unsigned generation);
void rbd_keymap(int swap);
void rbd_seat(int fd,int enable,int w,int h);
void *rbd_read_input(void *unused);
int media_start(int d,int work);
void media_loop(int work,int event);
int media_read(unsigned char *dst);
