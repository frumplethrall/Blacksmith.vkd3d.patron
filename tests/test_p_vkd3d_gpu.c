/*
 * Blacksmith/patrons/patron_vkd3d/tests/test_p_vkd3d_gpu.c
 * Real-boundary native host GPU verification for patron_vkd3d (vkd3d.patron)
 * over "vk.v1"'s borrowed Khronos Vulkan 1.4 bridge.
 *
 * Links STRICTLY against blacksmith.bsmith (zero libpatrons.a, zero
 * libbs_ingress.a, zero blacksmith_vk_icd.bsmith), dynamically loads vkd3d.patron
 * and vk.patron in BOTH orders, verifies upgradeable "driver.d3d12" capability,
 * fail-closed missing-runtime guards, honest Vulkan 1.3/1.4 + UAB limit probing,
 * DIP handoff executing real Vulkan 1.4 GPU work on the EXACT SAME bs_core_t,
 * refcounted re-borrow, and patrons.conf authority + -vkd3d disable.
 */
#include <vulkan/vulkan.h>

#include "bs_bellows_mem_ops.h"
#include "bs_bellows_os.h"
#include "bs_core.h"
#include "bs_shopkeep_host.h"
#include "p_vkd3d_contract.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int g_fails = 0;

#define CHECK(cond, ...)                                                       \
    do {                                                                       \
        if (cond) {                                                            \
            printf("[PASS] ");                                                 \
            printf(__VA_ARGS__);                                               \
            printf("\n");                                                      \
        } else {                                                               \
            fprintf(stderr, "[FAIL] ");                                        \
            fprintf(stderr, __VA_ARGS__);                                      \
            fprintf(stderr, "\n");                                             \
            g_fails++;                                                         \
        }                                                                      \
    } while (0)

static uint32_t find_host_mem_type(const VkPhysicalDeviceMemoryProperties *mp, uint32_t bits) {
    const VkMemoryPropertyFlags want =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    for (uint32_t i = 0u; i < mp->memoryTypeCount; i++) {
        if ((bits & (1u << i)) != 0u && (mp->memoryTypes[i].propertyFlags & want) == want) return i;
    }
    return 0u;
}

static int run_vk_copy_on_env(bs_core_t *core, const p_vkd3d_vk_env_v1_t *env,
                              uint32_t pattern_base, const char *tag) {
    if (!core || !env || !env->get_instance_proc_addr || !env->vk_instance) return -1;
    PFN_vkGetInstanceProcAddr gipa = (PFN_vkGetInstanceProcAddr)(void *)env->get_instance_proc_addr;
    VkInstance inst = (VkInstance)env->vk_instance;

    PFN_vkGetDeviceProcAddr gdpa = (PFN_vkGetDeviceProcAddr)gipa(inst, "vkGetDeviceProcAddr");
    PFN_vkEnumeratePhysicalDevices enum_pd =
        (PFN_vkEnumeratePhysicalDevices)gipa(inst, "vkEnumeratePhysicalDevices");
    PFN_vkGetPhysicalDeviceMemoryProperties get_mp =
        (PFN_vkGetPhysicalDeviceMemoryProperties)gipa(inst, "vkGetPhysicalDeviceMemoryProperties");
    PFN_vkCreateDevice create_dev = (PFN_vkCreateDevice)gipa(inst, "vkCreateDevice");
    if (!gdpa || !enum_pd || !get_mp || !create_dev) return -1;

    uint32_t pd_cnt = 1u;
    VkPhysicalDevice pd = VK_NULL_HANDLE;
    if (enum_pd(inst, &pd_cnt, &pd) != VK_SUCCESS || pd_cnt == 0u || !pd) return -1;

    const char *dev_exts[] = {
        "VK_KHR_swapchain", "VK_KHR_push_descriptor",
        "VK_EXT_robustness2", "VK_KHR_buffer_device_address",
        "VK_EXT_mutable_descriptor_type",
    };
    float qprio = 1.0f;
    VkDeviceQueueCreateInfo qci = {
        .sType            = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = 0u,
        .queueCount       = 1u,
        .pQueuePriorities = &qprio,
    };
    VkDeviceCreateInfo dci = {
        .sType                   = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount    = 1u,
        .pQueueCreateInfos       = &qci,
        .enabledExtensionCount   = 5u,
        .ppEnabledExtensionNames = dev_exts,
    };
    VkDevice dev = VK_NULL_HANDLE;
    VkResult vr = create_dev(pd, &dci, NULL, &dev);
    CHECK(vr == VK_SUCCESS && dev != VK_NULL_HANDLE, "%s vkCreateDevice via vkd3d env rc=%d", tag, (int)vr);
    if (vr != VK_SUCCESS || !dev) return -1;

    PFN_vkDestroyDevice destroy_dev       = (PFN_vkDestroyDevice)gdpa(dev, "vkDestroyDevice");
    PFN_vkGetDeviceQueue get_q            = (PFN_vkGetDeviceQueue)gdpa(dev, "vkGetDeviceQueue");
    PFN_vkDeviceWaitIdle wait_idle        = (PFN_vkDeviceWaitIdle)gdpa(dev, "vkDeviceWaitIdle");
    PFN_vkCreateBuffer create_buf         = (PFN_vkCreateBuffer)gdpa(dev, "vkCreateBuffer");
    PFN_vkDestroyBuffer destroy_buf       = (PFN_vkDestroyBuffer)gdpa(dev, "vkDestroyBuffer");
    PFN_vkGetBufferMemoryRequirements req = (PFN_vkGetBufferMemoryRequirements)gdpa(dev, "vkGetBufferMemoryRequirements");
    PFN_vkAllocateMemory alloc_mem        = (PFN_vkAllocateMemory)gdpa(dev, "vkAllocateMemory");
    PFN_vkFreeMemory free_mem             = (PFN_vkFreeMemory)gdpa(dev, "vkFreeMemory");
    PFN_vkBindBufferMemory bind_buf       = (PFN_vkBindBufferMemory)gdpa(dev, "vkBindBufferMemory");
    PFN_vkMapMemory map_mem               = (PFN_vkMapMemory)gdpa(dev, "vkMapMemory");
    PFN_vkUnmapMemory unmap_mem           = (PFN_vkUnmapMemory)gdpa(dev, "vkUnmapMemory");
    PFN_vkCreateCommandPool create_pool   = (PFN_vkCreateCommandPool)gdpa(dev, "vkCreateCommandPool");
    PFN_vkDestroyCommandPool destroy_pool = (PFN_vkDestroyCommandPool)gdpa(dev, "vkDestroyCommandPool");
    PFN_vkAllocateCommandBuffers alloc_cb = (PFN_vkAllocateCommandBuffers)gdpa(dev, "vkAllocateCommandBuffers");
    PFN_vkBeginCommandBuffer begin_cb     = (PFN_vkBeginCommandBuffer)gdpa(dev, "vkBeginCommandBuffer");
    PFN_vkEndCommandBuffer end_cb         = (PFN_vkEndCommandBuffer)gdpa(dev, "vkEndCommandBuffer");
    PFN_vkCmdCopyBuffer cmd_copy          = (PFN_vkCmdCopyBuffer)gdpa(dev, "vkCmdCopyBuffer");
    PFN_vkQueueSubmit queue_submit        = (PFN_vkQueueSubmit)gdpa(dev, "vkQueueSubmit");

    VkQueue q = VK_NULL_HANDLE;
    get_q(dev, 0u, 0u, &q);

    VkPhysicalDeviceMemoryProperties mp;
    (void)bs_mem_zero(NULL, &mp, sizeof(mp));
    get_mp(pd, &mp);

    const uint32_t kWords = 64u;
    const VkDeviceSize kBytes = (VkDeviceSize)(kWords * sizeof(uint32_t));
    VkBufferCreateInfo bci = {
        .sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size        = kBytes,
        .usage       = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    VkBuffer sb = VK_NULL_HANDLE, db = VK_NULL_HANDLE;
    (void)create_buf(dev, &bci, NULL, &sb);
    (void)create_buf(dev, &bci, NULL, &db);

    VkMemoryRequirements mr;
    (void)bs_mem_zero(NULL, &mr, sizeof(mr));
    req(dev, sb, &mr);
    VkMemoryAllocateInfo mai = {
        .sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize  = mr.size ? mr.size : kBytes,
        .memoryTypeIndex = find_host_mem_type(&mp, mr.memoryTypeBits),
    };
    VkDeviceMemory sm = VK_NULL_HANDLE, dm = VK_NULL_HANDLE;
    (void)alloc_mem(dev, &mai, NULL, &sm);
    (void)alloc_mem(dev, &mai, NULL, &dm);
    (void)bind_buf(dev, sb, sm, 0u);
    (void)bind_buf(dev, db, dm, 0u);

    void *sp = NULL, *dp = NULL;
    (void)map_mem(dev, sm, 0u, kBytes, 0u, &sp);
    (void)map_mem(dev, dm, 0u, kBytes, 0u, &dp);
    if (sp && dp) {
        uint32_t *su = (uint32_t *)sp;
        uint32_t *du = (uint32_t *)dp;
        for (uint32_t i = 0u; i < kWords; i++) {
            su[i] = pattern_base + i * 17u;
            du[i] = 0xBAD0D12Eu;
        }
    }

    bs_core_stats_t st0, st1;
    (void)bs_mem_zero(NULL, &st0, sizeof(st0));
    (void)bs_mem_zero(NULL, &st1, sizeof(st1));
    bs_core_get_stats(core, &st0);

    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandPoolCreateInfo pci = {
        .sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .queueFamilyIndex = 0u,
    };
    (void)create_pool(dev, &pci, NULL, &pool);
    VkCommandBuffer cb = VK_NULL_HANDLE;
    VkCommandBufferAllocateInfo cbai = {
        .sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool        = pool,
        .level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1u,
    };
    (void)alloc_cb(dev, &cbai, &cb);
    VkCommandBufferBeginInfo bi = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    (void)begin_cb(cb, &bi);
    VkBufferCopy cpy = { 0u, 0u, kBytes };
    cmd_copy(cb, sb, db, 1u, &cpy);
    (void)end_cb(cb);

    VkSubmitInfo si = {
        .sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1u,
        .pCommandBuffers    = &cb,
    };
    vr = queue_submit(q, 1u, &si, VK_NULL_HANDLE);
    VkResult wr = wait_idle(dev);

    uint32_t bad = 0u;
    if (dp) {
        const uint32_t *du = (const uint32_t *)dp;
        for (uint32_t i = 0u; i < kWords; i++) {
            if (du[i] != pattern_base + i * 17u) bad++;
        }
    } else {
        bad = kWords;
    }

    bs_core_flush_contracts(core);
    bs_core_get_stats(core, &st1);
    const uint64_t real_faults =
        st1.contract_stale_res + st1.contract_oob_bind + st1.contract_argbuf_bad +
        st1.contract_drops + st1.contract_manifest_mismatch +
        st1.contract_unbound_slots + st1.contract_leaks;
    const uint64_t non_lag =
        (st1.contract_violations >= st1.contract_station_lag)
            ? (st1.contract_violations - st1.contract_station_lag)
            : st1.contract_violations;

    CHECK(vr == VK_SUCCESS && wr == VK_SUCCESS && bad == 0u &&
          st1.frames_committed > st0.frames_committed && real_faults == 0ull && non_lag == 0ull,
          "%s GPU copy exact (%u/%u words, commits %llu -> %llu, faults=%llu)",
          tag, kWords - bad, kWords, (unsigned long long)st0.frames_committed,
          (unsigned long long)st1.frames_committed, (unsigned long long)non_lag);

    if (sp) unmap_mem(dev, sm);
    if (dp) unmap_mem(dev, dm);
    destroy_pool(dev, pool, NULL);
    destroy_buf(dev, sb, NULL);
    destroy_buf(dev, db, NULL);
    free_mem(dev, sm, NULL);
    free_mem(dev, dm, NULL);
    destroy_dev(dev, NULL);
    return (bad == 0u) ? 0 : -1;
}

/* ---- DIP Test Backend (simulating quarantined native vkd3d-proton handoff) ---- */

typedef struct test_dip_backend {
    bs_core_t           *core;
    p_vkd3d_vk_env_v1_t  bound_env;
    uint32_t             bind_calls;
    uint32_t             unbind_calls;
    uint32_t             shutdown_calls;
    uint32_t             dummy_dev;
} test_dip_backend_t;

static int dip_bind_env(void *vctx, const p_vkd3d_vk_env_v1_t *env) {
    test_dip_backend_t *b = (test_dip_backend_t *)vctx;
    if (!b || !env || !env->vk_instance || !env->get_instance_proc_addr) return P_VKD3D_ERR_INVALID;
    b->bound_env = *env;
    b->bind_calls++;
    return P_VKD3D_OK;
}

static void dip_unbind_env(void *vctx) {
    test_dip_backend_t *b = (test_dip_backend_t *)vctx;
    if (!b) return;
    b->unbind_calls++;
    (void)bs_mem_zero(NULL, &b->bound_env, sizeof(b->bound_env));
}

static void *dip_get_proc(void *vctx, const char *sym) {
    test_dip_backend_t *b = (test_dip_backend_t *)vctx;
    if (!b || !sym) return NULL;
    if (strcmp(sym, "D3D12CreateDevice") == 0) return &b->dummy_dev;
    return NULL;
}

static int dip_create_d3d12(void *vctx, const p_vkd3d_d3d12_desc_t *desc,
                            const void *riid, void **out_dev) {
    (void)desc;
    (void)riid;
    test_dip_backend_t *b = (test_dip_backend_t *)vctx;
    if (!b || !b->bound_env.vk_instance) return P_VKD3D_ERR_STATE;
    if (run_vk_copy_on_env(b->core, &b->bound_env, 0x12345600u, "V5 dip_d3d12") != 0) {
        return P_VKD3D_ERR_FAILED;
    }
    *out_dev = &b->dummy_dev;
    return P_VKD3D_OK;
}

static void dip_shutdown(void *vctx) {
    test_dip_backend_t *b = (test_dip_backend_t *)vctx;
    if (b) b->shutdown_calls++;
}

/* ---- Higher-Priority Native "driver.d3d12" Override Patron ---- */

static int ovr_d3d12_init(const bs_forge_services_v1_t *svc, void **out_ctx) {
    uint32_t *tok = (uint32_t *)bs_mem_host_calloc(NULL, 1u, sizeof(*tok));
    if (!tok) return BS_FORGE_ERR_NOMEM;
    *tok = 0xD3D12001u;
    bs_cap_desc_v1_t cap = {
        (uint32_t)sizeof(bs_cap_desc_v1_t), BS_CAP_DOMAIN_DRIVER,
        P_VKD3D_CAP_D3D12, "native.d3d12.override", BS_CAP_VERSION(2u, 0u, 0u),
        BS_CAP_PRIO_DROPIN, 1u, 0u, tok
    };
    (void)svc->register_capability(svc->host_ctx, svc->self_service_id, &cap);
    *out_ctx = tok;
    return BS_FORGE_OK;
}

static void ovr_d3d12_shutdown(void *ctx) { bs_mem_host_free(NULL, ctx); }

static const bs_forge_services_contract_v1_t kOverrideD3D12Abi = {
    .size           = (uint32_t)sizeof(bs_forge_services_contract_v1_t),
    .abi_version    = BS_FORGE_ABI_VERSION,
    .service_id     = 0u,
    .name           = "d3d12.v1",
    .init           = ovr_d3d12_init,
    .shutdown       = ovr_d3d12_shutdown,
    .event_priority = BS_FORGE_PRIO_NORMAL,
    .display_name   = "Future Native D3D12 Patron",
};

static bs_host_t *create_headless_host(void) {
    bs_host_create_info_t hci;
    (void)bs_mem_zero(NULL, &hci, sizeof(hci));
    hci.size           = (uint32_t)sizeof(hci);
    hci.abi_version    = BS_HOST_ABI_VERSION;
    hci.width          = 64u;
    hci.height         = 64u;
    hci.window_mode    = BS_HOST_WINDOW_HEADLESS;
    hci.async_workers  = 2u;
    hci.uma_pool_bytes = 0u;
    return bs_host_create(&hci);
}

static void test_suite_a_vkd3d_before_vk(const char *vkd3d_dylib, const char *vk_dylib) {
    bs_host_t *host = create_headless_host();
    CHECK(host != NULL, "V0 bs_host_create (reverse load order: p_vkd3d before p_vk)");
    if (!host) return;

    uint32_t vkd3d_id = 0u;
    int rc = bs_host_load_plugin(host, vkd3d_dylib, &vkd3d_id);
    p_vkd3d_service_v1_t *vkd3d =
        (p_vkd3d_service_v1_t *)bs_host_lookup_service(host, P_VKD3D_SERVICE_NAME);
    bs_cap_info_v1_t c12;
    int r12 = bs_host_resolve_capability(host, BS_CAP_DOMAIN_DRIVER, P_VKD3D_CAP_D3D12, &c12);
    CHECK(rc == BS_FORGE_OK && vkd3d_id == P_VKD3D_PATRON_ID && vkd3d != NULL &&
          r12 == BS_FORGE_OK && c12.service_ptr == vkd3d && c12.priority == BS_CAP_PRIO_BUILTIN,
          "V1 loaded vkd3d.patron first & published driver.d3d12 at PRIO_BUILTIN");
    if (!vkd3d) { bs_host_destroy(host); return; }

    p_vkd3d_status_t st;
    (void)vkd3d->get_status(vkd3d->ctx, &st);
    p_vkd3d_vk_env_v1_t env;
    int arc0 = vkd3d->acquire_vk_env(vkd3d->ctx, &env);
    void *dev0 = NULL;
    int drc0 = vkd3d->create_d3d12_device(vkd3d->ctx, NULL, NULL, &dev0);
    CHECK(st.vk_bridge_ready == 0u && st.vk_session_active == 0u && st.backend_loaded == 0u &&
          arc0 == P_VKD3D_ERR_NO_VK && drc0 == P_VKD3D_ERR_NO_VK,
          "V1b without vk.v1 fails closed cleanly (NO_VK=%d)", arc0);

    uint32_t vk_id = 0u;
    int vkrc = bs_host_load_plugin(host, vk_dylib, &vk_id);
    CHECK(vkrc == BS_FORGE_OK && vk_id != 0u, "V2 loaded vk.patron second rc=%d id=%u", vkrc, vk_id);

    (void)vkd3d->get_status(vkd3d->ctx, &st);
    CHECK(st.vk_bridge_ready == 1u && st.vk_session_active == 0u &&
          st.vk_api_version >= VK_API_VERSION_1_3 &&
          (st.vk_vkd3d_ext_mask & P_VKD3D_EXT_BASELINE_CURRENT) == P_VKD3D_EXT_BASELINE_CURRENT &&
          st.vk_max_uab_descs >= 1000000u && st.sessions_opened >= 1u && st.vk_device_name[0] != '\0',
          "V2b lazy vk.v1 probe live (api=0x%x exts=0x%x uab=%u dev=%s)",
          st.vk_api_version, st.vk_vkd3d_ext_mask, st.vk_max_uab_descs, st.vk_device_name);

    (void)vkd3d->set_runtime_dir(vkd3d->ctx, "/tmp/bs_vkd3d_missing_runtime");
    void *d12 = NULL;
    int nr_12 = vkd3d->create_d3d12_device(vkd3d->ctx, NULL, NULL, &d12);
    void *gp0 = vkd3d->get_proc_addr(vkd3d->ctx, "D3D12CreateDevice");
    (void)vkd3d->get_status(vkd3d->ctx, &st);
    (void)vkd3d->set_runtime_dir(vkd3d->ctx, NULL);
    CHECK(nr_12 == P_VKD3D_ERR_NO_RUNTIME && gp0 == NULL && st.vk_session_active == 0u,
          "V3 missing vkd3d-proton native runtime fails closed (NO_RUNTIME, 0 leaked VkInstance)");

    int orc = bs_host_register_contract(host, &kOverrideD3D12Abi);
    bs_cap_info_v1_t o12;
    (void)bs_host_resolve_capability(host, BS_CAP_DOMAIN_DRIVER, P_VKD3D_CAP_D3D12, &o12);
    CHECK(orc == BS_FORGE_OK && o12.priority == BS_CAP_PRIO_DROPIN && o12.service_ptr != vkd3d,
          "V4 upgradeable driver.d3d12 overridden cleanly by PRIO_DROPIN native patron");

    test_dip_backend_t dip;
    (void)bs_mem_zero(NULL, &dip, sizeof(dip));
    dip.core = bs_host_get_core(host);
    p_vkd3d_backend_v1_t be = {
        .size                = (uint32_t)sizeof(p_vkd3d_backend_v1_t),
        .abi_version         = P_VKD3D_ABI_V1,
        .ctx                 = &dip,
        .bind_vk_env         = dip_bind_env,
        .unbind_vk_env       = dip_unbind_env,
        .get_proc_addr       = dip_get_proc,
        .create_d3d12_device = dip_create_d3d12,
        .shutdown            = dip_shutdown,
    };
    int sbrc = vkd3d->set_backend(vkd3d->ctx, &be);
    int c12r = vkd3d->create_d3d12_device(vkd3d->ctx, NULL, NULL, &d12);
    void *gp1 = vkd3d->get_proc_addr(vkd3d->ctx, "D3D12CreateDevice");
    (void)vkd3d->get_status(vkd3d->ctx, &st);
    CHECK(sbrc == P_VKD3D_OK && c12r == P_VKD3D_OK && d12 == &dip.dummy_dev &&
          gp1 == &dip.dummy_dev && dip.bind_calls == 1u && dip.bound_env.vk_surface != NULL &&
          dip.bound_env.enabled_extension_count == 1u &&
          st.backend_loaded == 1u && st.vk_session_active == 1u && st.active_devices == 1u,
          "V5b DIP backend D3D12 + single bind_vk_env ok (devs=%u)", st.active_devices);

    bs_host_destroy(host);
    CHECK(dip.unbind_calls == 1u && dip.shutdown_calls == 1u,
          "V6 reverse-order teardown (p_vk before p_vkd3d) clean (unbind=%u shut=%u)",
          dip.unbind_calls, dip.shutdown_calls);
}

static void test_suite_b_vk_before_vkd3d_and_reborrow(const char *vkd3d_dylib, const char *vk_dylib) {
    bs_host_t *host = create_headless_host();
    CHECK(host != NULL, "V7 bs_host_create (alphabetical load order: p_vk before p_vkd3d)");
    if (!host) return;

    uint32_t vk_id = 0u, vkd3d_id = 0u;
    int r1 = bs_host_load_plugin(host, vk_dylib, &vk_id);
    int r2 = bs_host_load_plugin(host, vkd3d_dylib, &vkd3d_id);
    p_vkd3d_service_v1_t *vkd3d =
        (p_vkd3d_service_v1_t *)bs_host_lookup_service(host, P_VKD3D_SERVICE_NAME);
    CHECK(r1 == BS_FORGE_OK && r2 == BS_FORGE_OK && vkd3d != NULL,
          "V7b loaded p_vk then p_vkd3d ok");
    if (!vkd3d) { bs_host_destroy(host); return; }

    p_vkd3d_vk_env_v1_t e1, e2, e3;
    int a1 = vkd3d->acquire_vk_env(vkd3d->ctx, &e1);
    int a2 = vkd3d->acquire_vk_env(vkd3d->ctx, &e2);
    p_vkd3d_status_t st;
    (void)vkd3d->get_status(vkd3d->ctx, &st);
    CHECK(a1 == P_VKD3D_OK && a2 == P_VKD3D_OK && e1.vk_instance != NULL &&
          e1.vk_instance == e2.vk_instance && st.vk_session_active == 1u,
          "V7c refcounted acquire_vk_env shares single borrowed VkInstance");

    int rel1 = vkd3d->release_vk_env(vkd3d->ctx);
    (void)vkd3d->get_status(vkd3d->ctx, &st);
    uint32_t active_mid = st.vk_session_active;
    int rel2 = vkd3d->release_vk_env(vkd3d->ctx);
    (void)vkd3d->get_status(vkd3d->ctx, &st);
    CHECK(rel1 == P_VKD3D_OK && active_mid == 1u && rel2 == P_VKD3D_OK && st.vk_session_active == 0u,
          "V7d refcount 2 -> 1 -> 0 cleanly closes borrowed VkInstance");

    int a3 = vkd3d->acquire_vk_env(vkd3d->ctx, &e3);
    CHECK(a3 == P_VKD3D_OK && e3.vk_instance != NULL &&
          (e3.vkd3d_ext_mask & P_VKD3D_EXT_BASELINE_CURRENT) == P_VKD3D_EXT_BASELINE_CURRENT,
          "V7e re-acquired fresh borrowed VkInstance after release");
    if (a3 == P_VKD3D_OK) {
        (void)run_vk_copy_on_env(bs_host_get_core(host), &e3, 0x55667700u, "V7f reborrow_gpu");
    }

    /* Leave e3 acquired so bs_host_destroy exercises p_vkd3d shutdown BEFORE p_vk shutdown. */
    bs_host_destroy(host);
}

static void test_suite_c_patrons_conf_authority(const char *vkd3d_dylib, const char *vk_dylib,
                                                const char *patrons_dir) {
    const char *conf1 = "/tmp/bs_test_vkd3d_auth_1.conf";
    const char *text1 = "vk\nd3d12\nvkd3d\n";
    (void)bs_os_write_file_atomic(conf1, text1, strlen(text1));

    bs_host_create_info_t hci;
    (void)bs_mem_zero(NULL, &hci, sizeof(hci));
    hci.size              = (uint32_t)sizeof(hci);
    hci.abi_version       = BS_HOST_ABI_VERSION;
    hci.width             = 64u;
    hci.height            = 64u;
    hci.window_mode       = BS_HOST_WINDOW_HEADLESS;
    hci.async_workers     = 2u;
    hci.patrons_conf_path = conf1;
    bs_host_t *host = bs_host_create(&hci);
    CHECK(host != NULL, "V8 bs_host_create with patrons.conf (vk > d3d12 > vkd3d)");
    if (host) {
        (void)bs_host_load_plugin(host, vk_dylib, NULL);
        (void)bs_host_load_plugin(host, vkd3d_dylib, NULL);
        (void)bs_host_register_contract(host, &kOverrideD3D12Abi);

        p_vkd3d_service_v1_t *vkd3d =
            (p_vkd3d_service_v1_t *)bs_host_lookup_service(host, P_VKD3D_SERVICE_NAME);
        bs_cap_info_v1_t r12, r12_flip;
        (void)bs_host_resolve_capability(host, BS_CAP_DOMAIN_DRIVER, P_VKD3D_CAP_D3D12, &r12);
        CHECK(vkd3d != NULL && r12.service_ptr != vkd3d && *(uint32_t *)r12.service_ptr == 0xD3D12001u,
              "V8b patrons.conf routes D3D12 -> d3d12 over vkd3d");

        const char *flip[3] = { "vk", "vkd3d", "d3d12" };
        int frc = bs_host_set_patron_authority(host, flip, 3u);
        (void)bs_host_resolve_capability(host, BS_CAP_DOMAIN_DRIVER, P_VKD3D_CAP_D3D12, &r12_flip);
        CHECK(frc == BS_FORGE_OK && r12_flip.service_ptr == vkd3d,
              "V8c live reorder (vk > vkd3d > d3d12) flips D3D12 -> vkd3d");
        bs_host_destroy(host);
    }
    (void)bs_os_unlink(conf1);

    if (patrons_dir && patrons_dir[0]) {
        const char *conf2 = "/tmp/bs_test_vkd3d_auth_2.conf";
        const char *text2 = "vk\n-vkd3d\n-dxvk\n-spotify\n-overlay\n-display\n-gdi\n-xess\n-fsr\n-dlss\n";
        (void)bs_os_write_file_atomic(conf2, text2, strlen(text2));
        hci.patrons_conf_path = conf2;
        hci.patrons_dir       = patrons_dir;
        bs_host_t *h2 = bs_host_create(&hci);
        CHECK(h2 != NULL &&
              bs_host_is_patron_disabled(h2, "vkd3d.patron") == 1 &&
              bs_host_is_patron_disabled(h2, "p_vkd3d.dylib") == 1 &&
              bs_host_lookup_service(h2, "vk.v1") != NULL &&
              bs_host_lookup_service(h2, P_VKD3D_SERVICE_NAME) == NULL,
              "V8d patrons.conf -vkd3d skips loading vkd3d.patron from Patrons/ dir (vk.v1 loaded)");
        if (h2) bs_host_destroy(h2);
        (void)bs_os_unlink(conf2);
    }
}

static void test_suite_d_native_loader_smoke(const char *vkd3d_dylib, const char *vk_dylib,
                                             const char *native_dir_or_null) {
    bs_host_create_info_t hci;
    (void)bs_mem_zero(NULL, &hci, sizeof(hci));
    hci.size          = (uint32_t)sizeof(hci);
    hci.abi_version   = BS_HOST_ABI_VERSION;
    hci.width         = 64u;
    hci.height        = 64u;
    hci.window_mode   = BS_HOST_WINDOW_HEADLESS;
    hci.async_workers = 2u;
    bs_host_t *host = bs_host_create(&hci);
    CHECK(host != NULL, "V9 bs_host_create for bundled libvkd3d_native zero-config smoke");
    if (!host) return;

    int rc_vk = bs_host_load_plugin(host, vk_dylib, NULL);
    int rc_v3 = bs_host_load_plugin(host, vkd3d_dylib, NULL);
    p_vkd3d_service_v1_t *vkd3d =
        (p_vkd3d_service_v1_t *)bs_host_lookup_service(host, P_VKD3D_SERVICE_NAME);
    CHECK(rc_vk == BS_FORGE_OK && rc_v3 == BS_FORGE_OK && vkd3d != NULL,
          "V9b loaded vk.patron + vkd3d.patron for bundled native runtime");
    if (vkd3d) {
        int drc = (native_dir_or_null && native_dir_or_null[0])
                      ? vkd3d->set_runtime_dir(vkd3d->ctx, native_dir_or_null)
                      : P_VKD3D_OK;
        void *p_create = vkd3d->get_proc_addr(vkd3d->ctx, "D3D12CreateDevice");
        void *p_ser    = vkd3d->get_proc_addr(vkd3d->ctx, "D3D12SerializeRootSignature");
        void *p_vkd3d  = vkd3d->get_proc_addr(vkd3d->ctx, "vkd3d_create_device");
        p_vkd3d_status_t st;
        (void)vkd3d->get_status(vkd3d->ctx, &st);
        CHECK(drc == P_VKD3D_OK && p_create != NULL && p_ser != NULL && p_vkd3d != NULL &&
              st.backend_loaded == 1u && st.vk_session_active == 1u,
              "V9c auto-discovered bundled libvkd3d_native.dylib via Bellows DIP (loaded=%u active=%u)",
              st.backend_loaded, st.vk_session_active);
    }
    bs_host_destroy(host);
}

int main(int argc, char **argv) {
    if (argc < 3 || !argv[1] || !argv[2]) {
        fprintf(stderr, "Usage: %s <path/to/vkd3d.patron> <path/to/vk.patron> [patrons_dir] [native_dir]\n", argv[0]);
        return 2;
    }
    test_suite_a_vkd3d_before_vk(argv[1], argv[2]);
    test_suite_b_vk_before_vkd3d_and_reborrow(argv[1], argv[2]);
    test_suite_c_patrons_conf_authority(argv[1], argv[2], (argc >= 4) ? argv[3] : NULL);
    test_suite_d_native_loader_smoke(argv[1], argv[2], (argc >= 5) ? argv[4] : NULL);
    printf("P_VKD3D_GPU: fails=%d\n", g_fails);
    return (g_fails == 0) ? 0 : 1;
}
