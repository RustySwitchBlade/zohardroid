/* The Vulkan library with the player's driver in it (zohar/zr_driver.h), for zr_vk_cache.cpp, through which the
 * graphics library finds Vulkan. */
#ifndef ZOHAR_ZR_VK_DRIVER_H
#define ZOHAR_ZR_VK_DRIVER_H

namespace zr_vk_driver {

/* The library's handle, opened at the first call after zr_driver_use. Null for the system's own library: none was
 * chosen, or it could not be opened. */
void *library();

} // namespace zr_vk_driver

#endif
