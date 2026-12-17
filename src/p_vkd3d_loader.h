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

typedef struct p_vkd3d_loader p_vkd3d_loader_t;

p_vkd3d_loader_t *p_vkd3d_loader_create(struct bs_nibbler *nibbler);
void              p_vkd3d_loader_destroy(p_vkd3d_loader_t *l);

int   p_vkd3d_loader_set_backend(p_vkd3d_loader_t *l, const p_vkd3d_backend_v1_t *backend_or_null);
int   p_vkd3d_loader_set_runtime_dir(p_vkd3d_loader_t *l, const char *dir_path_or_null);
int   p_vkd3d_loader_ensure_ready(p_vkd3d_loader_t *l, const p_vkd3d_vk_env_v1_t *env);
void  p_vkd3d_loader_unbind(p_vkd3d_loader_t *l);

void *p_vkd3d_loader_get_proc_addr(p_vkd3d_loader_t *l, const char *sym_name);
int   p_vkd3d_loader_create_d3d12_device(p_vkd3d_loader_t *l, const p_vkd3d_d3d12_desc_t *desc,
                                         const void *riid, void **out_device);
void  p_vkd3d_loader_fill_status(p_vkd3d_loader_t *l, p_vkd3d_status_t *out);

#endif /* P_VKD3D_LOADER_H */
