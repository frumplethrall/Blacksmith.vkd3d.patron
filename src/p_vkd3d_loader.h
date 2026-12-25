/*
 * Blacksmith/patrons/patron_vkd3d/src/p_vkd3d_loader.h
 * Private opaque quarantined external vkd3d-proton loader & DIP backend adapter.
 *
 * Uses Bellows bs_os_dl_* strictly (zero raw dlopen, zero C++ in patron_vkd3d).
 * Fails closed with P_VKD3D_ERR_NO_RUNTIME when no backend is injected or staged.
 */
#ifndef P_VKD3D_LOADER_H
#define P_VKD3D_LOADER_H

#include "p_vkd3d_contract.h"

#include <stdint.h>

struct bs_nibbler;
struct bs_temper_profile;
struct bs_forge_config_service_v1;

typedef struct p_vkd3d_loader p_vkd3d_loader_t;

p_vkd3d_loader_t *p_vkd3d_loader_create(struct bs_nibbler *nibbler);
void              p_vkd3d_loader_destroy(p_vkd3d_loader_t *l);

int   p_vkd3d_loader_set_backend(p_vkd3d_loader_t *l, const p_vkd3d_backend_v1_t *backend_or_null);
int   p_vkd3d_loader_set_runtime_dir(p_vkd3d_loader_t *l, const char *dir_path_or_null);
int   p_vkd3d_loader_has_runtime(p_vkd3d_loader_t *l);
int   p_vkd3d_loader_ensure_ready(p_vkd3d_loader_t *l, const p_vkd3d_vk_env_v1_t *env);
void  p_vkd3d_loader_unbind(p_vkd3d_loader_t *l);

void *p_vkd3d_loader_get_proc_addr(p_vkd3d_loader_t *l, const char *sym_name);
int   p_vkd3d_loader_create_d3d12_device(p_vkd3d_loader_t *l, const p_vkd3d_d3d12_desc_t *desc,
                                         const void *riid, void **out_device);
int   p_vkd3d_loader_create_swapchain(p_vkd3d_loader_t *l, const p_vkd3d_swapchain_desc_t *desc,
                                      p_vkd3d_swapchain_t **out_sc);
void  p_vkd3d_loader_destroy_swapchain(p_vkd3d_loader_t *l, p_vkd3d_swapchain_t *sc);
int   p_vkd3d_loader_swapchain_get_backbuffer(p_vkd3d_loader_t *l, p_vkd3d_swapchain_t *sc,
                                              uint32_t index, const void *riid,
                                              void **out_resource);
uint32_t p_vkd3d_loader_swapchain_get_current_index(p_vkd3d_loader_t *l,
                                                    const p_vkd3d_swapchain_t *sc);
int   p_vkd3d_loader_swapchain_present(p_vkd3d_loader_t *l, p_vkd3d_swapchain_t *sc,
                                       uint32_t sync_interval, uint32_t flags);
int   p_vkd3d_loader_swapchain_resize(p_vkd3d_loader_t *l, p_vkd3d_swapchain_t *sc,
                                      uint32_t width, uint32_t height,
                                      uint32_t buffer_count, uint32_t dxgi_format);
void  p_vkd3d_loader_set_temper(p_vkd3d_loader_t *l, const struct bs_temper_profile *profile);
void  p_vkd3d_loader_set_config(p_vkd3d_loader_t *l, const struct bs_forge_config_service_v1 *cfg);
int   p_vkd3d_loader_get_wine_ops(p_vkd3d_loader_t *l, void *out_ops, uint32_t ops_size,
                                  void **out_user_ctx);
void  p_vkd3d_loader_fill_status(p_vkd3d_loader_t *l, p_vkd3d_status_t *out);

#endif /* P_VKD3D_LOADER_H */
