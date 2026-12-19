/*
 * vkd3d.patron/wine/d3d12_pe/d3d12_pe_display.c
 * Opaque Win32 display & input bridge for vkd3d.patron's ARM64EC/x64 PE d3d12.dll.
 *
 * Bridges DXGI swapchains onto Blacksmith's display.patron + wineblacksmith.so
 * hardware input pipeline via bs_forge_ingress.dll (BS_INGRESS_OP_DISP_*):
 *   - Discovers the game HWND dynamically (direct HWND on IWineDXGISwapChainFactory,
 *     or process EnumWindows scoring on DXVK's IDXGIVkSwapChainFactory).
 *   - Upgrades bs_forge_ingress from headless/GDI to BS_INGRESS_WINDOW_FULL.
 *   - Publishes surface HWND, swapchain dims, and per-frame present ticks.
 *   - Runs a THREAD_PRIORITY_HIGHEST waiter thread on BS_INGRESS_OP_DISP_WAIT_CMDS
 *     so wineblacksmith.so injects keyboard/mouse input directly via
 *     NtUserSendHardwareInput (with a dynamic user32.dll fallback if unloaded).
 *
 * ZERO static user32.dll imports, ZERO ARM64EC CRT memory/heap relocations.
 */
#include "d3d12_pe_internal.h"
#include "bs_abi_display_cmd_wire.h"

#ifndef MOUSEEVENTF_MOVE_NOCOALESCE
#define MOUSEEVENTF_MOVE_NOCOALESCE 0x2000u
#endif

/* Exact ingress op numbers & fixed-width PODs matching bs_shopkeep_ingress.h. */
enum pe_disp_ingress_op {
    PE_DISP_OP_SURFACE   = 20u,
    PE_DISP_OP_SWAPCHAIN = 21u,
    PE_DISP_OP_PRESENT   = 22u,
    PE_DISP_OP_WAIT_CMDS = 27u,
    PE_DISP_OP_WAKE      = 28u,
};

typedef struct pe_disp_arg_surface {
    uint32_t hwnd;
    uint32_t facts;
} pe_disp_arg_surface_t;
_Static_assert(sizeof(pe_disp_arg_surface_t) == 8u, "pe_disp_arg_surface_t ABI size");

typedef struct pe_disp_arg_swapchain {
    uint32_t width;
    uint32_t height;
} pe_disp_arg_swapchain_t;
_Static_assert(sizeof(pe_disp_arg_swapchain_t) == 8u, "pe_disp_arg_swapchain_t ABI size");

typedef struct pe_disp_arg_present {
    uint32_t sdl_relative;
    uint32_t reserved;
} pe_disp_arg_present_t;
_Static_assert(sizeof(pe_disp_arg_present_t) == 8u, "pe_disp_arg_present_t ABI size");

typedef struct pe_disp_arg_wait {
    uint64_t out_cmds_ptr;
    uint32_t max_cmds;
    uint32_t timeout_ms;
    uint32_t out_count;
    uint32_t reserved;
} pe_disp_arg_wait_t;
_Static_assert(sizeof(pe_disp_arg_wait_t) == 24u, "pe_disp_arg_wait_t ABI size");

/* Dynamic user32.dll / SDL2.dll function pointers (zero static user32 imports). */
typedef BOOL  (WINAPI *pfn_enum_windows_t)(WNDENUMPROC proc, LPARAM lp);
typedef DWORD (WINAPI *pfn_get_win_tid_pid_t)(HWND hwnd, LPDWORD out_pid);
typedef BOOL  (WINAPI *pfn_get_client_rect_t)(HWND hwnd, LPRECT rc);
typedef int   (WINAPI *pfn_get_win_text_a_t)(HWND hwnd, LPSTR buf, int max_count);
typedef BOOL  (WINAPI *pfn_is_win_visible_t)(HWND hwnd);
typedef BOOL  (WINAPI *pfn_is_window_t)(HWND hwnd);
typedef HWND  (WINAPI *pfn_get_window_t)(HWND hwnd, UINT cmd);
typedef HWND  (WINAPI *pfn_get_fg_win_t)(void);
typedef HWND  (WINAPI *pfn_get_active_win_t)(void);
typedef LONG  (WINAPI *pfn_get_win_long_a_t)(HWND hwnd, int idx);
typedef HWND  (WINAPI *pfn_get_ancestor_t)(HWND hwnd, UINT flags);
typedef BOOL  (WINAPI *pfn_post_msg_w_t)(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
typedef UINT  (WINAPI *pfn_send_input_t)(UINT count, LPINPUT inputs, int cb_size);
typedef BOOL  (WINAPI *pfn_set_cursor_pos_t)(int x, int y);
typedef BOOL  (WINAPI *pfn_client_to_screen_t)(HWND hwnd, LPPOINT pt);
typedef BOOL  (WINAPI *pfn_set_fg_win_t)(HWND hwnd);
typedef HWND  (WINAPI *pfn_set_focus_t)(HWND hwnd);
typedef int   (*pfn_sdl_get_rel_mouse_t)(void);

typedef struct pe_u32_fallback {
    int                    inited;
    HWND                   surface;
    HWND                   top;
    pfn_is_window_t        pIsWindow;
    pfn_get_ancestor_t     pGetAncestor;
    pfn_post_msg_w_t       pPostMessageW;
    pfn_send_input_t       pSendInput;
    pfn_set_cursor_pos_t   pSetCursorPos;
    pfn_client_to_screen_t pClientToScreen;
    pfn_set_fg_win_t       pSetForegroundWindow;
    pfn_set_focus_t        pSetFocus;
} pe_u32_fallback_t;

struct d3d12_pe_disp {
    bs_wpb_c2_dispatch_fn_t p_dispatch;
    pfn_sdl_get_rel_mouse_t p_sdl_rel;
    HWND                    hwnd;
    uint32_t                width;
    uint32_t                height;
    int                     headless;
    int                     attached;
    int                     logged_no_hwnd;
    volatile LONG           stop;
    HANDLE                  wait_thread;
    pe_u32_fallback_t       fb;
};

static int disp_is_headless_env(void) {
    char hl[16];
    bs_wine_patron_zero(hl, sizeof(hl));
    return (GetEnvironmentVariableA("BLACKSMITH_HEADLESS", hl, (DWORD)sizeof(hl)) > 0u &&
            hl[0] == '1' && hl[1] == '\0') ? 1 : 0;
}

/* ---- Dynamic HWND Discovery & Title/Dimension Lookup ---- */

typedef struct disp_enum_ctx {
    DWORD                pid;
    uint32_t             want_w;
    uint32_t             want_h;
    HWND                 fg;
    HWND                 active;
    HWND                 best;
    int32_t              best_score;
    int64_t              best_area;
    pfn_get_win_tid_pid_t pGetPid;
    pfn_get_client_rect_t pGetClientRect;
    pfn_is_win_visible_t  pIsVisible;
    pfn_get_window_t      pGetWindow;
    pfn_get_win_long_a_t  pGetLongA;
    pfn_get_win_text_a_t  pGetTextA;
} disp_enum_ctx_t;

static BOOL CALLBACK disp_enum_hwnd_cb(HWND hwnd, LPARAM lp) {
    disp_enum_ctx_t *c = (disp_enum_ctx_t *)(uintptr_t)lp;
    DWORD pid = 0u;
    (void)c->pGetPid(hwnd, &pid);
    if (pid != c->pid) return TRUE;

    RECT rc;
    bs_wine_patron_zero(&rc, sizeof(rc));
    uint32_t cw = 0u, ch = 0u;
    if (c->pGetClientRect && c->pGetClientRect(hwnd, &rc)) {
        if (rc.right > rc.left)  cw = (uint32_t)(rc.right - rc.left);
        if (rc.bottom > rc.top)  ch = (uint32_t)(rc.bottom - rc.top);
    }

    int32_t score = 0;
    if (c->want_w > 0u && c->want_h > 0u && cw == c->want_w && ch == c->want_h) {
        score += 10000;
    } else if (cw >= 64u && ch >= 64u) {
        score += 1000;
    } else if (cw == 0u || ch == 0u) {
        score -= 1000;
    }
    if (c->pIsVisible && c->pIsVisible(hwnd))               score += 500;
    if (hwnd == c->fg || hwnd == c->active)                 score += 300;
    if (c->pGetWindow && c->pGetWindow(hwnd, GW_OWNER) == NULL) score += 100;
    if (c->pGetLongA && (c->pGetLongA(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0) {
        score -= 500;
    }
    if (c->pGetTextA) {
        char title[16];
        bs_wine_patron_zero(title, sizeof(title));
        if (c->pGetTextA(hwnd, title, (int)sizeof(title)) > 0 && title[0] != '\0') {
            score += 50;
        }
    }

    int64_t area = (int64_t)cw * (int64_t)ch;
    if (!c->best || score > c->best_score || (score == c->best_score && area > c->best_area)) {
        c->best       = hwnd;
        c->best_score = score;
        c->best_area  = area;
    }
    return TRUE;
}

static HWND disp_find_process_hwnd(uint32_t want_w, uint32_t want_h) {
    HMODULE u32 = GetModuleHandleA("user32.dll");
    if (!u32) return NULL;
    pfn_enum_windows_t p_enum =
        (pfn_enum_windows_t)(void *)GetProcAddress(u32, "EnumWindows");
    pfn_get_win_tid_pid_t p_pid =
        (pfn_get_win_tid_pid_t)(void *)GetProcAddress(u32, "GetWindowThreadProcessId");
    if (!p_enum || !p_pid) return NULL;

    pfn_get_fg_win_t p_fg =
        (pfn_get_fg_win_t)(void *)GetProcAddress(u32, "GetForegroundWindow");
    pfn_get_active_win_t p_act =
        (pfn_get_active_win_t)(void *)GetProcAddress(u32, "GetActiveWindow");

    disp_enum_ctx_t ctx;
    bs_wine_patron_zero(&ctx, sizeof(ctx));
    ctx.pid            = GetCurrentProcessId();
    ctx.want_w         = want_w;
    ctx.want_h         = want_h;
    ctx.fg             = p_fg ? p_fg() : NULL;
    ctx.active         = p_act ? p_act() : NULL;
    ctx.pGetPid        = p_pid;
    ctx.pGetClientRect = (pfn_get_client_rect_t)(void *)GetProcAddress(u32, "GetClientRect");
    ctx.pIsVisible     = (pfn_is_win_visible_t)(void *)GetProcAddress(u32, "IsWindowVisible");
    ctx.pGetWindow     = (pfn_get_window_t)(void *)GetProcAddress(u32, "GetWindow");
    ctx.pGetLongA      = (pfn_get_win_long_a_t)(void *)GetProcAddress(u32, "GetWindowLongA");
    ctx.pGetTextA      = (pfn_get_win_text_a_t)(void *)GetProcAddress(u32, "GetWindowTextA");

    (void)p_enum(disp_enum_hwnd_cb, (LPARAM)(uintptr_t)&ctx);
    return ctx.best;
}

static void disp_resolve_dims_and_title(HWND hwnd, uint32_t *io_w, uint32_t *io_h,
                                        char *title, size_t title_cap) {
    if (title && title_cap > 0u) {
        d3d12_pe_copy_str(title, title_cap, "Blacksmith Direct3D 12");
    }
    if (!hwnd) return;
    HMODULE u32 = GetModuleHandleA("user32.dll");
    if (!u32) return;
    if (io_w && io_h && (*io_w == 0u || *io_h == 0u)) {
        pfn_get_client_rect_t p_rect =
            (pfn_get_client_rect_t)(void *)GetProcAddress(u32, "GetClientRect");
        RECT rc;
        bs_wine_patron_zero(&rc, sizeof(rc));
        if (p_rect && p_rect(hwnd, &rc)) {
            if (*io_w == 0u && rc.right > rc.left)  *io_w = (uint32_t)(rc.right - rc.left);
            if (*io_h == 0u && rc.bottom > rc.top) *io_h = (uint32_t)(rc.bottom - rc.top);
        }
    }
    if (title && title_cap > 1u) {
        pfn_get_win_text_a_t p_txt =
            (pfn_get_win_text_a_t)(void *)GetProcAddress(u32, "GetWindowTextA");
        char tmp[128];
        bs_wine_patron_zero(tmp, sizeof(tmp));
        if (p_txt && p_txt(hwnd, tmp, (int)sizeof(tmp)) > 0 && tmp[0] != '\0') {
            d3d12_pe_copy_str(title, title_cap, tmp);
        }
    }
}

void d3d12_pe_display_resolve_dims(HWND hwnd, uint32_t *io_w, uint32_t *io_h) {
    disp_resolve_dims_and_title(hwnd, io_w, io_h, NULL, 0u);
}

/* ---- Dynamic user32.dll Fallback Relay (when wineblacksmith.so is absent) ---- */

static void fb_init(pe_u32_fallback_t *fb) {
    if (fb->inited) return;
    fb->inited = 1;
    HMODULE u32 = GetModuleHandleA("user32.dll");
    if (!u32) u32 = LoadLibraryA("user32.dll");
    if (!u32) return;
    fb->pIsWindow            = (pfn_is_window_t)(void *)GetProcAddress(u32, "IsWindow");
    fb->pGetAncestor         = (pfn_get_ancestor_t)(void *)GetProcAddress(u32, "GetAncestor");
    fb->pPostMessageW        = (pfn_post_msg_w_t)(void *)GetProcAddress(u32, "PostMessageW");
    fb->pSendInput           = (pfn_send_input_t)(void *)GetProcAddress(u32, "SendInput");
    fb->pSetCursorPos        = (pfn_set_cursor_pos_t)(void *)GetProcAddress(u32, "SetCursorPos");
    fb->pClientToScreen      = (pfn_client_to_screen_t)(void *)GetProcAddress(u32, "ClientToScreen");
    fb->pSetForegroundWindow = (pfn_set_fg_win_t)(void *)GetProcAddress(u32, "SetForegroundWindow");
    fb->pSetFocus            = (pfn_set_focus_t)(void *)GetProcAddress(u32, "SetFocus");
}

static void fb_op_attach(pe_u32_fallback_t *fb, const bs_display_cmd_t *c) {
    HWND h = (HWND)(intptr_t)(int32_t)c->a;
    if (!h) return;
    HWND root = fb->pGetAncestor ? fb->pGetAncestor(h, GA_ROOT) : h;
    fb->surface = h;
    fb->top     = (root && (!fb->pIsWindow || fb->pIsWindow(root))) ? root : h;
}

static void fb_op_send_key(pe_u32_fallback_t *fb, const bs_display_cmd_t *c) {
    if (!fb->pSendInput) return;
    INPUT in;
    bs_wine_patron_zero(&in, sizeof(in));
    in.type       = INPUT_KEYBOARD;
    in.ki.wVk     = (WORD)c->a;
    in.ki.wScan   = (WORD)c->b;
    in.ki.dwFlags = (DWORD)c->c;
    (void)fb->pSendInput(1u, &in, (int)sizeof(in));
}

static void fb_op_post_key(pe_u32_fallback_t *fb, const bs_display_cmd_t *c) {
    if (fb->surface && fb->pPostMessageW) {
        (void)fb->pPostMessageW(fb->surface, (UINT)c->a, (WPARAM)c->b, (LPARAM)(DWORD)c->c);
    }
}

static void fb_op_send_mouse(pe_u32_fallback_t *fb, const bs_display_cmd_t *c) {
    if (!fb->pSendInput) return;
    INPUT in;
    bs_wine_patron_zero(&in, sizeof(in));
    in.type         = INPUT_MOUSE;
    in.mi.dx        = (LONG)c->x;
    in.mi.dy        = (LONG)c->y;
    in.mi.mouseData = (DWORD)c->b;
    in.mi.dwFlags   = (DWORD)c->a;
    (void)fb->pSendInput(1u, &in, (int)sizeof(in));
}

static void fb_op_send_raw_mouse(pe_u32_fallback_t *fb, const bs_display_cmd_t *c) {
    if (!fb->pSendInput) return;
    INPUT in;
    bs_wine_patron_zero(&in, sizeof(in));
    in.type       = INPUT_MOUSE;
    in.mi.dx      = (LONG)c->x;
    in.mi.dy      = (LONG)c->y;
    in.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_MOVE_NOCOALESCE;
    (void)fb->pSendInput(1u, &in, (int)sizeof(in));
}

static void fb_op_cursor_to(pe_u32_fallback_t *fb, const bs_display_cmd_t *c) {
    POINT pt = { (LONG)c->x, (LONG)c->y };
    if (fb->surface && fb->pClientToScreen && fb->pSetCursorPos &&
        fb->pClientToScreen(fb->surface, &pt)) {
        (void)fb->pSetCursorPos((int)pt.x, (int)pt.y);
    }
}

static void fb_op_post_input(pe_u32_fallback_t *fb, const bs_display_cmd_t *c) {
    if (fb->surface && fb->pPostMessageW) {
        (void)fb->pPostMessageW(fb->surface, (UINT)c->a, (WPARAM)c->b, MAKELPARAM(c->x, c->y));
    }
}

static void fb_op_post_input_raw(pe_u32_fallback_t *fb, const bs_display_cmd_t *c) {
    if (fb->surface && fb->pPostMessageW) {
        (void)fb->pPostMessageW(fb->surface, (UINT)c->a, (WPARAM)c->b, (LPARAM)(DWORD)c->c);
    }
}

static void fb_op_post_wheel(pe_u32_fallback_t *fb, const bs_display_cmd_t *c) {
    if (!fb->surface || !fb->pPostMessageW) return;
    POINT pt = { (LONG)c->x, (LONG)c->y };
    if (fb->pClientToScreen) (void)fb->pClientToScreen(fb->surface, &pt);
    (void)fb->pPostMessageW(fb->surface, WM_MOUSEWHEEL, (WPARAM)c->b, MAKELPARAM(pt.x, pt.y));
}

static void fb_op_post_top(pe_u32_fallback_t *fb, const bs_display_cmd_t *c) {
    HWND t = fb->top ? fb->top : fb->surface;
    if (t && fb->pPostMessageW) {
        (void)fb->pPostMessageW(t, (UINT)c->a, (WPARAM)c->b, (LPARAM)(DWORD)c->c);
    }
}

static void fb_op_set_fg(pe_u32_fallback_t *fb, const bs_display_cmd_t *c) {
    (void)c;
    HWND t = fb->top ? fb->top : fb->surface;
    if (t && fb->pSetForegroundWindow) (void)fb->pSetForegroundWindow(t);
}

static void fb_op_set_focus(pe_u32_fallback_t *fb, const bs_display_cmd_t *c) {
    (void)c;
    if (fb->surface && fb->pSetFocus) (void)fb->pSetFocus(fb->surface);
}

typedef void (*pe_fb_op_fn_t)(pe_u32_fallback_t *fb, const bs_display_cmd_t *c);

static const pe_fb_op_fn_t kFallbackOps[] = {
    [BS_DISPLAY_OP_ATTACH]         = fb_op_attach,
    [BS_DISPLAY_OP_SEND_KEY]       = fb_op_send_key,
    [BS_DISPLAY_OP_POST_KEY]       = fb_op_post_key,
    [BS_DISPLAY_OP_SEND_MOUSE]     = fb_op_send_mouse,
    [BS_DISPLAY_OP_CURSOR_TO]      = fb_op_cursor_to,
    [BS_DISPLAY_OP_POST_INPUT]     = fb_op_post_input,
    [BS_DISPLAY_OP_POST_INPUT_RAW] = fb_op_post_input_raw,
    [BS_DISPLAY_OP_POST_WHEEL]     = fb_op_post_wheel,
    [BS_DISPLAY_OP_POST_TOP]       = fb_op_post_top,
    [BS_DISPLAY_OP_SET_FOREGROUND] = fb_op_set_fg,
    [BS_DISPLAY_OP_SET_FOCUS]      = fb_op_set_focus,
    [BS_DISPLAY_OP_SEND_RAW_MOUSE] = fb_op_send_raw_mouse,
};

static void fb_run_cmds(pe_u32_fallback_t *fb, const bs_display_cmd_t *cmds, uint32_t count) {
    fb_init(fb);
    uint32_t n_ops = (uint32_t)(sizeof(kFallbackOps) / sizeof(kFallbackOps[0]));
    for (uint32_t i = 0u; i < count; i++) {
        uint32_t op = cmds[i].op;
        if (op < n_ops && kFallbackOps[op]) kFallbackOps[op](fb, &cmds[i]);
    }
}

/* ---- Dedicated Input Waiter Thread ---- */

static DWORD WINAPI disp_wait_thread_main(LPVOID arg) {
    d3d12_pe_disp_t *d = (d3d12_pe_disp_t *)arg;
    if (!d || !d->p_dispatch) return 0u;
    (void)SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);

    bs_display_cmd_t cmds[64];
    while (InterlockedCompareExchange(&d->stop, 0, 0) == 0) {
        pe_disp_arg_wait_t dw;
        bs_wine_patron_zero(&dw, sizeof(dw));
        dw.out_cmds_ptr = (uint64_t)(uintptr_t)cmds;
        dw.max_cmds     = 64u;
        dw.timeout_ms   = 0xFFFFFFFFu;
        int rc = d->p_dispatch(PE_DISP_OP_WAIT_CMDS, &dw);
        if (rc != BS_WPB_OK) break;
        if (dw.out_count > 0u) {
            uint32_t cnt = (dw.out_count <= 64u) ? dw.out_count : 64u;
            fb_run_cmds(&d->fb, cmds, cnt);
        }
    }
    return 0u;
}

static void disp_attach_hwnd(d3d12_pe_disp_t *d, HWND hwnd) {
    if (!d || !d->p_dispatch || !hwnd) return;
    d->hwnd = hwnd;

    uint32_t facts = d->headless ? BS_DISPLAY_FACT_HEADLESS : 0u;
    if (GetModuleHandleA("winemac.drv") || GetModuleHandleA("winemac.dll")) {
        facts |= BS_DISPLAY_FACT_WINEMAC;
    }
    HMODULE sdl = GetModuleHandleA("SDL2.dll");
    if (sdl) {
        facts |= BS_DISPLAY_FACT_SDL;
        d->p_sdl_rel = (pfn_sdl_get_rel_mouse_t)(void *)GetProcAddress(
            sdl, "SDL_GetRelativeMouseMode");
    }

    pe_disp_arg_surface_t sa;
    sa.hwnd  = (uint32_t)(uintptr_t)hwnd;
    sa.facts = facts;
    (void)d->p_dispatch(PE_DISP_OP_SURFACE, &sa);

    pe_disp_arg_swapchain_t sc;
    sc.width  = d->width;
    sc.height = d->height;
    (void)d->p_dispatch(PE_DISP_OP_SWAPCHAIN, &sc);

    d->attached = 1;
    if (!d->wait_thread) {
        (void)InterlockedExchange(&d->stop, 0);
        d->wait_thread = CreateThread(NULL, 0u, disp_wait_thread_main, d, 0u, NULL);
    }
}

static void disp_upgrade_ingress_windowed(HMODULE h_ing, HWND hwnd, uint32_t w, uint32_t h) {
    bs_wpb_c2_start_fn_t p_start =
        (bs_wpb_c2_start_fn_t)(void *)GetProcAddress(h_ing, "bs_c2_start");
    if (!p_start) return;

    bs_wpb_start_args_t sa;
    bs_wine_patron_zero(&sa, sizeof(sa));
    sa.abi_version   = BS_WPB_INGRESS_ABI_V1;
    sa.windowed      = 1u; /* BS_INGRESS_WINDOW_FULL */
    sa.width         = w ? w : 1280u;
    sa.height        = h ? h : 720u;
    sa.async_workers = 2u;
    uint32_t dw = w, dh = h;
    disp_resolve_dims_and_title(hwnd, &dw, &dh, sa.window_title, sizeof(sa.window_title));
    (void)p_start(&sa);
}

/* ---- Public Opaque Display Bridge Lifecycle ---- */

d3d12_pe_disp_t *d3d12_pe_display_create(HWND hwnd_or_null, uint32_t w, uint32_t h) {
    d3d12_pe_disp_t *d = (d3d12_pe_disp_t *)bs_wine_patron_calloc(1u, sizeof(*d));
    if (!d) return NULL;

    d->headless = disp_is_headless_env();
    d->width    = w ? w : 1280u;
    d->height   = h ? h : 720u;

    HWND hwnd = hwnd_or_null ? hwnd_or_null : disp_find_process_hwnd(w, h);

    HMODULE h_ing = GetModuleHandleA("bs_forge_ingress.dll");
    if (!h_ing) h_ing = LoadLibraryA("bs_forge_ingress.dll");
    if (!h_ing) return d;

    if (!d->headless) {
        disp_upgrade_ingress_windowed(h_ing, hwnd, d->width, d->height);
    }
    d->p_dispatch = (bs_wpb_c2_dispatch_fn_t)(void *)GetProcAddress(h_ing, "bs_c2_dispatch");
    if (!d->p_dispatch) return d;

    if (hwnd) {
        disp_attach_hwnd(d, hwnd);
    } else {
        d->logged_no_hwnd = 1;
        d3d12_pe_log_stub("d3d12_pe_display_create(no HWND)");
    }
    return d;
}

void d3d12_pe_display_resize(d3d12_pe_disp_t *d, uint32_t w, uint32_t h) {
    if (!d) return;
    if (w > 0u) d->width  = w;
    if (h > 0u) d->height = h;
    if (!d->p_dispatch) return;
    if (!d->attached) {
        HWND hwnd = disp_find_process_hwnd(d->width, d->height);
        if (hwnd) disp_attach_hwnd(d, hwnd);
        return;
    }
    pe_disp_arg_swapchain_t sc;
    sc.width  = d->width;
    sc.height = d->height;
    (void)d->p_dispatch(PE_DISP_OP_SWAPCHAIN, &sc);
}

void d3d12_pe_display_present(d3d12_pe_disp_t *d) {
    if (!d || !d->p_dispatch) return;
    if (!d->attached) {
        HWND hwnd = disp_find_process_hwnd(d->width, d->height);
        if (!hwnd) return;
        disp_attach_hwnd(d, hwnd);
    }
    pe_disp_arg_present_t pa;
    pa.sdl_relative = d->p_sdl_rel ? (uint32_t)d->p_sdl_rel() : BS_DISPLAY_SDL_REL_UNKNOWN;
    pa.reserved     = 0u;
    (void)d->p_dispatch(PE_DISP_OP_PRESENT, &pa);
}

void d3d12_pe_display_destroy(d3d12_pe_disp_t *d) {
    if (!d) return;
    (void)InterlockedExchange(&d->stop, 1);
    if (d->wait_thread) {
        if (d->p_dispatch) (void)d->p_dispatch(PE_DISP_OP_WAKE, NULL);
        DWORD wr = WaitForSingleObject(d->wait_thread, 2000u);
        CloseHandle(d->wait_thread);
        d->wait_thread = NULL;
        if (wr != WAIT_OBJECT_0) return;
    }
    bs_wine_patron_free(d);
}
