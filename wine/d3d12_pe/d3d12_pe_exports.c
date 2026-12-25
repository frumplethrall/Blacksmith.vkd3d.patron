/*
 * vkd3d.patron/wine/d3d12_pe/d3d12_pe_exports.c
 * Win32 d3d12.dll entry exports, IID definitions, ID3DBlob, and root signature
 * serialization packing onto bs-patron-winegen's Vkd3dRpc* client functions.
 */
#define INITGUID
#ifndef CONST_VTABLE
#define CONST_VTABLE
#endif
#include "bs_wine_patron_bridge.h"

#include <initguid.h>
#include <d3d12.h>
#include <dxgi1_4.h>

#include "d3d12_pe_internal.h"

#define PE_MAX_RS_PARAMS   64u
#define PE_MAX_RS_RANGES   256u
#define PE_MAX_RS_SAMPLERS 64u
#define PE_HR_BUF_SMALL    ((HRESULT)0x8007007Au)

int d3d12_pe_guid_eq(REFIID a, REFIID b) {
    if (!a || !b) return 0;
    if (a->Data1 != b->Data1 || a->Data2 != b->Data2 || a->Data3 != b->Data3) return 0;
    for (uint32_t i = 0u; i < 8u; i++) {
        if (a->Data4[i] != b->Data4[i]) return 0;
    }
    return 1;
}

void d3d12_pe_copy_str(char *dst, size_t dst_cap, const char *src) {
    if (!dst || dst_cap == 0u) return;
    size_t i = 0u;
    if (src) {
        while (i + 1u < dst_cap && src[i] != '\0') {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

/* ---- CRT-Free Stderr Diagnostics (Zero Heap / Zero CRT Relocs) ---- */

static size_t pe_append_str(char *buf, size_t pos, size_t cap, const char *s) {
    if (!s) return pos;
    while (*s && pos + 1u < cap) buf[pos++] = *s++;
    return pos;
}

static size_t pe_append_hex(char *buf, size_t pos, size_t cap, uint32_t val, uint32_t digits) {
    static const char kHex[] = "0123456789abcdef";
    for (uint32_t i = 0u; i < digits && pos + 1u < cap; i++) {
        uint32_t shift = (digits - 1u - i) * 4u;
        buf[pos++] = kHex[(val >> shift) & 0xFu];
    }
    return pos;
}

static void pe_stderr_write(const char *buf, size_t len) {
    HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
    if (!h || h == INVALID_HANDLE_VALUE || len == 0u) return;
    DWORD written = 0u;
    (void)WriteFile(h, buf, (DWORD)len, &written, NULL);
}

void d3d12_pe_log_unhandled_qi(const char *obj, REFIID riid) {
    char line[192];
    size_t p = 0u;
    p = pe_append_str(line, p, sizeof(line), "vkd3d_pe: unhandled QI on ");
    p = pe_append_str(line, p, sizeof(line), obj ? obj : "?");
    p = pe_append_str(line, p, sizeof(line), ": {");
    if (riid) {
        p = pe_append_hex(line, p, sizeof(line), (uint32_t)riid->Data1, 8u);
        p = pe_append_str(line, p, sizeof(line), "-");
        p = pe_append_hex(line, p, sizeof(line), (uint32_t)riid->Data2, 4u);
        p = pe_append_str(line, p, sizeof(line), "-");
        p = pe_append_hex(line, p, sizeof(line), (uint32_t)riid->Data3, 4u);
        p = pe_append_str(line, p, sizeof(line), "-");
        p = pe_append_hex(line, p, sizeof(line), (uint32_t)riid->Data4[0], 2u);
        p = pe_append_hex(line, p, sizeof(line), (uint32_t)riid->Data4[1], 2u);
        p = pe_append_str(line, p, sizeof(line), "-");
        for (uint32_t i = 2u; i < 8u; i++) {
            p = pe_append_hex(line, p, sizeof(line), (uint32_t)riid->Data4[i], 2u);
        }
    } else {
        p = pe_append_str(line, p, sizeof(line), "NULL");
    }
    p = pe_append_str(line, p, sizeof(line), "}\n");
    pe_stderr_write(line, p);
}

static int pe_stub_mark_seen(const char *fn) {
    static uint64_t g_seen[64];
    uint64_t h = 14695981039346656037ull;
    const char *s = fn ? fn : "?";
    while (*s) {
        h ^= (uint64_t)(uint8_t)(*s++);
        h *= 1099511628211ull;
    }
    if (h == 0ull) h = 1ull;
    for (uint32_t i = 0u; i < 64u; i++) {
        uint32_t slot = (uint32_t)((h + i) & 63u);
        uint64_t cur  = __atomic_load_n(&g_seen[slot], __ATOMIC_ACQUIRE);
        if (cur == h) return 1;
        if (cur == 0ull) {
            uint64_t exp = 0ull;
            if (__atomic_compare_exchange_n(&g_seen[slot], &exp, h, 0,
                                            __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                return 0;
            }
            if (exp == h) return 1;
        }
    }
    return 0;
}

void d3d12_pe_log_stub(const char *fn) {
    if (pe_stub_mark_seen(fn)) return;
    char line[160];
    size_t p = 0u;
    p = pe_append_str(line, p, sizeof(line), "vkd3d_pe: unimplemented stub: ");
    p = pe_append_str(line, p, sizeof(line), fn ? fn : "?");
    p = pe_append_str(line, p, sizeof(line), "\n");
    pe_stderr_write(line, p);
}

/* ---- ID3DBlob (ID3D10Blob) ---- */

static HRESULT STDMETHODCALLTYPE blob_qi(ID3D10Blob *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) || d3d12_pe_guid_eq(riid, &IID_ID3D10Blob)) {
        This->lpVtbl->AddRef(This);
        *ppv = This;
        return S_OK;
    }
    return E_NOINTERFACE;
}

static ULONG STDMETHODCALLTYPE blob_addref(ID3D10Blob *This) {
    d3d12_pe_blob_t *b = (d3d12_pe_blob_t *)This;
    return (ULONG)InterlockedIncrement(&b->refcount);
}

static ULONG STDMETHODCALLTYPE blob_release(ID3D10Blob *This) {
    d3d12_pe_blob_t *b = (d3d12_pe_blob_t *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&b->refcount);
    if (ref == 0u) {
        bs_wine_patron_free(b->data);
        bs_wine_patron_free(b);
    }
    return ref;
}

static void *STDMETHODCALLTYPE blob_get_ptr(ID3D10Blob *This) {
    return ((d3d12_pe_blob_t *)This)->data;
}

static SIZE_T STDMETHODCALLTYPE blob_get_size(ID3D10Blob *This) {
    return ((d3d12_pe_blob_t *)This)->size;
}

static const ID3D10BlobVtbl kBlobVtbl = {
    .QueryInterface   = blob_qi,
    .AddRef           = blob_addref,
    .Release          = blob_release,
    .GetBufferPointer = blob_get_ptr,
    .GetBufferSize    = blob_get_size,
};

HRESULT d3d12_pe_create_blob(const void *data, size_t size, ID3DBlob **out_blob) {
    if (!out_blob) return E_POINTER;
    *out_blob = NULL;
    d3d12_pe_blob_t *b = (d3d12_pe_blob_t *)bs_wine_patron_calloc(1u, sizeof(*b));
    if (!b) return E_OUTOFMEMORY;
    if (size > 0u) {
        b->data = bs_wine_patron_calloc(1u, size);
        if (!b->data) {
            bs_wine_patron_free(b);
            return E_OUTOFMEMORY;
        }
        if (data) bs_wine_patron_copy(b->data, data, size);
    }
    b->iface.lpVtbl = &kBlobVtbl;
    b->refcount     = 1;
    b->magic        = D3D12_PE_MAGIC_BLOB;
    b->size         = size;
    *out_blob       = &b->iface;
    return S_OK;
}

/* ---- Root Signature Serialization Packing ---- */

static HRESULT serialize_rs_common(uint32_t version, uint32_t flags,
                                   const p_vkd3d_rpc_root_param_t *params, uint32_t np,
                                   const D3D12_DESCRIPTOR_RANGE1 *ranges, uint32_t nr,
                                   const D3D12_STATIC_SAMPLER_DESC *samplers, uint32_t ns,
                                   ID3DBlob **out_blob, ID3DBlob **error_blob) {
    if (error_blob) *error_blob = NULL;
    if (!out_blob) return E_INVALIDARG;
    *out_blob = NULL;

    uint32_t cap = 16384u;
    void *buf = bs_wine_patron_calloc(1u, cap);
    if (!buf) return E_OUTOFMEMORY;

    uint32_t out_bytes = 0u;
    HRESULT hr = (HRESULT)Vkd3dRpcSerializeRootSig(
        version, flags, params, np, ranges, nr, samplers, ns, buf, cap, &out_bytes);
    if (hr == PE_HR_BUF_SMALL && out_bytes > cap && out_bytes <= (4u * 1024u * 1024u)) {
        bs_wine_patron_free(buf);
        cap = out_bytes;
        buf = bs_wine_patron_calloc(1u, cap);
        if (!buf) return E_OUTOFMEMORY;
        out_bytes = 0u;
        hr = (HRESULT)Vkd3dRpcSerializeRootSig(
            version, flags, params, np, ranges, nr, samplers, ns, buf, cap, &out_bytes);
    }
    if (SUCCEEDED(hr) && out_bytes > 0u) {
        hr = d3d12_pe_create_blob(buf, (size_t)out_bytes, out_blob);
    } else if (SUCCEEDED(hr)) {
        hr = E_FAIL;
    }
    bs_wine_patron_free(buf);
    return hr;
}

HRESULT WINAPI D3D12SerializeRootSignature(const D3D12_ROOT_SIGNATURE_DESC *desc,
                                           D3D_ROOT_SIGNATURE_VERSION version,
                                           ID3DBlob **blob, ID3DBlob **error_blob) {
    if (error_blob) *error_blob = NULL;
    if (!desc || !blob) return E_INVALIDARG;
    if (desc->NumParameters > PE_MAX_RS_PARAMS || desc->NumStaticSamplers > PE_MAX_RS_SAMPLERS) {
        return E_INVALIDARG;
    }

    p_vkd3d_rpc_root_param_t wp[PE_MAX_RS_PARAMS];
    D3D12_DESCRIPTOR_RANGE1 wr[PE_MAX_RS_RANGES];
    bs_wine_patron_zero(wp, sizeof(wp));
    bs_wine_patron_zero(wr, sizeof(wr));
    uint32_t nr = 0u;

    for (uint32_t i = 0u; i < desc->NumParameters; i++) {
        const D3D12_ROOT_PARAMETER *p = &desc->pParameters[i];
        wp[i].param_type        = (uint32_t)p->ParameterType;
        wp[i].shader_visibility = (uint32_t)p->ShaderVisibility;
        if (p->ParameterType == D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE) {
            uint32_t cnt = p->DescriptorTable.NumDescriptorRanges;
            if (cnt > 0u && !p->DescriptorTable.pDescriptorRanges) return E_INVALIDARG;
            if (nr + cnt > PE_MAX_RS_RANGES) return E_INVALIDARG;
            wp[i].a = nr;
            wp[i].b = cnt;
            for (uint32_t j = 0u; j < cnt; j++) {
                const D3D12_DESCRIPTOR_RANGE *r = &p->DescriptorTable.pDescriptorRanges[j];
                wr[nr].RangeType                         = r->RangeType;
                wr[nr].NumDescriptors                    = r->NumDescriptors;
                wr[nr].BaseShaderRegister                = r->BaseShaderRegister;
                wr[nr].RegisterSpace                     = r->RegisterSpace;
                wr[nr].Flags                             = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
                wr[nr].OffsetInDescriptorsFromTableStart = r->OffsetInDescriptorsFromTableStart;
                nr++;
            }
        } else if (p->ParameterType == D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS) {
            wp[i].a = p->Constants.ShaderRegister;
            wp[i].b = p->Constants.RegisterSpace;
            wp[i].c = p->Constants.Num32BitValues;
        } else {
            wp[i].a = p->Descriptor.ShaderRegister;
            wp[i].b = p->Descriptor.RegisterSpace;
        }
    }
    return serialize_rs_common(
        (uint32_t)version, (uint32_t)desc->Flags,
        desc->NumParameters ? wp : NULL, desc->NumParameters,
        nr ? wr : NULL, nr,
        desc->NumStaticSamplers ? desc->pStaticSamplers : NULL, desc->NumStaticSamplers,
        blob, error_blob);
}

HRESULT WINAPI D3D12SerializeVersionedRootSignature(const D3D12_VERSIONED_ROOT_SIGNATURE_DESC *desc,
                                                    ID3DBlob **blob, ID3DBlob **error_blob) {
    if (error_blob) *error_blob = NULL;
    if (!desc || !blob) return E_INVALIDARG;
    if (desc->Version == D3D_ROOT_SIGNATURE_VERSION_1_0) {
        return D3D12SerializeRootSignature(&desc->Desc_1_0, D3D_ROOT_SIGNATURE_VERSION_1_0,
                                           blob, error_blob);
    }
    if (desc->Version != D3D_ROOT_SIGNATURE_VERSION_1_1) return E_INVALIDARG;

    const D3D12_ROOT_SIGNATURE_DESC1 *d = &desc->Desc_1_1;
    if (d->NumParameters > PE_MAX_RS_PARAMS || d->NumStaticSamplers > PE_MAX_RS_SAMPLERS) {
        return E_INVALIDARG;
    }
    p_vkd3d_rpc_root_param_t wp[PE_MAX_RS_PARAMS];
    D3D12_DESCRIPTOR_RANGE1 wr[PE_MAX_RS_RANGES];
    bs_wine_patron_zero(wp, sizeof(wp));
    bs_wine_patron_zero(wr, sizeof(wr));
    uint32_t nr = 0u;

    for (uint32_t i = 0u; i < d->NumParameters; i++) {
        const D3D12_ROOT_PARAMETER1 *p = &d->pParameters[i];
        wp[i].param_type        = (uint32_t)p->ParameterType;
        wp[i].shader_visibility = (uint32_t)p->ShaderVisibility;
        if (p->ParameterType == D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE) {
            uint32_t cnt = p->DescriptorTable.NumDescriptorRanges;
            if (cnt > 0u && !p->DescriptorTable.pDescriptorRanges) return E_INVALIDARG;
            if (nr + cnt > PE_MAX_RS_RANGES) return E_INVALIDARG;
            wp[i].a = nr;
            wp[i].b = cnt;
            for (uint32_t j = 0u; j < cnt; j++) {
                bs_wine_patron_copy(&wr[nr], &p->DescriptorTable.pDescriptorRanges[j], sizeof(wr[0]));
                nr++;
            }
        } else if (p->ParameterType == D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS) {
            wp[i].a = p->Constants.ShaderRegister;
            wp[i].b = p->Constants.RegisterSpace;
            wp[i].c = p->Constants.Num32BitValues;
        } else {
            wp[i].a = p->Descriptor.ShaderRegister;
            wp[i].b = p->Descriptor.RegisterSpace;
            wp[i].c = (uint32_t)p->Descriptor.Flags;
        }
    }
    return serialize_rs_common(
        (uint32_t)D3D_ROOT_SIGNATURE_VERSION_1_1, (uint32_t)d->Flags,
        d->NumParameters ? wp : NULL, d->NumParameters,
        nr ? wr : NULL, nr,
        d->NumStaticSamplers ? d->pStaticSamplers : NULL, d->NumStaticSamplers,
        blob, error_blob);
}

/* ---- D3D12 DLL Entry Exports ---- */

static int d3d12_pe_probe_fl_supported(D3D_FEATURE_LEVEL fl) {
    return (fl == D3D_FEATURE_LEVEL_11_0 ||
            fl == D3D_FEATURE_LEVEL_11_1 ||
            fl == D3D_FEATURE_LEVEL_12_0) ? 1 : 0;
}

HRESULT WINAPI D3D12CreateDevice(IUnknown *adapter, D3D_FEATURE_LEVEL minimum_feature_level,
                                 REFIID riid, void **ppDevice) {
    if (ppDevice) *ppDevice = NULL;

    if (!ppDevice) {
        /* MSDN: NULL ppDevice probes creation support without instantiating a device. */
        uint32_t fl = (uint32_t)minimum_feature_level;
        if (fl == 0xC100u || fl == 0xC200u) return DXGI_ERROR_UNSUPPORTED;
        if (!d3d12_pe_probe_fl_supported(minimum_feature_level)) return E_INVALIDARG;

        p_vkd3d_rpc_info_t info;
        bs_wine_patron_zero(&info, sizeof(info));
        HRESULT hr = (HRESULT)Vkd3dRpcGetInfo(&info, (uint32_t)sizeof(info));
        if (FAILED(hr) || info.vk_api_version < 0x00403000u) {
            return FAILED(hr) ? hr : DXGI_ERROR_UNSUPPORTED;
        }
        return S_FALSE;
    }

    uint64_t dev_h = 0ull;
    uint32_t desc_inc[4];
    bs_wine_patron_zero(desc_inc, sizeof(desc_inc));

    HRESULT hr = (HRESULT)Vkd3dRpcCreateDevice((uint32_t)minimum_feature_level, &dev_h, desc_inc);
    if (FAILED(hr) || dev_h == 0ull) return FAILED(hr) ? hr : E_FAIL;

    /* d3d12_pe_create_device_obj assumes ownership of dev_h and releases on any failure. */
    return d3d12_pe_create_device_obj(dev_h, desc_inc, adapter, riid, ppDevice);
}

/* ---- Agility SDK: ID3D12SDKConfiguration1 & ID3D12DeviceFactory ---- */

static const GUID kCLSID_D3D12DeviceFactory = {
    0x114863bfu, 0xc386u, 0x4aeeu, { 0xb3, 0x9d, 0x8f, 0x0b, 0xbb, 0x06, 0x29, 0x55 }
};

typedef struct d3d12_pe_dev_factory {
    ID3D12DeviceFactory        iface;
    LONG                       refcount;
    uint32_t                   magic;
    D3D12_DEVICE_FACTORY_FLAGS flags;
} d3d12_pe_dev_factory_t;

static HRESULT STDMETHODCALLTYPE df_qi(ID3D12DeviceFactory *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12DeviceFactory)) {
        This->lpVtbl->AddRef(This);
        *ppv = This;
        return S_OK;
    }
    d3d12_pe_log_unhandled_qi("ID3D12DeviceFactory", riid);
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE df_addref(ID3D12DeviceFactory *This) {
    return (ULONG)InterlockedIncrement(&((d3d12_pe_dev_factory_t *)This)->refcount);
}
static ULONG STDMETHODCALLTYPE df_release(ID3D12DeviceFactory *This) {
    d3d12_pe_dev_factory_t *f = (d3d12_pe_dev_factory_t *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&f->refcount);
    if (ref == 0u) { f->magic = 0u; bs_wine_patron_free(f); }
    return ref;
}
static HRESULT STDMETHODCALLTYPE df_init_global(ID3D12DeviceFactory *This) {
    (void)This; return S_OK;
}
static HRESULT STDMETHODCALLTYPE df_apply_global(ID3D12DeviceFactory *This) {
    (void)This; return S_OK;
}
static HRESULT STDMETHODCALLTYPE df_set_flags(ID3D12DeviceFactory *This,
                                              D3D12_DEVICE_FACTORY_FLAGS flags) {
    ((d3d12_pe_dev_factory_t *)This)->flags = flags;
    return S_OK;
}
static D3D12_DEVICE_FACTORY_FLAGS STDMETHODCALLTYPE df_get_flags(ID3D12DeviceFactory *This) {
    return ((d3d12_pe_dev_factory_t *)This)->flags;
}
static HRESULT STDMETHODCALLTYPE df_get_cfg(ID3D12DeviceFactory *This, REFCLSID clsid,
                                            REFIID iid, void **ppv) {
    (void)This; (void)clsid; (void)iid;
    if (ppv) *ppv = NULL;
    return E_NOINTERFACE;
}
static HRESULT STDMETHODCALLTYPE df_enable_exp(ID3D12DeviceFactory *This, UINT n, const IID *iids,
                                               void *cfgs, UINT *sizes) {
    (void)This; (void)n; (void)iids; (void)cfgs; (void)sizes;
    return E_NOINTERFACE;
}
static HRESULT STDMETHODCALLTYPE df_create_dev(ID3D12DeviceFactory *This, IUnknown *adapter,
                                               D3D_FEATURE_LEVEL fl, REFIID riid, void **ppv) {
    (void)This;
    return D3D12CreateDevice(adapter, fl, riid, ppv);
}

static const ID3D12DeviceFactoryVtbl kDevFactoryVtbl = {
    .QueryInterface             = df_qi,
    .AddRef                     = df_addref,
    .Release                    = df_release,
    .InitializeFromGlobalState  = df_init_global,
    .ApplyToGlobalState         = df_apply_global,
    .SetFlags                   = df_set_flags,
    .GetFlags                   = df_get_flags,
    .GetConfigurationInterface  = df_get_cfg,
    .EnableExperimentalFeatures = df_enable_exp,
    .CreateDevice               = df_create_dev,
};

static HRESULT create_dev_factory(REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    d3d12_pe_dev_factory_t *f = (d3d12_pe_dev_factory_t *)bs_wine_patron_calloc(1u, sizeof(*f));
    if (!f) return E_OUTOFMEMORY;
    f->iface.lpVtbl = &kDevFactoryVtbl;
    f->refcount     = 1;
    f->magic        = D3D12_PE_MAGIC_DEV_FAC;
    HRESULT hr = df_qi(&f->iface, riid, ppv);
    (void)df_release(&f->iface);
    return hr;
}

typedef struct d3d12_pe_sdk_cfg {
    ID3D12SDKConfiguration1 iface;
    LONG                    refcount;
    uint32_t                magic;
} d3d12_pe_sdk_cfg_t;

static HRESULT STDMETHODCALLTYPE scfg_qi(ID3D12SDKConfiguration1 *This, REFIID riid, void **ppv) {
    if (!ppv) return E_POINTER;
    *ppv = NULL;
    if (d3d12_pe_guid_eq(riid, &IID_IUnknown) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12SDKConfiguration) ||
        d3d12_pe_guid_eq(riid, &IID_ID3D12SDKConfiguration1)) {
        This->lpVtbl->AddRef(This);
        *ppv = This;
        return S_OK;
    }
    d3d12_pe_log_unhandled_qi("ID3D12SDKConfiguration1", riid);
    return E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE scfg_addref(ID3D12SDKConfiguration1 *This) {
    return (ULONG)InterlockedIncrement(&((d3d12_pe_sdk_cfg_t *)This)->refcount);
}
static ULONG STDMETHODCALLTYPE scfg_release(ID3D12SDKConfiguration1 *This) {
    d3d12_pe_sdk_cfg_t *c = (d3d12_pe_sdk_cfg_t *)This;
    ULONG ref = (ULONG)InterlockedDecrement(&c->refcount);
    if (ref == 0u) { c->magic = 0u; bs_wine_patron_free(c); }
    return ref;
}
static HRESULT STDMETHODCALLTYPE scfg_set_ver(ID3D12SDKConfiguration1 *This, UINT ver,
                                              const char *path) {
    (void)This; (void)ver; (void)path;
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE scfg_create_fac(ID3D12SDKConfiguration1 *This, UINT ver,
                                                 const char *path, REFIID riid, void **ppv) {
    (void)This; (void)ver; (void)path;
    return create_dev_factory(riid, ppv);
}
static void STDMETHODCALLTYPE scfg_free_unused(ID3D12SDKConfiguration1 *This) { (void)This; }

static const ID3D12SDKConfiguration1Vtbl kSdkCfgVtbl = {
    .QueryInterface      = scfg_qi,
    .AddRef              = scfg_addref,
    .Release             = scfg_release,
    .SetSDKVersion       = scfg_set_ver,
    .CreateDeviceFactory = scfg_create_fac,
    .FreeUnusedSDKs      = scfg_free_unused,
};

HRESULT WINAPI D3D12GetDebugInterface(REFIID iid, void **debug) {
    (void)iid;
    if (debug) *debug = NULL;
    return E_NOINTERFACE;
}

HRESULT WINAPI D3D12CreateRootSignatureDeserializer(const void *data, SIZE_T data_size,
                                                    REFIID iid, void **deserializer) {
    (void)data; (void)data_size; (void)iid;
    if (deserializer) *deserializer = NULL;
    d3d12_pe_log_stub("D3D12CreateRootSignatureDeserializer");
    return E_NOTIMPL;
}

HRESULT WINAPI D3D12CreateVersionedRootSignatureDeserializer(const void *data, SIZE_T data_size,
                                                             REFIID iid, void **deserializer) {
    (void)data; (void)data_size; (void)iid;
    if (deserializer) *deserializer = NULL;
    d3d12_pe_log_stub("D3D12CreateVersionedRootSignatureDeserializer");
    return E_NOTIMPL;
}

HRESULT WINAPI D3D12EnableExperimentalFeatures(UINT feature_count, const IID *iids,
                                               void *configurations, UINT *configurations_sizes) {
    (void)feature_count; (void)iids; (void)configurations; (void)configurations_sizes;
    return E_NOINTERFACE;
}

HRESULT WINAPI D3D12GetInterface(REFCLSID clsid, REFIID iid, void **debug) {
    if (debug) *debug = NULL;
    if (!clsid || !iid || !debug) return E_INVALIDARG;
    if (d3d12_pe_guid_eq(clsid, &CLSID_D3D12SDKConfiguration)) {
        d3d12_pe_sdk_cfg_t *c = (d3d12_pe_sdk_cfg_t *)bs_wine_patron_calloc(1u, sizeof(*c));
        if (!c) return E_OUTOFMEMORY;
        c->iface.lpVtbl = &kSdkCfgVtbl;
        c->refcount     = 1;
        c->magic        = D3D12_PE_MAGIC_SDK_CFG;
        HRESULT hr = scfg_qi(&c->iface, iid, debug);
        (void)scfg_release(&c->iface);
        return hr;
    }
    if (d3d12_pe_guid_eq(clsid, &kCLSID_D3D12DeviceFactory)) {
        return create_dev_factory(iid, debug);
    }
    d3d12_pe_log_unhandled_qi("D3D12GetInterface(clsid)", clsid);
    return E_NOINTERFACE;
}
