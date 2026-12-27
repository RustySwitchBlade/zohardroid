/* The size of the blocks in which the graphics library takes memory from the driver, on Android.
 *
 * The library (wgpu-native 29.0.1.1) begins with a block of 128 MiB for what the graphics chip alone uses and one of
 * 64 MiB for what the processor reaches, whatever the program needs. A phone's driver backs all of a block with real
 * memory at once. The launcher held 215 MiB that way for a menu, and on a phone with 2 GB Android closed it for want of
 * memory. The versions after this one take a hint for small blocks (ZOHAR_WGPU_HAS_MEMORY_HINTS), this one has none.
 *
 * The sizes go through one call inside the library, from its Vulkan part to its allocator. The link
 * (base/CMakeLists.txt, --wrap) hands that call to this file, which puts other sizes there. It changes them only when it
 * finds the very numbers it expects. */
#ifndef ZR_VK_MEMORY_H
#define ZR_VK_MEMORY_H

namespace zr_vk_memory {

enum Blocks {
    BLOCKS_LARGE = 0, /* the library's own: from 128 and 64 MiB on */
    BLOCKS_GROWING,   /* 8 to 64 and 4 to 32 MiB, each twice the last: what the hint of later versions stands for */
    BLOCKS_SMALL      /* 8 and 4 MiB, however many: a menu, which takes its memory once. What is larger gets a block of
                       * its size */
};

/* The blocks of the next device, before it is made. ZOHAR_MEMORY_BLOCKS=0, 1 or 2 overrides it. */
void use(Blocks blocks);

} // namespace zr_vk_memory

#endif
