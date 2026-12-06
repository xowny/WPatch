// WPatch - PE parsing and IAT hooking.
//
// Hooks are installed by name, never by a blind offset: the import table of the
// host executable is walked, the named function is located, and the slot address
// that falls out of that walk is then required to equal the RVA that static
// analysis of the shipped executable established. If those two disagree, the
// slot is refused. A game update that moves the import table therefore produces a
// loud failure instead of a hook on an unrelated function.
#include "wpatch.h"

// MSVC SEH is an extension clang supports on the msvc target but warns about.
// This file gained a barrier when wp_host_file_version started parsing an
// on-disk structure out of the host image; the other barrier-bearing files carry
// this same suppression (see selftest.cpp and hooks.cpp).
#pragma clang diagnostic ignored "-Wlanguage-extension-token"

static u16 rd16(const u8* p) { return (u16)((u16)p[0] | ((u16)p[1] << 8)); }
static u32 rd32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static u64 rd64(const u8* p) { return (u64)rd32(p) | ((u64)rd32(p + 4) << 32); }

u8* wp_host_base(void) { return (u8*)GetModuleHandleA(WP_NULL); }

// ------------------------------------------------------------- module range
BOOL wp_module_range(const char* module, u8** base, usize* size) {
    if (base) *base = WP_NULL;
    if (size) *size = 0;
    HMODULE h = GetModuleHandleA(module);
    if (!h) return WP_FALSE;
    const u8* b = (const u8*)h;
    if (rd16(b) != 0x5A4D) return WP_FALSE;              // 'MZ'
    u32 lfanew = rd32(b + 0x3C);
    const u8* nt = b + lfanew;
    if (rd32(nt) != 0x00004550) return WP_FALSE;         // 'PE\0\0'
    const u8* opt = nt + 24;
    if (rd16(opt) != 0x020B) return WP_FALSE;            // PE32+
    u32 image_size = rd32(opt + 56);
    if (base) *base = (u8*)b;
    if (size) *size = (usize)image_size;
    return WP_TRUE;
}

// --------------------------------------------------------------- IAT lookup
// Returns the address of the IAT slot for `func` imported from `module` by the
// host executable. When expected_rva is non-zero the resolved slot must sit at
// exactly that RVA, otherwise WP_NULL is returned and the caller reports failure.
void** wp_find_iat_slot(const char* module, const char* func, u32 expected_rva) {
    u8* host = wp_host_base();
    if (!host || !module || !func) return WP_NULL;
    if (rd16(host) != 0x5A4D) return WP_NULL;
    u32 lfanew = rd32(host + 0x3C);
    u8* nt = host + lfanew;
    if (rd32(nt) != 0x00004550) return WP_NULL;

    u16 size_opt = rd16(nt + 20);
    u8* opt = nt + 24;
    if (rd16(opt) != 0x020B) return WP_NULL;
    if (size_opt < 120) return WP_NULL;

    u8* dd = opt + 112;                                   // PE32+ data directories
    u32 import_rva = rd32(dd + 8);
    u32 import_size = rd32(dd + 12);
    if (!import_rva || import_size < 20) return WP_NULL;

    u8* desc = host + import_rva;
    u32 limit = import_size / 20;
    for (u32 d = 0; d < limit; ++d, desc += 20) {
        u32 name_rva = rd32(desc + 12);
        u32 first_thunk = rd32(desc + 16);
        if (!name_rva && !first_thunk) break;             // terminator
        if (!name_rva || !first_thunk) continue;
        const char* mod_name = (const char*)(host + name_rva);
        if (!wp_streq_ci(mod_name, module)) continue;

        u32 ilt_rva = rd32(desc + 0);
        u32 walk_rva = ilt_rva ? ilt_rva : first_thunk;
        for (u32 i = 0;; ++i) {
            u64 thunk = rd64(host + walk_rva + (usize)i * 8);
            if (!thunk) break;
            if (thunk & 0x8000000000000000ull) continue;  // imported by ordinal
            // A bound executable can leave absolute addresses in the table when
            // the ILT is absent. Those are not name RVAs; skip them rather than
            // dereferencing a wild pointer.
            if (thunk > 0xFFFFFFFFull) continue;
            const char* fname = (const char*)(host + (u32)thunk + 2);  // skip hint
            if (!wp_streq_ci(fname, func)) continue;

            void** slot = (void**)(host + first_thunk + (usize)i * 8);
            if (expected_rva) {
                u32 got = (u32)((u8*)slot - host);
                if (got != expected_rva) return WP_NULL;   // moved: refuse to hook
            }
            return slot;
        }
        return WP_NULL;                                    // module found, name absent
    }
    return WP_NULL;
}

void* wp_iat_read(void** slot) {
    return slot ? *slot : WP_NULL;
}

void* wp_iat_write(void** slot, void* replacement) {
    if (!slot) return WP_NULL;
    DWORD old = 0;
    if (!VirtualProtect(slot, sizeof(void*), WP_PAGE_READWRITE, &old)) return WP_NULL;
    void* prev = *slot;
    *slot = replacement;
    DWORD tmp = 0;
    VirtualProtect(slot, sizeof(void*), old, &tmp);
    return prev;
}

// --------------------------------------------------------------- host paths
// Directory holding the host executable, with no trailing separator.
BOOL wp_host_dir(char* out, usize cap) {
    if (!out || cap < 8) return WP_FALSE;
    DWORD n = GetModuleFileNameA(WP_NULL, out, (DWORD)cap);
    if (n == 0 || n >= cap) { out[0] = 0; return WP_FALSE; }
    out[n] = 0;
    i32 cut = -1;
    for (i32 i = (i32)n - 1; i >= 0; --i) {
        if (out[i] == '\\' || out[i] == '/') { cut = i; break; }
    }
    if (cut < 0) { out[0] = 0; return WP_FALSE; }
    out[cut] = 0;
    return WP_TRUE;
}

BOOL wp_join_path(char* out, usize cap, const char* dir, const char* leaf) {
    if (!out || !dir || !leaf) return WP_FALSE;
    usize need = wp_strlen(dir) + 1 + wp_strlen(leaf) + 1;
    if (need > cap) return WP_FALSE;
    usize i = 0;
    for (usize k = 0; dir[k]; ++k) out[i++] = dir[k];
    out[i++] = '\\';
    for (usize k = 0; leaf[k]; ++k) out[i++] = leaf[k];
    out[i] = 0;
    return WP_TRUE;
}

// ------------------------------------------------------------ host identity
// Cheap, instant identity of the host executable: the PE timestamp, the image
// checksum and the image size together change on any rebuild, so a mismatch
// catches a game update without hashing 60 MB on every launch. The full sha256 is
// available separately and is only computed when diagnostics are on.
struct WpHostIdentity {
    u32 size;
    u32 timestamp;
    u32 checksum;
    u32 image_size;
};

static BOOL read_host_identity(const u8* base, WpHostIdentity* id) {
    if (!base || !id) return WP_FALSE;
    if (rd16(base) != 0x5A4D) return WP_FALSE;
    u32 lfanew = rd32(base + 0x3C);
    const u8* nt = base + lfanew;
    if (rd32(nt) != 0x00004550) return WP_FALSE;
    id->timestamp  = rd32(nt + 8);
    id->checksum   = rd32(nt + 88);
    const u8* opt  = nt + 24;
    id->image_size = rd32(opt + 56);
    id->size       = id->image_size;
    return WP_TRUE;
}

BOOL wp_host_identity(u32* timestamp, u32* checksum, u32* image_size) {
    WpHostIdentity id;
    id.size = 0; id.timestamp = 0; id.checksum = 0; id.image_size = 0;
    if (!read_host_identity(wp_host_base(), &id)) return WP_FALSE;
    if (timestamp)  *timestamp  = id.timestamp;
    if (checksum)   *checksum   = id.checksum;
    if (image_size) *image_size = id.image_size;
    return WP_TRUE;
}

// Our own image, found by address rather than by name. Looking it up by file name
// would break the moment someone renamed WPatch.asi, and would not work at all in
// the selftest host; finding it from one of our own function addresses works in
// both and needs no handle plumbed through DllMain.
// GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS 0x4 | UNCHANGED_REFCOUNT 0x2 - the
// second flag matters: without it this takes a reference the loader would then
// expect to be released, on every call.
BOOL wp_self_identity(u32* timestamp, u32* checksum, u32* image_size) {
    HMODULE self = WP_NULL;
    if (!GetModuleHandleExA(0x00000004u | 0x00000002u,
                            (LPCSTR)(const void*)&wp_self_identity, &self) || !self) {
        return WP_FALSE;
    }
    WpHostIdentity id;
    id.size = 0; id.timestamp = 0; id.checksum = 0; id.image_size = 0;
    if (!read_host_identity((const u8*)self, &id)) return WP_FALSE;
    if (timestamp)  *timestamp  = id.timestamp;
    if (checksum)   *checksum   = id.checksum;
    if (image_size) *image_size = id.image_size;
    return WP_TRUE;
}

// ------------------------------------------------------- host file version
// The version the GAME declares about itself, read out of its own RT_VERSION
// resource.
//
// Why this is not part of wp_host_identity: the timestamp/checksum/size triple
// identifies a build exactly, but none of the three is a version a person can
// compare against a patch note, and the startup log is expected to name the game
// version alongside the mod version and the applied patches. The shipped exe
// carries a real version resource, read from the file with pefile before this was
// written: FileDescription "WWE 2K23", FileVersion "1.0.0.0", ProductName
// "WWE 2K23", CompanyName "2K Sports".
//
// Only dwFileVersionMS/dwFileVersionLS from VS_FIXEDFILEINFO are used. The
// StringFileInfo tree - the part that holds the "FileVersion" STRING - is
// deliberately NOT walked, even though it looks like the obvious source: reaching
// it means descending four more nested structures and honouring each one's
// padding rule, to recover the same four numbers that sit at fixed offsets in the
// fixed-info block already reached. Fewer structures to get wrong, and the string
// and the dwords cannot disagree because only one of them is read.
//
// Everything below parses memory whose contents we do not control, so every walk
// is bounded by an explicit count and every read happens inside one barrier. A
// malformed resource must put "unknown" in the log, never fault the loader.

// One level of the resource tree, by numeric id. Entries are 8 bytes; the high
// bit of the offset means "this points at another directory" rather than at a
// data entry.
static const u8* wp_res_by_id(const u8* root, const u8* dir, u32 want_id) {
    u32 n = (u32)rd16(dir + 12) + (u32)rd16(dir + 14);
    if (n > 8192u) n = 8192u;              // a corrupt count cannot make this loop
    const u8* e = dir + 16;
    for (u32 i = 0; i < n; ++i, e += 8) {
        u32 id = rd32(e);
        if (id & 0x80000000u) continue;    // a named entry, not a numeric id
        if (id != want_id) continue;
        u32 off = rd32(e + 4);
        if (!(off & 0x80000000u)) continue;  // a leaf where a directory was expected
        return root + (off & 0x7FFFFFFFu);
    }
    return WP_NULL;
}

// The first entry of a directory, whether it leads to a directory or to a leaf.
static BOOL wp_res_first(const u8* dir, u32* out_off, i32* out_is_dir) {
    if (!dir || !out_off || !out_is_dir) return WP_FALSE;
    u32 n = (u32)rd16(dir + 12) + (u32)rd16(dir + 14);
    if (n == 0) return WP_FALSE;
    u32 off = rd32(dir + 16 + 4);
    *out_off = off & 0x7FFFFFFFu;
    *out_is_dir = (off & 0x80000000u) ? 1 : 0;
    return WP_TRUE;
}

// The walk itself. Bounded at every step; returns WP_FALSE rather than guessing.
static BOOL wp_parse_host_version(const u8* base, u32* ms, u32* ls) {
    if (!base || !ms || !ls) return WP_FALSE;
    if (rd16(base) != 0x5A4D) return WP_FALSE;                  // 'MZ'
    const u8* nt = base + rd32(base + 0x3C);
    if (rd32(nt) != 0x00004550) return WP_FALSE;                // 'PE\0\0'
    const u8* opt = nt + 24;
    if (rd16(opt) != 0x020B) return WP_FALSE;                   // PE32+ only
    const u8* dd = opt + 112;                                   // data directories
    u32 res_rva = rd32(dd + 8 * 2);                             // index 2
    u32 res_size = rd32(dd + 8 * 2 + 4);
    if (!res_rva || res_size < 16) return WP_FALSE;

    // Directory RVA == offset from the module base in a mapped image, which is
    // what makes this walkable without a section table.
    const u8* root = base + res_rva;

    // RT_VERSION = 16 -> a language directory -> a language directory -> leaf.
    const u8* l2 = wp_res_by_id(root, root, 16u);
    if (!l2) return WP_FALSE;
    u32 off = 0;
    i32 is_dir = 0;
    if (!wp_res_first(l2, &off, &is_dir) || !is_dir) return WP_FALSE;
    const u8* l3 = root + off;
    if (!wp_res_first(l3, &off, &is_dir) || is_dir) return WP_FALSE;

    const u8* data = root + off;                                // IMAGE_RESOURCE_DATA_ENTRY
    u32 data_rva = rd32(data + 0);
    u32 data_size = rd32(data + 4);
    if (!data_rva || data_size < 40) return WP_FALSE;

    const u8* vi = base + data_rva;                             // VS_VERSIONINFO
    u32 wlen = rd16(vi + 0);
    // wLength has to bound the whole block: the fixed-info offset below is derived
    // from the key length, and a wLength that does not contain it means the
    // resource is not what it claims to be.
    if (wlen < 40u) return WP_FALSE;

    // szKey is UTF-16 "VS_VERSION_INFO", null terminated, then padded to 4 bytes.
    u32 p = 6;
    u32 guard = 0;
    while (guard < 512u) {
        u16 c = rd16(vi + p);
        p += 2;
        ++guard;
        if (c == 0) break;
    }
    if (guard >= 512u) return WP_FALSE;                         // no terminator
    p = (p + 3u) & ~3u;
    if (p + 20u > wlen) return WP_FALSE;

    const u8* fi = vi + p;                                      // VS_FIXEDFILEINFO
    if (rd32(fi + 0) != 0xFEEF04BDu) return WP_FALSE;           // dwSignature
    *ms = rd32(fi + 8);                                         // dwFileVersionMS
    *ls = rd32(fi + 12);                                        // dwFileVersionLS
    return (*ms || *ls) ? WP_TRUE : WP_FALSE;
}

// a.b.c.d out of the two dwords, most significant first. Pure, so the selftest
// drives it directly; every write is bounded by `cap`, and the result is always
// terminated even when the buffer cannot hold the whole thing.
void wp_format_version(u32 ms, u32 ls, char* out, usize cap) {
    if (!out || cap == 0) return;
    const u32 parts[4] = { (ms >> 16) & 0xFFFFu, ms & 0xFFFFu,
                           (ls >> 16) & 0xFFFFu, ls & 0xFFFFu };
    usize i = 0;
    for (u32 p = 0; p < 4; ++p) {
        char tmp[6];
        u32 n = 0;
        u32 v = parts[p];
        if (v == 0) tmp[n++] = '0';
        while (v > 0 && n < 6) { tmp[n++] = (char)('0' + (v % 10u)); v /= 10u; }
        if (p != 0 && i + 1 < cap) out[i++] = '.';
        while (n > 0) {
            if (i + 1 >= cap) break;
            out[i++] = tmp[--n];
        }
    }
    out[i] = 0;
}

BOOL wp_host_file_version(char* out, usize cap) {
    if (!out || cap == 0) return WP_FALSE;
    out[0] = 0;
    u32 ms = 0, ls = 0;
    BOOL ok = WP_FALSE;
    WP_BARRIER_BEGIN
        ok = wp_parse_host_version(wp_host_base(), &ms, &ls);
        if (!ok) {
            // The call that keeps the handler real on every path, exactly as in
            // wp_patch_bytes; and the line a log reader needs when the resource
            // is missing, so "unknown" is never silent.
            wp_logf("verinfo: the host image has no RT_VERSION resource this "
                    "parser can read - the game version will be logged as unknown");
        }
    WP_BARRIER_END
    if (!ok) return WP_FALSE;
    wp_format_version(ms, ls, out, cap);
    return WP_TRUE;
}
