#include "zr_vk_memory.h"

#include "zohar/zlog.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>

/* gpu_allocator::vulkan::Allocator::new of the pinned library, whose name holds a hash of its build. Another build has
 * another name: the link then fails here, and this file has to be looked at again (or is no longer needed). */
#define ALLOCATOR_NEW "_ZN13gpu_allocator6vulkan9Allocator3new17h8b49601ee9f0c3b0E"

namespace {

std::atomic<int> g_blocks{zr_vk_memory::BLOCKS_LARGE};

} // namespace

void zr_vk_memory::use(Blocks blocks) {
    int wanted = blocks;
    if (const char *env = std::getenv("ZOHAR_MEMORY_BLOCKS"); env && env[0] >= '0' && env[0] <= '2')
        wanted = env[0] - '0';
    g_blocks.store(wanted);
}

/* desc: the call's only argument, which begins with the four sizes (seen in the pinned build): the first and the
 * largest block of the graphics chip's memory, then the same of the memory the processor reaches. */
extern "C" __attribute__((visibility("hidden"), used)) void zohar_allocator_blocks(uint64_t *desc) {
    constexpr uint64_t kMiB = 1ull << 20;
    static const uint64_t kKnown[4] = {128 * kMiB, 256 * kMiB, 64 * kMiB, 128 * kMiB};
    static const uint64_t kGrowing[4] = {8 * kMiB, 64 * kMiB, 4 * kMiB, 32 * kMiB};
    static const uint64_t kSmall[4] = {8 * kMiB, 8 * kMiB, 4 * kMiB, 4 * kMiB};
    const int blocks = g_blocks.load();
    if (blocks == zr_vk_memory::BLOCKS_LARGE || !desc)
        return;
    const int channel = zlog_channel("gpu");
    if (std::memcmp(desc, kKnown, sizeof(kKnown)) != 0) {
        zlog_write(channel, ZLOG_WARN, "memory: the graphics library's block sizes are not the known ones, they stay");
        return;
    }
    std::memcpy(desc, blocks == zr_vk_memory::BLOCKS_SMALL ? kSmall : kGrowing, sizeof(kKnown));
    zlog_write(channel, ZLOG_INFO, "memory: blocks of 8 and 4 MiB%s",
               blocks == zr_vk_memory::BLOCKS_SMALL ? "" : ", growing to 64 and 32");
}

/* The call uses the convention of the library's language. All it needs is kept: x0 has the argument, x8 the place of
 * the result. */
#if !defined(__aarch64__)
#error "written for arm64 alone, the only processor the Android version is built for"
#endif
__asm__(".text\n"
        ".p2align 2\n"
        ".globl __wrap_" ALLOCATOR_NEW "\n"
        ".hidden __wrap_" ALLOCATOR_NEW "\n"
        ".type __wrap_" ALLOCATOR_NEW ", %function\n"
        "__wrap_" ALLOCATOR_NEW ":\n"
        ".cfi_startproc\n"
        "    stp x29, x30, [sp, #-32]!\n"
        ".cfi_def_cfa_offset 32\n"
        ".cfi_offset w29, -32\n"
        ".cfi_offset w30, -24\n"
        "    mov x29, sp\n"
        "    stp x0, x8, [sp, #16]\n"
        "    bl zohar_allocator_blocks\n"
        "    ldp x0, x8, [sp, #16]\n"
        "    ldp x29, x30, [sp], #32\n"
        ".cfi_def_cfa_offset 0\n"
        ".cfi_restore w29\n"
        ".cfi_restore w30\n"
        "    b __real_" ALLOCATOR_NEW "\n"
        ".cfi_endproc\n"
        ".size __wrap_" ALLOCATOR_NEW ", . - __wrap_" ALLOCATOR_NEW "\n");
