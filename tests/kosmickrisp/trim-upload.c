/* SPDX-License-Identifier: MIT */
/* clang -O2 -Wall -Werror -I<mesa>/include tests/kosmickrisp/trim-upload.c -o trim-upload
 * Run with an absolute KosmicKrisp dylib path, in an isolated cache directory.
 * No window. Timings include queue completion, not display or frame pacing. */
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define CHECK(call) do { VkResult r = (call); if (r != VK_SUCCESS) { \
   fprintf(stderr, "%s: %d\n", #call, r); exit(1); } } while (0)
#define LOAD(get, handle, name) PFN_##name name = (PFN_##name)get(handle, #name); \
   if (!name) { fprintf(stderr, "missing %s\n", #name); exit(1); }
#define INSTANCE(name) LOAD(gipa, instance, name)
#define DEVICE(name) LOAD(vkGetDeviceProcAddr, dev, name)

enum { words = 16384, chunks = 24, frames = 120 };
static uint32_t data[words];
static int compare(const void *a, const void *b)
{
   uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
   return (x > y) - (x < y);
}

int main(int argc, char **argv)
{
   if (argc != 2) return 2;
   void *lib = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
   if (!lib) { fprintf(stderr, "%s\n", dlerror()); return 1; }
   VkResult (*negotiate)(uint32_t *) = (void *)dlsym(lib, "vk_icdNegotiateLoaderICDInterfaceVersion");
   PFN_vkGetInstanceProcAddr gipa = (void *)dlsym(lib, "vk_icdGetInstanceProcAddr");
   if (!negotiate || !gipa) return 1;
   uint32_t version = 5;
   CHECK(negotiate(&version));
   LOAD(gipa, VK_NULL_HANDLE, vkCreateInstance)
   VkApplicationInfo app = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 };
   VkInstanceCreateInfo ici = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app };
   VkInstance instance;
   CHECK(vkCreateInstance(&ici, NULL, &instance));
   INSTANCE(vkEnumeratePhysicalDevices) INSTANCE(vkGetPhysicalDeviceMemoryProperties)
   INSTANCE(vkCreateDevice) INSTANCE(vkGetDeviceProcAddr) INSTANCE(vkDestroyInstance)
   uint32_t count = 1;
   VkPhysicalDevice gpu;
   CHECK(vkEnumeratePhysicalDevices(instance, &count, &gpu));
   if (!count) return 1;
   float priority = 1.0f;
   VkDeviceQueueCreateInfo q = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
      .queueCount = 1, .pQueuePriorities = &priority };
   VkDeviceCreateInfo d = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
      .queueCreateInfoCount = 1, .pQueueCreateInfos = &q };
   VkDevice dev;
   CHECK(vkCreateDevice(gpu, &d, NULL, &dev));
   DEVICE(vkGetDeviceQueue) DEVICE(vkCreateBuffer) DEVICE(vkGetBufferMemoryRequirements)
   DEVICE(vkAllocateMemory) DEVICE(vkBindBufferMemory) DEVICE(vkMapMemory)
   DEVICE(vkCreateCommandPool) DEVICE(vkAllocateCommandBuffers) DEVICE(vkBeginCommandBuffer)
   DEVICE(vkCmdUpdateBuffer) DEVICE(vkCmdPipelineBarrier) DEVICE(vkEndCommandBuffer)
   DEVICE(vkQueueSubmit) DEVICE(vkQueueWaitIdle) DEVICE(vkResetCommandPool) DEVICE(vkTrimCommandPool)
   DEVICE(vkDestroyCommandPool) DEVICE(vkUnmapMemory) DEVICE(vkDestroyBuffer) DEVICE(vkFreeMemory)
   DEVICE(vkDestroyDevice)
   VkQueue queue;
   vkGetDeviceQueue(dev, 0, 0, &queue);
   VkBufferCreateInfo b = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
      .size = sizeof(data) * chunks, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT };
   VkBuffer buffer;
   CHECK(vkCreateBuffer(dev, &b, NULL, &buffer));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(dev, buffer, &req);
   VkPhysicalDeviceMemoryProperties props;
   vkGetPhysicalDeviceMemoryProperties(gpu, &props);
   uint32_t type = 0, flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
   for (; type < props.memoryTypeCount; type++)
      if ((req.memoryTypeBits & (1u << type)) && (props.memoryTypes[type].propertyFlags & flags) == flags) break;
   if (type == props.memoryTypeCount) return 1;
   VkMemoryAllocateInfo mai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
      .allocationSize = req.size, .memoryTypeIndex = type };
   VkDeviceMemory mem;
   CHECK(vkAllocateMemory(dev, &mai, NULL, &mem));
   CHECK(vkBindBufferMemory(dev, buffer, mem, 0));
   void *mapping;
   CHECK(vkMapMemory(dev, mem, 0, VK_WHOLE_SIZE, 0, &mapping));
   VkCommandPoolCreateInfo pci = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
   VkCommandPool pool;
   CHECK(vkCreateCommandPool(dev, &pci, NULL, &pool));
   VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = pool, .commandBufferCount = 1 };
   VkCommandBuffer cmd;
   CHECK(vkAllocateCommandBuffers(dev, &cai, &cmd));
   VkCommandBufferBeginInfo begin = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
   VkMemoryBarrier barrier = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
      .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
   VkSubmitInfo submit = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
      .commandBufferCount = 1, .pCommandBuffers = &cmd };
   uint64_t cpu[frames], total[frames];
   for (unsigned n = 0; n < frames + 8; n++) {
      uint64_t start = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
      CHECK(vkBeginCommandBuffer(cmd, &begin));
      for (unsigned i = 0; i < chunks; i++) {
         for (unsigned j = 0; j < words; j++) data[j] = (n + 1) * 1000000u + i * words + j;
         vkCmdUpdateBuffer(cmd, buffer, sizeof(data) * i, sizeof(data), data);
      }
      vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                           0, 1, &barrier, 0, NULL, 0, NULL);
      CHECK(vkEndCommandBuffer(cmd));
      uint64_t recorded = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
      CHECK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
      CHECK(vkQueueWaitIdle(queue));
      uint64_t done = clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
      for (unsigned j = 0; j < chunks * words; j++) {
         if (((uint32_t *)mapping)[j] != (n + 1) * 1000000u + j) {
            fprintf(stderr, "bad upload %u word %u\n", n, j);
            return 1;
         }
      }
      CHECK(vkResetCommandPool(dev, pool, 0));
      if (n < 6) vkTrimCommandPool(dev, pool, 0);
      if (n >= 8) { cpu[n-8] = recorded - start; total[n-8] = done - start; }
   }
   qsort(cpu, frames, sizeof(*cpu), compare);
   qsort(total, frames, sizeof(*total), compare);
   printf("trim-upload: ok, %d samples, record p50/p99 %.3f/%.3f ms, through idle p50/p99 %.3f/%.3f ms\n",
          frames, cpu[59] / 1e6, cpu[118] / 1e6, total[59] / 1e6, total[118] / 1e6);
   vkDestroyCommandPool(dev, pool, NULL);
   vkUnmapMemory(dev, mem);
   vkDestroyBuffer(dev, buffer, NULL);
   vkFreeMemory(dev, mem, NULL);
   vkDestroyDevice(dev, NULL);
   vkDestroyInstance(instance, NULL);
   return 0;
}
