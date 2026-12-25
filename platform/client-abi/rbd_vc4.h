#ifndef RBD_VC4_H
#define RBD_VC4_H
#include <vulkan/vulkan_core.h>

// One serialized VC4 game client. The caller retains the connected socket.
// Use the Bootstrapo app-server-xlibe ICD alone, with VK_KHR_xlib_surface enabled.
// Destroy the Vulkan surface before closing this client.
VkResult rbd_vc4_surface(int socket_fd,VkInstance instance,PFN_vkGetInstanceProcAddr resolve,
                          VkSurfaceKHR *surface);
void rbd_vc4_close(void);
#endif
