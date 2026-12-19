/*
 * vkd3d.patron/tests/pe_sim/bs_wine_patron_sim.c
 * Host-side test transport matching Blacksmith SDK's bs_wine_patron_bridge.c
 * semantics (64 KiB 8-byte-aligned batch ring auto-flushed on sync/flush calls)
 * wired straight into vkd3d.patron's live bs_guest_rpc_service_v1_t.
 */
#include "bs_wine_patron_bridge.h"

#include "bs_bellows_mem_ops.h"

static const bs_guest_rpc_service_v1_t *g_sim_rpc = NULL;
static uint32_t g_sim_pushes  = 0u;
static uint32_t g_sim_flushes = 0u;
static uint32_t g_sim_syncs   = 0u;

void bs_pe_sim_attach(const bs_guest_rpc_service_v1_t *rpc) {
    g_sim_rpc     = rpc;
    g_sim_pushes  = 0u;
    g_sim_flushes = 0u;
    g_sim_syncs   = 0u;
}

void bs_pe_sim_get_stats(uint32_t *out_pushes, uint32_t *out_flushes, uint32_t *out_syncs) {
    if (out_pushes)  *out_pushes  = g_sim_pushes;
    if (out_flushes) *out_flushes = g_sim_flushes;
    if (out_syncs)   *out_syncs   = g_sim_syncs;
}

void DisableThreadLibraryCalls(HINSTANCE hinst) {
    (void)hinst;
}

void bs_wine_patron_copy(void *dst, const void *src, size_t n) {
    if (dst && src && n > 0u) (void)bs_mem_copy(NULL, dst, n, src, n);
}

void bs_wine_patron_zero(void *dst, size_t n) {
    if (dst && n > 0u) (void)bs_mem_zero(NULL, dst, n);
}

void bs_wine_patron_init(bs_wine_patron_client_t *c) {
    if (c) bs_wine_patron_zero(c, sizeof(*c));
}

int bs_wine_patron_batch_flush(bs_wine_patron_client_t *c) {
    if (!c) return BS_WPB_ERR_INVALID;
    if (c->batch_used == 0u) return BS_WPB_OK;
    if (!g_sim_rpc || !g_sim_rpc->exec_batch) {
        c->batch_used = 0u;
        return BS_WPB_ERR_FAILED;
    }
    uint32_t used = c->batch_used;
    c->batch_used = 0u;
    g_sim_flushes++;
    return g_sim_rpc->exec_batch(g_sim_rpc->ctx, c->batch_buf, used);
}

void bs_wine_patron_shutdown(bs_wine_patron_client_t *c, int process_terminating) {
    (void)process_terminating;
    if (!c) return;
    if (c->batch_used > 0u) (void)bs_wine_patron_batch_flush(c);
    c->bound = 0u;
}

int bs_wine_patron_bind(bs_wine_patron_client_t *c, const char *cap_name) {
    (void)cap_name;
    if (!c || !g_sim_rpc || !g_sim_rpc->call) return BS_WPB_ERR_FAILED;
    c->bound = 1u;
    return BS_WPB_OK;
}

int bs_wine_patron_batch_push(bs_wine_patron_client_t *c, uint32_t sub_op,
                              const void *payload, uint32_t payload_bytes) {
    if (!c || sub_op == 0u || (payload_bytes > 0u && !payload)) return BS_WPB_ERR_INVALID;
    uint32_t aligned = (payload_bytes + (BS_WPB_BATCH_ALIGN - 1u)) & ~(BS_WPB_BATCH_ALIGN - 1u);
    uint32_t need    = (uint32_t)sizeof(bs_guest_rpc_batch_hdr_t) + aligned;
    if (need > BS_WPB_BATCH_CAP) return BS_WPB_ERR_INVALID;
    if (c->batch_used + need > BS_WPB_BATCH_CAP) {
        int frc = bs_wine_patron_batch_flush(c);
        if (frc != BS_WPB_OK) return frc;
    }
    bs_guest_rpc_batch_hdr_t hdr = { sub_op, payload_bytes };
    bs_wine_patron_copy(c->batch_buf + c->batch_used, &hdr, sizeof(hdr));
    c->batch_used += (uint32_t)sizeof(hdr);
    if (payload_bytes > 0u) bs_wine_patron_copy(c->batch_buf + c->batch_used, payload, payload_bytes);
    if (aligned > payload_bytes) {
        bs_wine_patron_zero(c->batch_buf + c->batch_used + payload_bytes, aligned - payload_bytes);
    }
    c->batch_used += aligned;
    g_sim_pushes++;
    return BS_WPB_OK;
}

int bs_wine_patron_call(bs_wine_patron_client_t *c, uint32_t sub_op,
                        const void *in_buf, uint32_t in_len,
                        void *out_buf, uint32_t out_cap,
                        uint32_t *out_len, uint32_t ptr_mask) {
    (void)ptr_mask;
    if (out_len) *out_len = 0u;
    if (!c || !g_sim_rpc || !g_sim_rpc->call || sub_op == 0u) return BS_WPB_ERR_INVALID;
    if (c->batch_used > 0u) {
        int frc = bs_wine_patron_batch_flush(c);
        if (frc != BS_WPB_OK) return frc;
    }
    g_sim_syncs++;
    return g_sim_rpc->call(g_sim_rpc->ctx, sub_op, in_buf, in_len, out_buf, out_cap, out_len);
}
