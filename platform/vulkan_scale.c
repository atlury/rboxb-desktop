// Offscreen nearest scaling of one 640x400 RGBA desktop frame. No WSI or display ownership.
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <vulkan/vulkan.h>

enum { W=640, H=400 };
#define VK(call) do { VkResult r=(call); if (r!=VK_SUCCESS) { \
    fprintf(stderr,"%s failed (%d)\n",#call,r); exit(1); } } while (0)

static VkDevice dev;
static VkPhysicalDeviceMemoryProperties mem;
static VkDeviceMemory allocate(VkMemoryRequirements req, VkMemoryPropertyFlags flags) {
    for (uint32_t i=0; i<mem.memoryTypeCount; i++) {
        if (!(req.memoryTypeBits & (1u<<i)) || (mem.memoryTypes[i].propertyFlags & flags)!=flags) continue;
        VkDeviceMemory m;
        VK(vkAllocateMemory(dev,&(VkMemoryAllocateInfo){.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
           .allocationSize=req.size,.memoryTypeIndex=i},NULL,&m));
        return m;
    }
    fputs("no matching Vulkan heap\n",stderr);
    exit(1);
}

// Linear staging respects the device row pitch. Only optimal images are blitted.
static VkImage make_image(unsigned i,int linear,VkDeviceMemory *memory) {
    VkImage image;
    VK(vkCreateImage(dev,&(VkImageCreateInfo){.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType=VK_IMAGE_TYPE_2D,.format=VK_FORMAT_R8G8B8A8_UNORM,.extent={W<<i,H<<i,1},
        .mipLevels=1,.arrayLayers=1,.samples=VK_SAMPLE_COUNT_1_BIT,
        .tiling=linear?VK_IMAGE_TILING_LINEAR:VK_IMAGE_TILING_OPTIMAL,
        .initialLayout=linear && !i?VK_IMAGE_LAYOUT_PREINITIALIZED:VK_IMAGE_LAYOUT_UNDEFINED,
        .usage=linear?(i?VK_IMAGE_USAGE_TRANSFER_DST_BIT:VK_IMAGE_USAGE_TRANSFER_SRC_BIT):
                      (VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT)},NULL,&image));
    VkMemoryRequirements req;
    vkGetImageMemoryRequirements(dev,image,&req);
    *memory=allocate(req,linear?VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT:0);
    VK(vkBindImageMemory(dev,image,*memory,0));
    return image;
}

static void transition(VkCommandBuffer cmd, VkImage image, int readable) {
    VkImageMemoryBarrier b={.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,.image=image,
        .srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,
        .subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1},
        .oldLayout=readable?VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:VK_IMAGE_LAYOUT_UNDEFINED,
        .newLayout=readable?VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcAccessMask=readable?VK_ACCESS_TRANSFER_WRITE_BIT:0,
        .dstAccessMask=readable?VK_ACCESS_TRANSFER_READ_BIT:VK_ACCESS_TRANSFER_WRITE_BIT};
    vkCmdPipelineBarrier(cmd,readable?VK_PIPELINE_STAGE_TRANSFER_BIT:VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&b);
}

int main(void) {
    VkInstance instance;
    VK(vkCreateInstance(&(VkInstanceCreateInfo){.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO},NULL,&instance));
    VkPhysicalDevice gpu;
    uint32_t n=1;
    VK(vkEnumeratePhysicalDevices(instance,&n,&gpu));
    if (n!=1) return 1; // pick one ICD explicitly
    VkPhysicalDeviceProperties info;
    vkGetPhysicalDeviceProperties(gpu,&info);
    vkGetPhysicalDeviceMemoryProperties(gpu,&mem);
    VkFormatProperties fmt;
    vkGetPhysicalDeviceFormatProperties(gpu,VK_FORMAT_R8G8B8A8_UNORM,&fmt);
    fprintf(stderr,"Vulkan %s type=%d optimal=%x linear=%x\n",info.deviceName,info.deviceType,fmt.optimalTilingFeatures,fmt.linearTilingFeatures);
    unsigned need=VK_FORMAT_FEATURE_BLIT_SRC_BIT|VK_FORMAT_FEATURE_BLIT_DST_BIT;
    if ((fmt.optimalTilingFeatures&need)!=need) return 1;
    VkQueueFamilyProperties qs[16];
    uint32_t family=0;
    n=16;
    vkGetPhysicalDeviceQueueFamilyProperties(gpu,&n,qs);
    while (family<n && !(qs[family].queueFlags & VK_QUEUE_GRAPHICS_BIT)) family++;
    if (family==n) return 1;
    float priority=1;
    VkDeviceQueueCreateInfo q={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex=family,.queueCount=1,.pQueuePriorities=&priority};
    VK(vkCreateDevice(gpu,&(VkDeviceCreateInfo){.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount=1,.pQueueCreateInfos=&q},NULL,&dev));
    VkQueue queue;
    vkGetDeviceQueue(dev,family,0,&queue);
    VkImage host[2];
    VkDeviceMemory memhost[2];
    VkSubresourceLayout layout[2];
    void *base[2];
    for (unsigned i=0;i<2;i++) {
        host[i]=make_image(i,1,&memhost[i]);
        vkGetImageSubresourceLayout(dev,host[i],&(VkImageSubresource){VK_IMAGE_ASPECT_COLOR_BIT,0,0},&layout[i]);
        VK(vkMapMemory(dev,memhost[i],0,VK_WHOLE_SIZE,0,&base[i]));
    }
    for (int y=0;y<H;y++)
        if (fread((char*)base[0]+layout[0].offset+layout[0].rowPitch*y,1,4*W,stdin)!=4*W) return 1;
    VkCommandPool pool;
    VkCommandBuffer cmd;
    VK(vkCreateCommandPool(dev,&(VkCommandPoolCreateInfo){.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .queueFamilyIndex=family},NULL,&pool));
    VK(vkAllocateCommandBuffers(dev,&(VkCommandBufferAllocateInfo){.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool=pool,.commandBufferCount=1},&cmd));
    VK(vkBeginCommandBuffer(cmd,&(VkCommandBufferBeginInfo){.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}));
    VkImage img[2];
    VkDeviceMemory backing[2];
    for (unsigned i=0;i<2;i++) {
        img[i]=make_image(i,0,&backing[i]);
        transition(cmd,img[i],0);
    }
    VkImageSubresourceLayers layer={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    VkImageMemoryBarrier b={.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,.image=host[0],
        .srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,
        .subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1},
        .oldLayout=VK_IMAGE_LAYOUT_PREINITIALIZED,.newLayout=VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .srcAccessMask=VK_ACCESS_HOST_WRITE_BIT,.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT};
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_HOST_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&b);
    transition(cmd,host[1],0);
    VkImageCopy region={.srcSubresource=layer,.dstSubresource=layer,.extent={W,H,1}};
    vkCmdCopyImage(cmd,host[0],VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,img[0],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&region);
    transition(cmd,img[0],1);
    VkImageBlit blit={.srcSubresource=layer,.srcOffsets={{0,0,0},{W,H,1}},
        .dstSubresource=layer,.dstOffsets={{0,0,0},{2*W,2*H,1}}};
    vkCmdBlitImage(cmd,img[0],VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,img[1],
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&blit,VK_FILTER_NEAREST);
    transition(cmd,img[1],1);
    region.extent=(VkExtent3D){2*W,2*H,1};
    vkCmdCopyImage(cmd,img[1],VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,host[1],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&region);
    b.image=host[1]; b.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; b.newLayout=VK_IMAGE_LAYOUT_GENERAL;
    b.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT; b.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,NULL,0,NULL,1,&b);
    VK(vkEndCommandBuffer(cmd));
    VkFence fence;
    VK(vkCreateFence(dev,&(VkFenceCreateInfo){.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO},NULL,&fence));
    struct timespec start,end;
    if (clock_gettime(CLOCK_MONOTONIC,&start)) return 1;
    VK(vkQueueSubmit(queue,1,&(VkSubmitInfo){.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount=1,.pCommandBuffers=&cmd},fence));
    VK(vkWaitForFences(dev,1,&fence,VK_TRUE,3000000000ULL));
    if (clock_gettime(CLOCK_MONOTONIC,&end)) return 1;
    fprintf(stderr,"submit_to_fence_us=%lld\n",
        ((end.tv_sec-start.tv_sec)*1000000000LL+end.tv_nsec-start.tv_nsec)/1000);
    int ok=1;
    for (int y=0;y<2*H;y++)
        if (fwrite((char*)base[1]+layout[1].offset+layout[1].rowPitch*y,1,8*W,stdout)!=8*W) return 1;
    if (fflush(stdout)) ok=0;
    vkDestroyFence(dev,fence,NULL);
    vkDestroyCommandPool(dev,pool,NULL);
    for (int i=0;i<2;i++) { vkDestroyImage(dev,img[i],NULL); vkFreeMemory(dev,backing[i],NULL); }
    for (int i=0;i<2;i++) {
        vkUnmapMemory(dev,memhost[i]);
        vkDestroyImage(dev,host[i],NULL);
        vkFreeMemory(dev,memhost[i],NULL);
    }
    vkDestroyDevice(dev,NULL);
    vkDestroyInstance(instance,NULL);
    return !ok;
}
