// Offscreen nearest scaling of one 640x400 RGBA desktop frame. No WSI or display ownership.
#include <stdio.h>
#include <stdlib.h>
#include <vulkan/vulkan.h>

enum { W=640, H=400, N=W*H*4 };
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
    fprintf(stderr,"Vulkan %s type=%d optimal=%x\n",info.deviceName,info.deviceType,fmt.optimalTilingFeatures);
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
    VkBuffer buf;
    VK(vkCreateBuffer(dev,&(VkBufferCreateInfo){.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size=5*N,.usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT},NULL,&buf));
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(dev,buf,&req);
    VkDeviceMemory host=allocate(req,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    VK(vkBindBufferMemory(dev,buf,host,0));
    void *pixels;
    VK(vkMapMemory(dev,host,0,5*N,0,&pixels));
    if (fread(pixels,1,N,stdin)!=N) return 1;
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
        VK(vkCreateImage(dev,&(VkImageCreateInfo){.sType=VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
            .imageType=VK_IMAGE_TYPE_2D,.format=VK_FORMAT_R8G8B8A8_UNORM,.extent={W<<i,H<<i,1},
            .mipLevels=1,.arrayLayers=1,.samples=VK_SAMPLE_COUNT_1_BIT,
            .usage=VK_IMAGE_USAGE_TRANSFER_SRC_BIT|VK_IMAGE_USAGE_TRANSFER_DST_BIT},NULL,&img[i]));
        vkGetImageMemoryRequirements(dev,img[i],&req);
        backing[i]=allocate(req,0);
        VK(vkBindImageMemory(dev,img[i],backing[i],0));
        transition(cmd,img[i],0);
    }
    VkImageSubresourceLayers layer={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
    VkBufferImageCopy region={.imageSubresource=layer,.imageExtent={W,H,1}};
    vkCmdCopyBufferToImage(cmd,buf,img[0],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&region);
    transition(cmd,img[0],1);
    VkImageBlit blit={.srcSubresource=layer,.srcOffsets={{0,0,0},{W,H,1}},
        .dstSubresource=layer,.dstOffsets={{0,0,0},{2*W,2*H,1}}};
    vkCmdBlitImage(cmd,img[0],VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,img[1],
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&blit,VK_FILTER_NEAREST);
    transition(cmd,img[1],1);
    region=(VkBufferImageCopy){.bufferOffset=N,.imageSubresource=layer,.imageExtent={2*W,2*H,1}};
    vkCmdCopyImageToBuffer(cmd,img[1],VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,buf,1,&region);
    VkMemoryBarrier host_read={.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,.dstAccessMask=VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&host_read,0,NULL,0,NULL);
    VK(vkEndCommandBuffer(cmd));
    VkFence fence;
    VK(vkCreateFence(dev,&(VkFenceCreateInfo){.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO},NULL,&fence));
    VK(vkQueueSubmit(queue,1,&(VkSubmitInfo){.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount=1,.pCommandBuffers=&cmd},fence));
    VK(vkWaitForFences(dev,1,&fence,VK_TRUE,3000000000ULL));
    int ok=fwrite((unsigned char *)pixels+N,1,4*N,stdout)==4*N && !fflush(stdout);
    vkDestroyFence(dev,fence,NULL);
    vkDestroyCommandPool(dev,pool,NULL);
    for (int i=0;i<2;i++) { vkDestroyImage(dev,img[i],NULL); vkFreeMemory(dev,backing[i],NULL); }
    vkUnmapMemory(dev,host);
    vkDestroyBuffer(dev,buf,NULL);
    vkFreeMemory(dev,host,NULL);
    vkDestroyDevice(dev,NULL);
    vkDestroyInstance(instance,NULL);
    return !ok;
}
