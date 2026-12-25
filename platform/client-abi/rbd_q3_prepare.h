#pragma once
// Include in the renderer after its render_export.h declarations.
// Supply the level's initial camera at the end of registration.
#include "rbd_vc4.h"

static void rbd_q3_draw(void *view) {
    RE_BeginFrame(STEREO_CENTER);
    RE_ClearScene();
    RE_RenderScene(view);
    RE_EndFrame(NULL,NULL);
}

static int rbd_q3_prepare(const refdef_t *camera) {
    if (!camera || camera->width!=640 || camera->height!=480 ||
        camera->x || camera->y || (camera->rdflags&RDF_NOWORLDMODEL)) return -1;
    refdef_t view=*camera;
    return rbd_vc4_prepare(rbd_q3_draw,&view);
}
