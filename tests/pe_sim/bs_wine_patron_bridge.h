/*
 * vkd3d.patron/tests/pe_sim/bs_wine_patron_bridge.h
 * Host-side test shim allowing bs-patron-winegen's generated vkd3d_wine_pe.c
 * to compile natively on macOS and drive vkd3d.patron's live bs_guest_rpc_service_v1_t
 * directly (including its 64 KiB auto-batching & auto-flushing ring buffer)
 * with zero duplicated wire structs in tests.
 */
#ifndef BS_WINE_PATRON_BRIDGE_H
#define BS_WINE_PATRON_BRIDGE_H

#include "bs_abi_guest_rpc.h"

#include <stddef.h>
#include <stdint.h>

#ifndef __declspec
#define __declspec(x)
#endif
#define WINAPI
#define TRUE               1
#define DLL_PROCESS_ATTACH 1u
#define DLL_PROCESS_DETACH 0u

typedef int      BOOL;
typedef void    *HINSTANCE;
typedef uint32_t DWORD;
typedef void    *LPVOID;

#define BS_WPB_OK          0
#define BS_WPB_ERR_INVALID (-40)
#define BS_WPB_ERR_FAILED  (-43)
#define BS_WPB_BATCH_CAP   65536u
#define BS_WPB_BATCH_ALIGN 8u

typedef struct bs_wine_patron_client {
    uint32_t bound;
    uint32_t batch_used;
    uint8_t  batch_buf[BS_WPB_BATCH_CAP];
} bs_wine_patron_client_t;

void DisableThreadLibraryCalls(HINSTANCE hinst);
void bs_wine_patron_init(bs_wine_patron_client_t *c);
void bs_wine_patron_shutdown(bs_wine_patron_client_t *c, int process_terminating);
int  bs_wine_patron_bind(bs_wine_patron_client_t *c, const char *cap_name);
int  bs_wine_patron_batch_push(bs_wine_patron_client_t *c, uint32_t sub_op,
                               const void *payload, uint32_t payload_bytes);
int  bs_wine_patron_batch_flush(bs_wine_patron_client_t *c);
int  bs_wine_patron_call(bs_wine_patron_client_t *c, uint32_t sub_op,
                         const void *in_buf, uint32_t in_len,
                         void *out_buf, uint32_t out_cap,
                         uint32_t *out_len, uint32_t ptr_mask);
void bs_wine_patron_copy(void *dst, const void *src, size_t n);
void bs_wine_patron_zero(void *dst, size_t n);

void bs_pe_sim_attach(const bs_guest_rpc_service_v1_t *rpc);
void bs_pe_sim_get_stats(uint32_t *out_pushes, uint32_t *out_flushes, uint32_t *out_syncs);

#endif /* BS_WINE_PATRON_BRIDGE_H */
