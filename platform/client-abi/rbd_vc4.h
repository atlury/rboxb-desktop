#ifndef RBD_VC4_H
#define RBD_VC4_H
#include <vulkan/vulkan_core.h>

// One serialized VC4 game client. The caller retains the connected socket.
// Use the Bootstrapo app-server-xlibe ICD alone, with VK_KHR_xlib_surface enabled.
// Destroy the Vulkan surface before closing this client.
VkResult rbd_vc4_surface(int socket_fd,VkInstance instance,PFN_vkGetInstanceProcAddr resolve,
                          VkSurfaceKHR *surface);
// Optional trusted four-image path. Use both functions for every frame,
// with one acquire at a time, on the same serialized presentation thread.
VkResult rbd_vc4_acquired(VkSwapchainKHR swapchain,uint32_t image);
VkResult rbd_vc4_present(PFN_vkQueuePresentKHR present,VkQueue queue,const VkPresentInfoKHR *info);
// Call on the same thread as presentation. A null callback detaches input.
// Linux EV_KEY and EV_REL, plus type zero for focus (code zero releases all).
typedef void (*RbdInputFn)(unsigned type,unsigned code,int value);
void rbd_vc4_input(RbdInputFn callback);
int rbd_vc4_pump(void);
// Run one normal paired frame on the presentation thread, before play.
// The renderer owns the representative scene. No rehearsal pixels are published.
int rbd_vc4_prepare(void (*draw)(void *),void *scene);
void rbd_vc4_close(void);
#endif
