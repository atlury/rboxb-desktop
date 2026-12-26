// GTK 4 snapshot on a native panel without a GdkDisplay or GtkWindow.
#include "rbd_scene.h"
#include <gtk/gtk.h>

static int draw(RbdClientWin *w,int on) {
    GtkSnapshot *s=gtk_snapshot_new();
    const GdkRGBA bg={0.08,0.12,0.2,1}, ink={1,1,1,1}, accent={0.05,on?0.54:0.29,0.53,1};
    gtk_snapshot_append_color(s,&bg,&GRAPHENE_RECT_INIT(0,0,PANEL_W,PANEL_H));
    gtk_snapshot_append_color(s,&accent,&GRAPHENE_RECT_INIT(48,168,224,64));
    PangoContext *context=pango_font_map_create_context(pango_cairo_font_map_get_default());
    PangoLayout *label=pango_layout_new(context);
    pango_layout_set_text(label,on?"GTK   /   Active":"GTK   /   Ready",-1);
    gtk_snapshot_translate(s,&GRAPHENE_POINT_INIT(96,190));
    gtk_snapshot_append_layout(s,label,&ink);
    g_object_unref(label);
    g_object_unref(context);
    GskRenderNode *node=gtk_snapshot_free_to_node(s);
    uint8_t *b=rbd_win_back_pixels(w);
    cairo_surface_t *surface=cairo_image_surface_create_for_data(b,CAIRO_FORMAT_ARGB32,PANEL_W,PANEL_H,4*PANEL_W);
    cairo_t *cr=cairo_create(surface);
    gsk_render_node_draw(node,cr);
    gsk_render_node_unref(node);
    cairo_surface_flush(surface);
    int failed=cairo_status(cr) || cairo_surface_status(surface);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    // Cairo ARGB32 on little-endian hosts uses BGRA bytes.
    for (size_t i=0;i<w->size;i+=4) { uint8_t t=b[i]; b[i]=b[i+2]; b[i+2]=t; }
    return failed || rbd_toggle(w,"Toggle",48,168,224,64,on) || rbd_win_commit(w) || rbd_win_wait_release(w,2000);
}

int main(void) {
    if (gtk_init_check() || gdk_display_get_default()) return 2;
    RbdClientWin w;
    if (rbd_accept(&w,3,PANEL_W,PANEL_H)) return 1;
    int action,on=0;
    do {
        if (draw(&w,on)) return 1;
        on=!on;
        do { action=rbd_action(&w,"Toggle"); } while (action==RBD_STALE);
    } while (action==1);
    rbd_win_destroy(&w);
    return action!=0;
}
