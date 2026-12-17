/*
 * Blacksmith/patrons/patron_vkd3d/src/p_vkd3d_session.h
 * Private opaque borrowed Khronos Vulkan 1.4 session manager for patron_vkd3d.
 *
 * Manages a refcounted borrowed VkInstance + optional host VkSurfaceKHR over
 * "vk.v1"'s p_vk_khronos_bridge_v1_t, probes live vkd3d-proton Vulkan 1.3/1.4
 * extensions & descriptor limits, and guards reverse-order peer teardown.
 */
#ifndef P_VKD3D_SESSION_H
#define P_VKD3D_SESSION_H

#include "bs_abi_patron_services.h"
#include "p_vkd3d_contract.h"

#include <stdint.h>

struct bs_nibbler;

typedef struct p_vkd3d_session p_vkd3d_session_t;

p_vkd3d_session_t *p_vkd3d_session_create(struct bs_nibbler *nibbler);
void               p_vkd3d_session_destroy(p_vkd3d_session_t *s,
                                           const p_vk_service_v1_t *live_vk_or_null);

int  p_vkd3d_session_acquire(p_vkd3d_session_t *s, const p_vk_service_v1_t *vk_svc,
                             p_vkd3d_vk_env_v1_t *out_env);
int  p_vkd3d_session_release(p_vkd3d_session_t *s, const p_vk_service_v1_t *live_vk_or_null);
void p_vkd3d_session_force_close(p_vkd3d_session_t *s, const p_vk_service_v1_t *live_vk_or_null);
void p_vkd3d_session_fill_status(p_vkd3d_session_t *s, const p_vk_service_v1_t *live_vk_or_null,
                                 p_vkd3d_status_t *out);

#endif /* P_VKD3D_SESSION_H */
