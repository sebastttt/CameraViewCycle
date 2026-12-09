// CameraViewCycle.asi - GTA V-style single-key camera view cycling for GTA VI (Xbox Series 1.0.2.1).
// Hotkey: V cycles Close -> Medium -> Far -> First Person -> Close (both on foot and in vehicles).

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>

// Build 1.0.2.1 constants (verified against game_scarlett_master.exe)
#define BUILD_STAMP              0x6AF783D4u
#define BUILD_IMAGE_SIZE         0x0B06D000u

#define RVA_HOOK_CALL            0x042242BAull
#define RVA_HOOK_TARGET          0x020B9640ull
#define RVA_COMP_VTABLE          0x065B7D70ull
#define RVA_IS_DIST_ALLOWED      0x0045F510ull
#define RVA_SAVE_CTX_MODE        0x04224960ull

#define RVA_UI_FRONTEND_ACTIVE   0x09848C01ull
#define RVA_USER_PAUSE           0x0ABBE2E0ull
#define RVA_MENU_PAUSE           0x0ABBE2E1ull
#define RVA_SYS_PAUSE            0x07446278ull
#define RVA_LOCAL_PLAYER         0x0AB56E38ull

#define RVA_ALLOW_CLOSE          0x0A945100ull
#define RVA_ALLOW_MED            0x0A945101ull
#define RVA_ALLOW_FAR            0x0A945102ull

#define VK_KEY_V                 0x56

typedef void (*CameraHookFn)(uint64_t comp, uint64_t ped);
typedef uint8_t (*IsDistAllowedFn)(uint64_t comp, uint32_t dist);
typedef void (*SaveCtxModeFn)(uint64_t comp, uint32_t mode_enum);
typedef void* (*GetGameBaseFn)(void);

static volatile LONG g_started = 0;
static volatile LONG g_stop_thread = 0;
static volatile LONG g_cycle_pending = 0;
static volatile LONG g_first_frame_logged = 0;

static uint64_t g_base = 0;
static CameraHookFn g_orig = NULL;
static IsDistAllowedFn g_is_dist_allowed = NULL;
static SaveCtxModeFn g_save_ctx_mode = NULL;
static uint8_t* g_stub = NULL;
static int32_t g_orig_rel = 0;
static bool g_patched = false;
static HMODULE g_self = NULL;

// Camera state (accessed on camera thread after hook install; g_last_comp read at detach)
static volatile uint64_t g_last_comp = 0;
static volatile LONG g_fp_active = 0;
static int32_t g_saved_req = -1;
static uint32_t g_target_tp_dist = 0;
static int g_restoring_tp = 0;
static int g_restore_frames = 0;

static void write_log(const char* msg) {
    wchar_t path[MAX_PATH];
    DWORD n = GetModuleFileNameW(g_self, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH - 20) return;
    wchar_t* slash = path + n;
    while (slash > path && *slash != L'\\' && *slash != L'/') --slash;
    if (*slash == L'\\' || *slash == L'/') ++slash;
    lstrcpyW(slash, L"CameraViewCycle.log");

    HANDLE h = CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    char buf[512];
    int len = wsprintfA(buf, "[%02u:%02u:%02u] %s\r\n", st.wHour, st.wMinute, st.wSecond, msg);
    if (len > 0) {
        DWORD written = 0;
        WriteFile(h, buf, (DWORD)len, &written, NULL);
    }
    CloseHandle(h);
}

static inline bool ptr_ok(uint64_t at) {
    return at >= 0x10000ull && (at >> 47) == 0 && (at & 3ull) == 0;
}

static inline uint8_t rd_u8(uint64_t addr) {
    return *(const volatile uint8_t*)(uintptr_t)addr;
}

static inline void wr_u8(uint64_t addr, uint8_t v) {
    *(volatile uint8_t*)(uintptr_t)addr = v;
}

static inline uint16_t rd_u16(uint64_t addr) {
    uint16_t v;
    memcpy(&v, (const void*)(uintptr_t)addr, sizeof(v));
    return v;
}

static inline uint32_t rd_u32(uint64_t addr) {
    uint32_t v;
    memcpy(&v, (const void*)(uintptr_t)addr, sizeof(v));
    return v;
}

static inline void wr_u32(uint64_t addr, uint32_t v) {
    *(volatile uint32_t*)(uintptr_t)addr = v;
}

static inline uint64_t rd_u64(uint64_t addr) {
    uint64_t v;
    memcpy(&v, (const void*)(uintptr_t)addr, sizeof(v));
    return v;
}

static bool in_play(uint64_t base) {
    if (rd_u8(base + RVA_UI_FRONTEND_ACTIVE) != 0) return false;
    if (rd_u8(base + RVA_USER_PAUSE) != 0) return false;
    if (rd_u8(base + RVA_MENU_PAUSE) != 0) return false;
    if (rd_u8(base + RVA_SYS_PAUSE) != 0) return false;
    return rd_u64(base + RVA_LOCAL_PLAYER) != 0;
}

static void persist_tp_distance(uint64_t comp, uint32_t dist) {
    uint32_t mode_enum = dist + 1u; // 1=Close, 2=Medium, 3=Far
    if (rd_u8(comp + 0xE8) != 0) {
        g_save_ctx_mode(comp, mode_enum);
    } else {
        for (uint32_t i = 0; i < 5; ++i) {
            wr_u32(comp + 0xBC + (uint64_t)i * 4ull, mode_enum);
        }
    }
}

static void hook_camera_view(uint64_t comp, uint64_t ped) {
    g_orig(comp, ped);

    if (g_base == 0 || !ptr_ok(comp)) return;
    if (rd_u64(comp) != g_base + RVA_COMP_VTABLE) return;
    if (!in_play(g_base)) return;

    g_last_comp = comp;

    if (InterlockedCompareExchange(&g_first_frame_logged, 1, 0) == 0) {
        char buf[192];
        wsprintfA(buf, "first camera frame seen: mode=%u, dist=%u, allow=(%u,%u,%u)",
                  rd_u32(comp + 0x98),
                  rd_u32(comp + 0xAC),
                  (unsigned)rd_u8(g_base + RVA_ALLOW_CLOSE),
                  (unsigned)rd_u8(g_base + RVA_ALLOW_MED),
                  (unsigned)rd_u8(g_base + RVA_ALLOW_FAR));
        write_log(buf);
    }

    if (InterlockedExchange(&g_cycle_pending, 0) != 0) {
        int cur = 0;
        if (rd_u32(comp + 0x98) == 2u || InterlockedCompareExchange(&g_fp_active, 0, 0) != 0) {
            cur = 3;
        } else {
            uint32_t dist = rd_u32(comp + 0xAC);
            cur = (dist <= 2u) ? (int)dist : 2;
        }

        int next = (cur + 1) % 4;
        for (int tries = 0; tries < 4; ++tries) {
            if (next == 3) break;
            if (g_is_dist_allowed(comp, (uint32_t)next) != 0) break;
            next = (next + 1) % 4;
        }

        if (next == 3) {
            if (InterlockedCompareExchange(&g_fp_active, 0, 0) == 0) {
                int32_t req = (int32_t)rd_u32(comp + 0xA8);
                g_saved_req = (req == 2) ? -1 : req;
            }
            InterlockedExchange(&g_fp_active, 1);
            g_restoring_tp = 0;
            wr_u8(comp + 0xD3, 0);
            wr_u8(comp + 0xDE, 0);
            wr_u32(comp + 0xA8, 2u);
            write_log("V pressed: view -> First Person");
        } else {
            bool was_fp = (InterlockedCompareExchange(&g_fp_active, 0, 0) != 0 || rd_u32(comp + 0x98) == 2u);
            InterlockedExchange(&g_fp_active, 0);
            g_target_tp_dist = (uint32_t)next;
            wr_u8(comp + 0xD9, 0);
            wr_u32(comp + 0xAC, g_target_tp_dist);
            persist_tp_distance(comp, g_target_tp_dist);
            if (was_fp) {
                wr_u32(comp + 0xA8, 0u);
                g_restoring_tp = 1;
                g_restore_frames = 120;
            }
            if (g_target_tp_dist == 0u) {
                write_log("V pressed: view -> Close (dichtbij)");
            } else if (g_target_tp_dist == 1u) {
                write_log("V pressed: view -> Medium (middel)");
            } else {
                write_log("V pressed: view -> Far (ver)");
            }
        }
    }

    if (InterlockedCompareExchange(&g_fp_active, 0, 0) != 0) {
        wr_u8(comp + 0xD3, 0);
        wr_u8(comp + 0xDE, 0);
        wr_u32(comp + 0xA8, 2u);
    } else if (g_restoring_tp != 0) {
        wr_u8(comp + 0xD9, 0);
        wr_u32(comp + 0xAC, g_target_tp_dist);
        if (rd_u32(comp + 0x98) != 2u || --g_restore_frames <= 0) {
            if ((int32_t)rd_u32(comp + 0xA8) == 0) {
                wr_u32(comp + 0xA8, (uint32_t)g_saved_req);
            }
            g_restoring_tp = 0;
        }
    }
}

static bool is_valid_build_image(uint64_t base) {
    if (!base) return false;
    if (rd_u16(base) != 0x5A4Du) return false; // "MZ"
    uint32_t pe = rd_u32(base + 0x3C);
    if (pe < 0x40 || pe > 0x1000) return false;
    if (rd_u32(base + pe) != 0x00004550u) return false; // "PE\0\0"
    uint32_t stamp = rd_u32(base + pe + 8);
    uint32_t img_size = rd_u32(base + pe + 0x18 + 0x38);
    return (stamp == BUILD_STAMP && img_size == BUILD_IMAGE_SIZE);
}

static uint64_t find_game_base(void) {
    HMODULE vh = GetModuleHandleW(L"ViceHook.dll");
    if (vh) {
        GetGameBaseFn fn = (GetGameBaseFn)(void*)GetProcAddress(vh, "getGameBase");
        if (fn) {
            uint64_t b = (uint64_t)(uintptr_t)fn();
            if (is_valid_build_image(b)) return b;
        }
    }
    HMODULE mods[512];
    DWORD needed = 0;
    if (EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &needed)) {
        DWORD count = needed / sizeof(HMODULE);
        if (count > 512) count = 512;
        for (DWORD i = 0; i < count; ++i) {
            uint64_t b = (uint64_t)(uintptr_t)mods[i];
            if (is_valid_build_image(b)) return b;
        }
    }
    return 0;
}

static uint8_t* alloc_near(uint64_t at) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    uint64_t gran = si.dwAllocationGranularity ? (uint64_t)si.dwAllocationGranularity : 0x10000ull;
    uint64_t lo = (at > 0x7FF00000ull) ? (at - 0x7FF00000ull) : gran;
    uint64_t hi = at + 0x7FF00000ull;

    for (uint64_t d = gran; d < 0x7FF00000ull; d += gran) {
        for (int sgn = 0; sgn < 2; ++sgn) {
            uint64_t a = sgn ? ((at + d) & ~(gran - 1)) : ((at - d) & ~(gran - 1));
            if (a < lo || a > hi) continue;
            MEMORY_BASIC_INFORMATION mi;
            if (!VirtualQuery((LPCVOID)(uintptr_t)a, &mi, sizeof(mi)) || mi.State != MEM_FREE) continue;
            void* p = VirtualAlloc((LPVOID)(uintptr_t)a, 0x1000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
            if (p) return (uint8_t*)p;
        }
    }
    return NULL;
}

static bool write_rel32(uint64_t call_site, int32_t rel) {
    void* at = (void*)(uintptr_t)(call_site + 1);
    DWORD old = 0;
    if (!VirtualProtect(at, 4, PAGE_EXECUTE_READWRITE, &old)) return false;
    *(volatile int32_t*)at = rel;
    DWORD tmp = 0;
    VirtualProtect(at, 4, old, &tmp);
    FlushInstructionCache(GetCurrentProcess(), at, 4);
    return true;
}

static bool install_hook(uint64_t base) {
    static const uint8_t expected_call[11] = {
        0x48, 0x89, 0xF1, 0x48, 0x89, 0xFA, 0xE8, 0x81, 0x53, 0xE9, 0xFD
    };
    static const uint8_t expected_target[7] = {
        0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0xC6
    };

    if (memcmp((const void*)(uintptr_t)(base + RVA_HOOK_CALL - 6), expected_call, sizeof(expected_call)) != 0) {
        write_log("abort: bytes at camera view call site do not match build 1.0.2.1 (already hooked?)");
        return false;
    }
    if (memcmp((const void*)(uintptr_t)(base + RVA_HOOK_TARGET), expected_target, sizeof(expected_target)) != 0) {
        write_log("abort: bytes at camera view target do not match build 1.0.2.1");
        return false;
    }

    g_stub = alloc_near(base + RVA_HOOK_CALL);
    if (!g_stub) {
        write_log("abort: failed to allocate near trampoline page");
        return false;
    }

    // jmp qword ptr [rip+0]; dq &hook_camera_view
    static const uint8_t jmp_code[6] = { 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
    uint64_t detour = (uint64_t)(uintptr_t)&hook_camera_view;
    memcpy(g_stub, jmp_code, sizeof(jmp_code));
    memcpy(g_stub + sizeof(jmp_code), &detour, sizeof(detour));
    FlushInstructionCache(GetCurrentProcess(), g_stub, 16);

    int64_t rel = (int64_t)(uint64_t)(uintptr_t)g_stub - (int64_t)(base + RVA_HOOK_CALL + 5);
    if (rel < INT32_MIN || rel > INT32_MAX) {
        write_log("abort: trampoline out of rel32 range");
        return false;
    }

    g_base = base;
    g_orig = (CameraHookFn)(uintptr_t)(base + RVA_HOOK_TARGET);
    g_is_dist_allowed = (IsDistAllowedFn)(uintptr_t)(base + RVA_IS_DIST_ALLOWED);
    g_save_ctx_mode = (SaveCtxModeFn)(uintptr_t)(base + RVA_SAVE_CTX_MODE);
    g_orig_rel = (int32_t)rd_u32(base + RVA_HOOK_CALL + 1);

    if (!write_rel32(base + RVA_HOOK_CALL, (int32_t)rel)) {
        write_log("abort: VirtualProtect failed on call site");
        return false;
    }

    g_patched = true;
    write_log("hook installed: press V to cycle Close -> Medium -> Far -> First Person");
    return true;
}

static bool is_game_foreground(void) {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId();
}

static DWORD WINAPI worker_thread(LPVOID param) {
    (void)param;
    write_log("CameraViewCycle loaded; waiting for GTA VI 1.0.2.1 image...");

    uint64_t base = 0;
    for (int i = 0; i < 1200 && InterlockedCompareExchange(&g_stop_thread, 0, 0) == 0; ++i) {
        base = find_game_base();
        if (base != 0) break;
        Sleep(100);
    }

    if (!base) {
        write_log("timed out waiting for GTA VI 1.0.2.1 image");
        return 0;
    }

    if (!install_hook(base)) {
        return 0;
    }

    bool was_down = false;
    ULONGLONG last_trigger = 0;
    while (InterlockedCompareExchange(&g_stop_thread, 0, 0) == 0) {
        bool down = (GetAsyncKeyState(VK_KEY_V) & 0x8000) != 0;
        if (down && !was_down) {
            bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
            bool alt = (GetAsyncKeyState(VK_MENU) & 0x8000) != 0;
            ULONGLONG now = GetTickCount64();
            if (!ctrl && !alt && (now - last_trigger) >= 120ull && is_game_foreground() && in_play(g_base)) {
                last_trigger = now;
                InterlockedExchange(&g_cycle_pending, 1);
            }
        }
        was_down = down;
        Sleep(25);
    }
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID reserved) {
    (void)reserved;
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = hinst;
        DisableThreadLibraryCalls(hinst);
        if (InterlockedCompareExchange(&g_started, 1, 0) == 0) {
            HANDLE t = CreateThread(NULL, 0, worker_thread, NULL, 0, NULL);
            if (t) CloseHandle(t);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        InterlockedExchange(&g_stop_thread, 1);
        uint64_t comp = g_last_comp;
        if (InterlockedCompareExchange(&g_fp_active, 0, 0) != 0 &&
            g_base != 0 && ptr_ok(comp) && rd_u64(comp) == g_base + RVA_COMP_VTABLE) {
            wr_u32(comp + 0xA8, 0u);
        }
        if (g_patched && g_base != 0) {
            write_rel32(g_base + RVA_HOOK_CALL, g_orig_rel);
            g_patched = false;
        }
    }
    return TRUE;
}
