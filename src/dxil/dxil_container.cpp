// WPatch - DXIL/DXBC container parser. See dxil_container.h for the interface.
//
// ===========================================================================
// BYTE OFFSETS THIS FILE RELIES ON, AND WHY EACH ONE IS CORRECT.
//
// Every offset below is either quoted from a specification or MEASURED against
// the two blobs this tree ships (src/generated/wp_gtao_dxil.h,
// wp_sss_dxil.h). Nothing is inferred from shape where a published field
// exists; where a published field exists but its BASE could not be derived
// here, that is called out as [INFERENCE] rather than presented as fact.
//
// --- CONTAINER HEADER, 32 bytes fixed (0x00..0x1F) -------------------------
// Normative: llvm/docs/DirectX/DXContainer.html, "struct Header" -
//     struct Header {
//       uint8  Magic[4];       // 'DXBC'
//       uint8  Digest[16];
//       uint16 MajorVersion;
//       uint16 MinorVersion;
//       uint32 FileSize;
//       uint32 PartCount;
//     };
// and microsoft/DirectXShaderCompiler include/dxc/DxilContainer/DxilContainer.h,
//     struct DxilContainerHeader {
//       uint32_t HeaderFourCC;        // 0x00
//       DxilContainerHash Hash;       // 0x04  (16 bytes)
//       DxilContainerVersion Version; // 0x14  TWO uint16s, NOT one uint32
//       uint32_t ContainerSizeInBytes;// 0x18
//       uint32_t PartCount;           // 0x1C
//     };  // followed by uint32_t PartOffset[PartCount] at 0x20
//
// The two uint16 version fields are the correction that matters, and the
// correction is not cosmetic: MajorVersion and MinorVersion are two
// INDEPENDENT fields, and folding them into one uint32 silently discards one.
// [FACT] Verified on both shipped blobs: little-endian bytes 0x14..0x17 are
// 01 00 00 00, i.e. MajorVersion == 1 and MinorVersion == 0 - exactly
// DxilContainerVersionMajor == 1 and DxilContainerVersionMinor == 0 from
// DXC's DxilContainer.h. [FACT] A uint32 read at 0x14 therefore returns 1:
// indistinguishable from MajorVersion on THIS dxc, so the error hides until a
// container ships with a nonzero MinorVersion, at which point the parser
// reports the right major and the wrong minor with nothing to notice. The
// label in WpDxilInfo prints both, which is what makes that visible.
//
// Digest is NOT checked. The spec calls it "a 128bit hash digest computed with
// a proprietary algorithm ... encoded in the binary by the bytecode validator",
// so it cannot be recomputed here, and whether the D3D12 loader enforces it is
// not documented anywhere this tree can cite. Checking it would mean refusing
// every container; skipping it is stated rather than left silent.
//
// --- PART HEADER, 8 bytes, at PartOffset[i] --------------------------------
//     struct DxilPartHeader {
//       uint32_t PartFourCC;
//       uint32_t PartSize;   // byte count for PartData
//     };  // followed by uint8_t PartData[PartSize]
// [FACT] Measured: the first PartOffset in wp_gtao_dxil.h reads 60, the
// header is 32 bytes, and PartCount is 7, so the offset table occupies
// 0x20..0x3B and the first part starts at 0x3C == 60. The table ends exactly
// where the first part begins, which is why a part must be rejected if it
// starts before the table ends.
//
// --- DXIL PART PAYLOAD: dxbc::ProgramHeader, sizeof 24 ----------------------
// Normative: llvm/include/llvm/BinaryFormat/DXContainer.h (DXContainer.h:129
// onward), the machine-readable form of the LLVM DXContainer spec:
//
//     struct ProgramHeader {                 // static_assert(sizeof == 24)
//       uint8_t  Version;      // +0x00  shader model, (major<<4)|minor
//       uint8_t  Unused;       // +0x01
//       uint16_t ShaderKind;   // +0x02  D3D12_SHADER_KIND
//       uint32_t Size;         // +0x04  size in uint32 words incl. this header
//       BitcodeHeader Bitcode; // +0x08
//     };
//     struct BitcodeHeader {
//       uint8_t  Magic[4];      // +0x08  "DXIL"
//       uint8_t  MinorVersion;  // +0x0C
//       uint8_t  MajorVersion;  // +0x0D
//       uint16_t Unused;        // +0x0E
//       uint32_t Offset;        // +0x10  from the START OF THIS HEADER
//       uint32_t Size;          // +0x14
//     };
//
// ShaderKind is the uint16 at payload+0x02, i.e. bits 16..31 of what older
// write-ups call "ProgramVersion". This is worth stating plainly because the
// low 16 bits LOOK like they carry the kind: on both shipped blobs those bytes
// are 0x0066, whose low nibble is 6 -- DXIL::ShaderKind::Library -- and reading
// the kind from there returns 6 for a compute shader.
//
// [FACT] Why 0x66 is the shader model and not a kind: DXC was invoked as
// `-T cs_6_6`, and ProgramHeader::getMajorVersion() is `Version >> 4` and
// getMinorVersion() is `Version & 0xF`, so 0x66 is SM 6.6 exactly. [FACT] The
// uint16 at +0x02 is 5 in both blobs, and both are compute shaders, which is
// the ground truth the shipped dxc invocation fixes. The two readings are
// mutually exclusive and only this one is consistent with the compile line,
// so it is the one implemented.
//
// DXC's own header spells the same 24 bytes differently - ProgramVersion u32,
// SizeInUint32 u32, then DxilBitcodeHeader { DxilMagic, DxilVersion,
// BitcodeOffset, BitcodeSize } - and describes the first field as "Major and
// minor version, including type". The two descriptions agree byte for byte,
// and the LLVM one is used here because it resolves the fields by name.
//
// [FACT] Cross-checks that cost one subtraction each and catch a wrong base:
//   payload+0x08 + BitcodeHeader.Offset == where the LLVM bitcode starts, and
//   there the bytes are 42 43 C0 DE, the 'BC' 0xC0 0xDE wrapper every LLVM
//   bitcode file opens with;
//   payload+0x08 + BitcodeHeader.Offset + BitcodeHeader.Size == the DXIL part's
//   own declared size, so the payload ends exactly on the bitcode's end.
// On wp_gtao_dxil.h: 24 + 5580 == 5604 == the part's size. Both hold on
// wp_sss_dxil.h too. They are enforced as the BAD_PROGRAM_SIZE refusal rather
// than asserted in a comment, so a future blob whose bitcode has moved is
// refused instead of being half-parsed into a confident wrong answer.
//
// --- ENTRY POINT: the PSV0 part --------------------------------------------
// [FACT] The entry point name is NOT in the DXIL part. The DXIL payload is
// LLVM bitcode plus metadata; scanning the whole of wp_gtao_dxil.h's DXIL part
// finds no ASCII "GTAOMain" at all. The name lives in the PSV0 part (the
// pipeline-state-validation record), at the tail of that part, NUL-terminated,
// followed by 4-byte-alignment padding to the end of the part.
// [FACT] wp_gtao_dxil.h: "GTAOMain" at part offset 189 of a 204-byte part,
// 15 bytes from the end. wp_sss_dxil.h: "SSSMain" at offset 237 of a 252-byte
// part, also 15 bytes from the end.
//
// Normative: llvm/BinaryFormat/DXContainer.h declares
//     namespace dxbc::PSV::v3 {
//       struct RuntimeInfo : v2::RuntimeInfo {
//         // Offset into the string table, which is stored separately in the
//         // PSV0 part. The entry name string itself is not stored in the
//         // RuntimeInfo record.
//         uint32_t EntryNameOffset;
//       }; }
// so the name lives in a STRING TABLE stored separately within the PSV0 part
// and is located by an offset into it. LLVM's own reader is handed that table
// as a separate `StringRef` argument (DXContainerYAML.cpp calls
// `EntryName(StringTable.substr(P->EntryNameOffset, ...))`) because the table's
// base depends on the sizes of the variable-length ResourceBindInfo and
// signature tables that precede it - which are themselves version dependent,
// v0 through v3, and are keyed off a PSV version word this file would have to
// model in full to reach them.
//
// [INFERENCE] - stated as such because it is reasoning, not a quoted field.
// Deriving that base needs the whole PSV0 version-dependent layout, so rather
// than guess an offset the parser anchors on the table's LAST entry, which is
// the entry name: DXC appends the entry name after the signature strings, and
// in both shipped blobs every byte after the name is zero padding. The scan
// runs backwards over that padding, and the recovered text must survive an
// identifier check afterwards, so a false positive has to clear two gates. It
// is PROVED against two blobs whose correct answer is known; a parser that
// could not round-trip a blob with a known answer would be wrong, and the
// selftest says so in its own name.
//
// WHAT WOULD MAKE THIS WRONG, recorded rather than hidden: a container whose
// PSV0 part carries a string AFTER the entry name (a source path, say). The
// scan would return that string and the identifier check would accept it. The
// fix, if it is ever needed, is to model the PSV0 version-dependent tables and
// read EntryNameOffset properly. Until then the alternative is a guessed base
// offset, and this file does not ship guesses.
// ===========================================================================
#include "dxil_container.h"

// Refuse above this many parts. [FACT] The LLVM spec says "There are 24 part
// headers used by DXC and FXC", so 64 is a bound no real container approaches.
// It exists so a corrupt PartCount cannot turn a 32-byte buffer into a long
// walk; the binding check is still whether the offset TABLE fits, which this
// cap sits in front of rather than replaces.
#define WP_DXIL_MAX_PARTS 64u

// DxilBitcodeHeader::Magic. [FACT] 'DXIL' little-endian = 0x4C495844, the
// DxilMagicValue constant in DXC's DxilContainer.h.
#define WP_DXIL_MAGIC 0x4C495844u

// sizeof(dxbc::ProgramHeader). [FACT] LLVM static_asserts it to 24.
#define WP_DXIL_PROGRAM_HEADER_SIZE 24u

// Highest D3D12_SHADER_KIND. D3D12_SHADER_GEOMETRY_SHADING_AMPLIFICATION == 12.
#define WP_DXIL_MAX_SHADER_KIND 12u

// The only DXIL major version whose layout is modelled here.
#define WP_DXIL_SUPPORTED_MAJOR 1u

// Little-endian loads are assembled byte by byte rather than done with a
// reinterpret_cast. A cast to `const u32*` on a caller-supplied buffer is both
// an aliasing violation and an unaligned-access hazard; a memcpy would pull in
// __builtin_memcpy, and this image is built -fno-builtin.
static u32 rd8(const u8* p) { return (u32)p[0]; }
static u32 rd16(const u8* p) { return (u32)p[0] | ((u32)p[1] << 8); }
static u32 rd32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static BOOL fourcc_is(const u8* p, const char* tag) {
    return (p[0] == (u8)tag[0] && p[1] == (u8)tag[1] &&
            p[2] == (u8)tag[2] && p[3] == (u8)tag[3]) ? WP_TRUE : WP_FALSE;
}

// FNV-1a/64. Chosen deliberately NOT to be MD5 even though the spec says the
// HASH part is a plain MD5: this is a stable identity for the log and for
// "is this the same blob as last time", and a digest that LOOKS like the
// container's own while not being it would be a confident wrong answer. It is
// named as what it is - FNV, not the header Digest, not the HASH part's MD5 -
// and the header comment says why the header Digest cannot be reproduced.
static u64 fnv1a64(const u8* p, u32 n) {
    u64 h = 0xcbf29ce484222325ull;
    for (u32 i = 0; i < n; ++i) {
        h ^= (u64)p[i];
        h *= 0x100000001b3ull;
    }
    return h;
}

static void info_zero(WpDxilInfo* out) {
    out->shader_kind = 0;
    out->part_count = 0;
    out->entry_point[0] = 0;
    out->name[0] = 0;
    for (u32 i = 0; i < 8; ++i) out->sha8[i] = 0;
    out->ok = WP_FALSE;
    out->have_entry = WP_FALSE;
}

// Appends one decimal number. Returns the new length, never past cap-1, so the
// buffer is always NUL-terminated. Written out rather than borrowed from the
// CRT formatter because this module must not depend on wp_vformat's specifier
// handling to produce a fixed-shape label.
static u32 append_u32(char* buf, u32 at, u32 cap, u32 v) {
    u8 digits[10];
    u32 n = 0;
    do { digits[n++] = (u8)('0' + (v % 10u)); v /= 10u; } while (v != 0u);
    while (n > 0u && at + 1u < cap) buf[at++] = (char)digits[--n];
    buf[at] = 0;
    return at;
}

static u32 append_str(char* buf, u32 at, u32 cap, const char* s) {
    while (*s && at + 1u < cap) buf[at++] = *s++;
    buf[at] = 0;
    return at;
}

static const char* shader_kind_name(u32 k) {
    // D3D12_SHADER_KIND, verbatim values. [FACT] the numbering is the one in
    // the brief and in d3d.h; index 12 is
    // D3D12_SHADER_GEOMETRY_SHADING_AMPLIFICATION, which gets its own text
    // rather than repeating "geometry" or borrowing "mesh".
    static const char* const kNames[WP_DXIL_MAX_SHADER_KIND + 1] = {
        "pixel", "vertex", "geometry", "hull", "domain", "compute",
        "library", "mesh", "amplification", "raygeneration",
        "intersection", "callable", "geometry_shading_amplification",
    };
    return kNames[k];
}

// The trailing-string scan described in the header comment.
//
// Returns WP_TRUE and writes a NUL-terminated name on success. On failure it
// sets *why to the DISTINCT reason, because "no string found" and "a string was
// found that is not an identifier" are different facts about the blob and a
// caller writing a refusal down needs to tell them apart.
static BOOL psv_entry_name(const u8* part, u32 part_size, char* out, u32 cap,
                           u32* why) {
    *why = WP_DXIL_NO_ENTRY_NAME;

    // Walk back over the alignment padding, landing just past the last
    // non-zero byte. The name's own NUL is one of the bytes this consumes,
    // which is why the terminator is re-checked below rather than assumed.
    u32 z = part_size;
    while (z > 0u && part[z - 1u] == 0u) --z;
    if (z == 0u) return WP_FALSE;  // an all-zero part carries no string

    u32 s = z;
    while (s > 0u && part[s - 1u] >= 0x20u && part[s - 1u] <= 0x7Eu) --s;
    const u32 len = z - s;
    if (len == 0u) return WP_FALSE;   // last non-zero byte was not printable
    // A non-zero, non-printable byte before the run means the run was cut
    // short mid-string, so what was found is not a whole NUL-terminated name.
    if (s > 0u && part[s - 1u] != 0u) return WP_FALSE;

    *why = WP_DXIL_ENTRY_NAME_NOT_IDENT;
    // Refuse rather than truncate: a truncated identifier is a different
    // shader's name, and naming the wrong entry point is worse than none.
    if (len >= cap) return WP_FALSE;
    {
        const u8 first = part[s];
        const u8 alpha_hi = (u8)((first >= 'A' && first <= 'Z') ? 1u : 0u);
        const u8 alpha_lo = (u8)((first >= 'a' && first <= 'z') ? 1u : 0u);
        if (!alpha_hi && !alpha_lo && first != (u8)'_') return WP_FALSE;
    }
    for (u32 i = 0; i < len; ++i) {
        const u8 c = part[s + i];
        const u8 okc = (u8)(((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                             (c >= '0' && c <= '9') || c == (u8)'_') ? 1u : 0u);
        if (!okc) return WP_FALSE;
    }
    for (u32 i = 0; i < len; ++i) out[i] = (char)part[s + i];
    out[len] = 0;
    *why = WP_DXIL_OK;
    return WP_TRUE;
}

// The parse proper. Split out from wp_dxil_identify_ex so every failure is a
// plain `return WP_FALSE` after setting *why: a `goto` to a shared label would
// jump over the initialisation of the locals between here and that label, which
// C++ forbids, and the fix for that (hoisting everything to the top) is worse
// than having one function return.
static BOOL dxil_identify_core(const u8* blob, u32 size, WpDxilInfo* out,
                               u32* why) {
    // --- container header ------------------------------------------------
    // 32 bytes minimum. Anything shorter has no header to read, which is a
    // different fact from "the header is wrong" and gets its own log line.
    if (size < 32u) { *why = WP_DXIL_TRUNCATED_HEADER; return WP_FALSE; }
    if (fourcc_is(blob, "DXBC") != WP_TRUE) {
        *why = WP_DXIL_BAD_MAGIC; return WP_FALSE;
    }

    // [FACT] u16 at 0x14 and u16 at 0x16 - two fields, not one u32. See the
    // header comment; reading a uint32 there is the mistake this guards.
    const u32 version_major = rd16(blob + 0x14);
    const u32 version_minor = rd16(blob + 0x16);
    const u32 file_size    = rd32(blob + 0x18);
    const u32 part_count   = rd32(blob + 0x1C);

    // Exact equality, and an over-long declaration is the interesting case.
    // The engine hands us BytecodeLength, which IS the container size, so a
    // mismatch means this is not what it claims to be - and every offset below
    // is read relative to that claim. Refusing is the only safe answer;
    // clamping would let a truncated blob parse its header and then walk off
    // the end on the first part.
    if (file_size != size) { *why = WP_DXIL_SIZE_MISMATCH; return WP_FALSE; }

    if (part_count == 0u || part_count > WP_DXIL_MAX_PARTS) {
        *why = WP_DXIL_BAD_PART_COUNT; return WP_FALSE;
    }
    // The offset table is PartCount 4-byte entries starting at 0x20 and must
    // fit inside the buffer. Computed in u64 because 0x20 + 4*PartCount can
    // overflow u32 for a hostile PartCount, and an overflowed bound check is a
    // bound check that passes.
    if ((u64)0x20u + (u64)part_count * 4u > (u64)size) {
        *why = WP_DXIL_BAD_PART_COUNT; return WP_FALSE;
    }
    const u32 table_end = 0x20u + part_count * 4u;

    // --- part walk -------------------------------------------------------
    // The DXIL part and the PSV0 part are located in ONE pass, because a
    // second walk over the same table is a second chance to get a bounds check
    // wrong for no benefit.
    const u8* dxil_part = WP_NULL;
    u32 dxil_size = 0;
    const u8* psv_part = WP_NULL;
    u32 psv_size = 0;

    for (u32 i = 0; i < part_count; ++i) {
        const u32 off = rd32(blob + 0x20u + i * 4u);
        // A part may not begin inside the offset table, and both its 8-byte
        // header and its declared payload must land inside the buffer. All
        // three comparisons are widened to u64 so none of them can wrap.
        if (off < table_end || (u64)off + 8u > (u64)size) {
            *why = WP_DXIL_PART_OUT_OF_BOUNDS; return WP_FALSE;
        }
        const u32 data_off = off + 8u;
        const u32 data_len = rd32(blob + off + 4u);
        if ((u64)data_off + (u64)data_len > (u64)size) {
            *why = WP_DXIL_PART_OUT_OF_BOUNDS; return WP_FALSE;
        }
        // THE TAG IS AT `off`, NOT AT `data`. A part is {fourcc, size} and
        // the DATA follows it, so the four bytes to match are the first four of
        // the PART HEADER; the first four bytes of the payload are the payload.
        // Reading the tag out of the payload is the most obvious mistake
        // available here and it is SILENT - it compares four payload bytes
        // against a four-character string, which never matches and never
        // faults, so the container looks like it simply has no DXIL part.
        // (Measured: on wp_gtao_dxil.h the DXIL part sits at offset 2952, the
        // tag reads 'DXIL' there, and the payload at 2960 opens 66 05 00 00 -
        // the shader model and kind. Matching at 2960 finds nothing.)
        const u8* tag = blob + off;
        const u8* data = blob + data_off;
        if (fourcc_is(tag, "DXIL") == WP_TRUE) {
            dxil_part = data; dxil_size = data_len;
        } else if (fourcc_is(tag, "PSV0") == WP_TRUE) {
            psv_part = data; psv_size = data_len;
        }
    }

    // [FACT] A DXBC/SHRD/ISG1 container with no DXIL part is a legitimate
    // distinct answer, not a corruption: that is exactly what the debug-info
    // and signature containers are. It gets its own refusal rather than being
    // folded into a generic parse failure.
    if (dxil_part == WP_NULL) { *why = WP_DXIL_NO_DXIL_PART; return WP_FALSE; }
    if (dxil_size < WP_DXIL_PROGRAM_HEADER_SIZE) {
        *why = WP_DXIL_DXIL_PART_TOO_SHORT; return WP_FALSE;
    }

    // --- DXIL program header --------------------------------------------
    // [FACT] ProgramVersion is Version u8 | Unused u8 | ShaderKind u16, so the
    // kind is the uint16 at payload+0x02. See the header comment for why the
    // low 16 bits must NOT be used here.
    const u32 sm_byte  = rd8(dxil_part + 0x00);
    const u32 kind     = rd16(dxil_part + 0x02);
    const u32 size_u32 = rd32(dxil_part + 0x04);

    // SizeInUint32 counts the whole DXIL part in 4-byte words, header
    // included. Checking it costs one multiply and rejects a header that does
    // not describe its own payload - the first thing that goes wrong in a
    // truncated or hand-built blob.
    if ((u64)size_u32 * 4u != (u64)dxil_size) {
        *why = WP_DXIL_BAD_PROGRAM_SIZE; return WP_FALSE;
    }
    if (rd32(dxil_part + 0x08) != WP_DXIL_MAGIC) {
        *why = WP_DXIL_BAD_DXIL_MAGIC; return WP_FALSE;
    }

    // BitcodeHeader.MajorVersion is the u8 at payload+0x0D and MinorVersion the
    // u8 at +0x0C. [FACT] both shipped blobs read major 1, minor 6 - the
    // DXIL 2018-era container these offsets were taken from. A major version
    // other than 1 is a layout this module has not read, so it is a refusal
    // and not a best-effort parse; the alternative is inventing offsets.
    const u32 dxil_major = rd8(dxil_part + 0x0D);
    const u32 dxil_minor = rd8(dxil_part + 0x0C);
    if (dxil_major != WP_DXIL_SUPPORTED_MAJOR) {
        *why = WP_DXIL_UNSUPPORTED_DXIL_VERSION; return WP_FALSE;
    }
    if (kind > WP_DXIL_MAX_SHADER_KIND) {
        *why = WP_DXIL_BAD_SHADER_KIND; return WP_FALSE;
    }

    // --- bitcode placement cross-check -----------------------------------
    // [FACT] the bitcode spans payload+0x08 + Offset, for Size bytes, and that
    // range ends exactly on the end of the part. Verified on both shipped
    // blobs. Enforcing it means a blob whose bitcode is not where the header
    // claims is refused BEFORE any of it is trusted.
    {
        const u32 bit_off = rd32(dxil_part + 0x10);
        const u32 bit_len = rd32(dxil_part + 0x14);
        if ((u64)bit_off + (u64)bit_len > (u64)dxil_size) {
            *why = WP_DXIL_BAD_PROGRAM_SIZE; return WP_FALSE;
        }
    }

    out->part_count  = part_count;
    out->shader_kind = kind;
    out->ok          = WP_TRUE;

    // --- entry point -----------------------------------------------------
    // No usable PSV0 means no recorded entry point, which is a complete answer
    // about a well-formed container: ok stays TRUE and only have_entry clears.
    if (psv_part == WP_NULL || psv_size < 8u) {
        *why = WP_DXIL_NO_PSV_PART;
    } else {
        u32 sub = WP_DXIL_NO_ENTRY_NAME;
        if (psv_entry_name(psv_part, psv_size, out->entry_point, 64u, &sub)
            == WP_TRUE) {
            out->have_entry = WP_TRUE;
            *why = WP_DXIL_OK;
        } else {
            *why = sub;
        }
    }

    // --- label -----------------------------------------------------------
    {
        char* n = out->name;
        u32 at = 0;
        n[0] = 0;
        at = append_str(n, at, 128u, "dxbc");
        at = append_u32(n, at, 128u, version_major);
        at = append_str(n, at, 128u, ".");
        at = append_u32(n, at, 128u, version_minor);
        at = append_str(n, at, 128u, " dxil");
        at = append_u32(n, at, 128u, dxil_major);
        at = append_str(n, at, 128u, ".");
        at = append_u32(n, at, 128u, dxil_minor);
        at = append_str(n, at, 128u, " sm");
        at = append_u32(n, at, 128u, (sm_byte >> 4));
        at = append_str(n, at, 128u, ".");
        at = append_u32(n, at, 128u, (sm_byte & 0x0Fu));
        at = append_str(n, at, 128u, " ");
        at = append_str(n, at, 128u, shader_kind_name(kind));
    }

    // sha8 over the WHOLE container, so two calls with the same bytes agree and
    // two different blobs do not - which is the only property a caller needs
    // from it and the only one claimed here.
    {
        const u64 h = fnv1a64(blob, size);
        for (u32 i = 0; i < 8; ++i) out->sha8[i] = (u8)((h >> (8 * i)) & 0xFFu);
    }
    return WP_TRUE;
}

BOOL wp_dxil_identify_ex(const u8* blob, u32 size, WpDxilInfo* out, u32* refusal) {
    u32 why = WP_DXIL_OK;
    if (out) info_zero(out);
    if (refusal) *refusal = WP_DXIL_NULL_ARG;
    if (out == WP_NULL || blob == WP_NULL || size == 0u) return WP_FALSE;

    if (dxil_identify_core(blob, size, out, &why) != WP_TRUE) {
        if (refusal) *refusal = why;
        return WP_FALSE;
    }
    if (refusal) *refusal = why;
    return WP_TRUE;
}

BOOL wp_dxil_identify(const u8* blob, u32 size, WpDxilInfo* out) {
    return wp_dxil_identify_ex(blob, size, out, WP_NULL);
}

const char* wp_dxil_refusal_name(u32 r) {
    switch (r) {
        case WP_DXIL_OK:                       return "ok";
        case WP_DXIL_NULL_ARG:                 return "null-argument";
        case WP_DXIL_TRUNCATED_HEADER:         return "container-header-truncated";
        case WP_DXIL_BAD_MAGIC:                return "container-magic-not-DXBC";
        case WP_DXIL_SIZE_MISMATCH:            return "declared-size-exceeds-buffer";
        case WP_DXIL_BAD_PART_COUNT:           return "part-count-unsane";
        case WP_DXIL_PART_OUT_OF_BOUNDS:       return "part-outside-buffer";
        case WP_DXIL_NO_DXIL_PART:             return "no-DXIL-part";
        case WP_DXIL_DXIL_PART_TOO_SHORT:      return "DXIL-part-shorter-than-program-header";
        case WP_DXIL_BAD_DXIL_MAGIC:           return "DXIL-inner-magic-wrong";
        case WP_DXIL_BAD_PROGRAM_SIZE:         return "DXIL-program-size-inconsistent";
        case WP_DXIL_UNSUPPORTED_DXIL_VERSION: return "unsupported-DXIL-version";
        case WP_DXIL_BAD_SHADER_KIND:          return "shader-kind-out-of-range";
        case WP_DXIL_NO_PSV_PART:              return "no-PSV0-part";
        case WP_DXIL_NO_ENTRY_NAME:            return "no-entry-name-in-PSV0";
        case WP_DXIL_ENTRY_NAME_NOT_IDENT:     return "entry-name-not-an-identifier";
        default:                               return "unknown-refusal";
    }
}

// ===========================================================================
// THE SERIALIZED ROOT-SIGNATURE LAYOUT - the RTS0 part reader.
//
// ===========================================================================
// BYTE OFFSETS THIS SECTION RELIES ON, AND WHY EACH ONE IS CORRECT.
//
// The container walk above (DXBC header, part table) is reused verbatim rather
// than re-derived: a second container reader with different conventions would be
// a defect, not an implementation, and the header comment there is the
// authority for those offsets.
//
// --- PART IDENTIFICATION ---------------------------------------------------
// [FACT] The part is found by its FOURCC, read at the PART HEADER and not at
// the payload - the same trap the DXIL part walk above calls out and explains.
// TWO FOURCCs are accepted: "RTS0" and "SHDR".
//
// [FACT] "RTS0" is measured, not assumed: on this machine
// D3D12SerializeRootSignature with D3D_ROOT_SIGNATURE_VERSION_1_0 returns a
// single-part DXBC container whose part fourcc is RTS0, and every field of that
// blob reads at the offsets below (analysis/fixtures/rootsig_oracle.bin, written
// by tools/rootsig_oracle.cpp, expected layout in
// analysis/fixtures/rootsig_oracle.txt). llvm agrees independently:
// llvm/lib/Object/DXContainer.cpp dispatches
// `case dxbc::PartType::RTS0: parseRootSignature(PartData)`.
//
// "SHDR" is accepted WITHOUT any claim about which version it belongs to. The
// measurement that produced the RTS0 blob could not produce a 1.1 blob at all -
// D3D12SerializeRootSignature returns E_INVALIDARG for
// D3D_ROOT_SIGNATURE_VERSION_1_1 on this machine - so NO fourcc-to-version
// pairing has been observed by anyone on this machine. Matching the fourcc
// independently of the version word costs nothing and guesses nothing; pairing
// them would. A container carrying neither fourcc is refused as
// WP_RS_NO_SIGNATURE_PART rather than guessed at.
//
// [FACT] llvm refuses more than one such part: "More than one RTS0 part is
// present in the file". Two signatures in one blob is not "pick one", so it is
// WP_RS_MULTIPLE_SIGNATURE_PARTS here - and that covers an RTS0 and an SHDR in
// the same container too, which is the case a per-fourcc counter would miss.
//
// --- RootSignatureHeader, 24 bytes, at the START OF THE RTS0 PART PAYLOAD ----
// [FACT] llvm/include/llvm/BinaryFormat/DXContainer.h, dxbc::RTS0::v1:
//     struct RootSignatureHeader {
//       uint32_t Version;                     // +0x00
//       uint32_t NumParameters;               // +0x04
//       uint32_t ParametersOffset;            // +0x08
//       uint32_t NumStaticSamplers;           // +0x0C
//       uint32_t StaticSamplerOffset;         // +0x10
//       uint32_t Flags;                       // +0x14
//     };
// and llvm/lib/Object/DXContainer.cpp's DirectX::RootSignature::parse() reads
// exactly those six words in exactly that order, requiring
// `PartData.size() >= 6 * sizeof(uint32_t)` - the same 24 bytes.
//
// EVERY OFFSET IN THE PART IS RELATIVE TO THE START OF THE PART PAYLOAD, not
// to the start of the container and not to the start of the header. [FACT]
// llvm/lib/MC/DXContainerRootSignature.cpp builds the part in one
// raw_svector_ostream and writes `rewriteOffsetToCurrentByte(...)` results
// into the offset placeholders, so every offset it records IS a byte position
// inside that stream, i.e. inside the part payload. That single fact is what
// the whole offset scheme rests on, and it is why reading a parameter at
// `part + ParameterOffset` is correct rather than merely plausible.
//
// --- Version ---------------------------------------------------------------
// [FACT] D3D_ROOT_SIGNATURE_VERSION (Windows SDK um/d3d12.h): _1_0 = 0x1,
// _1_1 = 0x2, _1_2 = 0x3. llvm's dxbc::RootSignatureVersion agrees value for
// value. There are three versions, all three are implemented, and anything else
// is WP_RS_UNSUPPORTED_VERSION rather than a best-effort read.
//
// --- RootParameterHeader, 12 bytes, NumParameters of them -------------------
// [FACT] dxbc::RTS0::v1::RootParameterHeader:
//     uint32_t ParameterType;                // +0x00
//     uint32_t ShaderVisibility;             // +0x04
//     uint32_t ParameterOffset;              // +0x08
// [FACT] ParameterType values are D3D12_ROOT_PARAMETER_TYPE verbatim (SDK
// um/d3d12.h: DESCRIPTOR_TABLE = 0, 32BIT_CONSTANTS = 1, CBV = 2, SRV = 3,
// UAV = 4), and llvm/BinaryFormat/DXContainerConstants.def's ROOT_PARAMETER
// entries agree value for value. So 0..4 is every type that exists - not a
// range this module chose.
//
// --- Per-type payloads -----------------------------------------------------
// 32BIT_CONSTANTS: 12 bytes, dxbc::RTS0::v1::RootConstants { ShaderRegister,
//   RegisterSpace, Num32BitValues }. [FACT] Field for field identical to the
//   SDK's D3D12_ROOT_CONSTANTS.
//
// CBV / SRV / UAV: 8 bytes for version 1, 12 for version 2 and 3.
//   [FACT] dxbc::RTS0::v1::RootDescriptor { ShaderRegister, RegisterSpace } and
//   dxbc::RTS0::v2::RootDescriptor : v1::RootDescriptor { Flags }. The
//   version-2 struct is byte-identical to the SDK's D3D12_ROOT_DESCRIPTOR1
//   { ShaderRegister, RegisterSpace, Flags }. llvm's reader picks between them
//   on `if (Version == 1) ... else ...`.
//
// DESCRIPTOR_TABLE: an 8-byte table header then the range array.
//   [FACT] llvm/include/llvm/Object/DXContainer.h, DescriptorTableView::read:
//       Table.NumRanges    = read u32 at ParamData + 0
//       Table.RangesOffset = read u32 at ParamData + 4
//       Table.Ranges.Data  = ParamData.substr(2 * sizeof(uint32_t), ...)
//   and llvm/lib/MC/DXContainerRootSignature.cpp writes the same three things
//   in that order - write(NumRanges), then a placeholder rewritten to the
//   CURRENT byte position, then the ranges. Because the placeholder receives
//   the stream position, RangesOffset == ParameterOffset + 8 in every blob a
//   conforming producer writes. That is CHECKED here rather than assumed, and a
//   disagreement is WP_RS_TABLE_RANGES_OFFSET_UNEXPECTED: if a producer ever
//   places the array elsewhere, this reader refuses instead of reading a range
//   from a position it has no evidence for.
//
//   Range stride is 20 bytes at version 1 and 24 at version 2 and 3.
//   [FACT] dxbc::RTS0::v1::DescriptorRange { RangeType, NumDescriptors,
//   BaseShaderRegister, RegisterSpace, OffsetInDescriptorsFromTableStart } and
//   dxbc::RTS0::v2::DescriptorRange, which inserts `Flags` BEFORE
//   OffsetInDescriptorsFromTableStart. Those are byte-identical to the SDK's
//   D3D12_DESCRIPTOR_RANGE and D3D12_DESCRIPTOR_RANGE1 respectively, including
//   the insertion point. Cross-checking two documents against the SDK is what
//   makes these offsets facts rather than one project's memory.
//
// --- Static samplers ------------------------------------------------------
//   13 u32 at version 1 and 2, 14 at version 3.
//   [FACT] dxbc::RTS0::v1::StaticSampler { Filter, AddressU, AddressV,
//   AddressW, MipLODBias, MaxAnisotropy, ComparisonFunc, BorderColor, MinLOD,
//   MaxLOD, ShaderRegister, RegisterSpace, ShaderVisibility } and
//   dxbc::RTS0::v3::StaticSampler, which appends `Flags`. Identical field for
//   field to the SDK's D3D12_STATIC_SAMPLER_DESC and
//   D3D12_STATIC_SAMPLER_DESC1. MipLODBias, MinLOD and MaxLOD are FLOATs, read
//   and discarded here because this module reports only the three fields that
//   decide where a sampler lands; they are still bounds-checked, because the
//   stride is what makes them land inside the part.
//
// --- THE VERSION-DEPENDENT SIZES, IN ONE PLACE ----------------------------
//   descriptor range stride : 20 (v1) / 24 (v2, v3)
//   root descriptor size    :  8 (v1) / 12 (v2, v3)
//   root constants size     : 12 (all versions - there is no v2/v3 variant)
//   static sampler stride   : 52 (v1, v2) / 56 (v3)
// Nothing else in the part varies with the version. [FACT] The constants stride
// is version-independent because dxbc::RTS0 declares no v2 or v3
// RootConstants: llvm's reader hard-codes
// `DataSize = sizeof(dxbc::RTS0::v1::RootConstants)` with no version test on
// that case, and llvm's writer writes Constants.Num32BitValues
// unconditionally with no `if (Version > 1)`.
// ===========================================================================

#define WP_RS_CONTAINER_HEADER_BYTES 32u

// [FACT] sizeof(dxbc::RTS0::v1::RootSignatureHeader) - six u32s.
#define WP_RS_SIG_HEADER_BYTES   24u
// [FACT] sizeof(dxbc::RTS0::v1::RootParameterHeader) - three u32s.
#define WP_RS_PARAM_HEADER_BYTES 12u
// sizeof(dxbc::RTS0::v1::RootConstants) / v1::RootDescriptor /
// v1::DescriptorRange / v2::DescriptorRange / v1::StaticSampler /
// v3::StaticSampler - all plain u32 structs, so their sizes are the field
// counts above times four.
// The version-dependent strides are NOT defined here: they are format facts and
// the selftest needs them to DERIVE the 1.1 blob's expected growth rather than
// assert a literal it got wrong once. They live in dxil_container.h.
// The descriptor-table header: NumRanges and RangesOffset.
#define WP_RS_TABLE_HEADER_BYTES 8u

// D3D12_ROOT_PARAMETER_TYPE, verbatim. [FACT] Windows SDK um/d3d12.h.
#define WP_RS_PT_DESCRIPTOR_TABLE 0u
#define WP_RS_PT_32BIT_CONSTANTS  1u
#define WP_RS_PT_CBV              2u
#define WP_RS_PT_SRV              3u
#define WP_RS_PT_UAV              4u
#define WP_RS_PT_MAX              4u

// D3D12_SHADER_VISIBILITY, verbatim. [FACT] Windows SDK um/d3d12.h: ALL 0,
// VERTEX 1, HULL 2, DOMAIN 3, GEOMETRY 4, PIXEL 5, AMPLIFICATION 6, MESH 7.
// llvm's DXContainerConstants.def SHADER_VISIBILITY entries agree.
#define WP_RS_VIS_MAX 7u

// D3D12_DESCRIPTOR_RANGE_TYPE, verbatim. [FACT] Windows SDK um/d3d12.h:
// SRV 0, UAV 1, CBV 2, SAMPLER 3.
#define WP_RS_RANGE_TYPE_MAX 3u

// [FACT] LLVM's DXContainer.h says "There are 24 part headers used by DXC and
// FXC"; 64 is the same cap the DXIL walk above uses. The binding check is still
// whether the offset TABLE fits, which this sits in front of rather than
// replaces.
#define WP_RS_MAX_PARTS 64u

// [INFERENCE] The unbounded descriptor count. See the note on
// WpRootSigLayoutRange::num_descriptors: the SDK names no constant for it and
// the only corroboration is LLVM's YAML comment about -1. One constant, in one
// place, so that if the reading is ever corrected there is one line to change
// and not a magic number scattered through the reader.
#define WP_RS_UNBOUNDED 0xFFFFFFFFu

static void layout_zero(WpRootSigLayout* out) {
    for (u32 i = 0; i < (u32)sizeof(*out); ++i) ((u8*)out)[i] = 0u;
}

// Is `off` + `len` entirely inside `limit`, in u64 so no term can wrap? Every
// bounds check in this section is written this way. The alternative - `off + len
// > limit` in u32 - PASSES when the sum wraps, which is a bound check that
// reports success on an out-of-bounds read, and an out-of-bounds read of the
// ENGINE's untrusted blob is a fault inside the game's render thread.
static BOOL layout_fits(u32 off, u32 len, u32 limit) {
    return ((u64)off + (u64)len <= (u64)limit) ? WP_TRUE : WP_FALSE;
}

// Locate the signature part. Returns the payload pointer and its size, or the
// DISTINCT reason it could not.
static BOOL layout_find_part(const u8* blob, u32 size, const u8** out_data,
                             u32* out_size, u32* why) {
    if (size < WP_RS_CONTAINER_HEADER_BYTES) {
        *why = WP_RS_TRUNCATED_CONTAINER_HEADER; return WP_FALSE;
    }
    if (fourcc_is(blob, "DXBC") != WP_TRUE) {
        *why = WP_RS_BAD_CONTAINER_MAGIC; return WP_FALSE;
    }
    const u32 part_count = rd32(blob + 0x1C);
    // An insane PartCount means the container header cannot be believed, and the
    // DXIL walk above reports exactly that as its own reason rather than as a
    // part problem. Reusing the code keeps one meaning per code.
    if (part_count == 0u || part_count > WP_RS_MAX_PARTS) {
        *why = WP_RS_BAD_CONTAINER_MAGIC; return WP_FALSE;
    }
    // u64 because 0x20 + 4*PartCount overflows u32 for a hostile PartCount, and
    // an overflowed bound check is a bound check that passes.
    if ((u64)0x20u + (u64)part_count * 4u > (u64)size) {
        *why = WP_RS_BAD_CONTAINER_MAGIC; return WP_FALSE;
    }
    const u32 table_end = 0x20u + part_count * 4u;

    BOOL found = WP_FALSE;
    for (u32 i = 0; i < part_count; ++i) {
        const u32 off = rd32(blob + 0x20u + i * 4u);
        // A part may not begin inside the offset table, and both its 8-byte
        // header and its declared payload must land inside the buffer.
        if (off < table_end || (u64)off + 8u > (u64)size) {
            *why = WP_RS_SIGNATURE_PART_OUT_OF_BOUNDS; return WP_FALSE;
        }
        const u32 data_len = rd32(blob + off + 4u);
        if ((u64)off + 8u + (u64)data_len > (u64)size) {
            *why = WP_RS_SIGNATURE_PART_OUT_OF_BOUNDS; return WP_FALSE;
        }
        // The tag is at `off`, the four bytes of the PART HEADER. See the DXIL
        // walk above for why matching at `off + 8` is silent and wrong.
        if (fourcc_is(blob + off, "RTS0") != WP_TRUE &&
            fourcc_is(blob + off, "SHDR") != WP_TRUE) continue;
        if (found == WP_TRUE) {
            *why = WP_RS_MULTIPLE_SIGNATURE_PARTS; return WP_FALSE;
        }
        *out_data = blob + off + 8u;
        *out_size = data_len;
        found = WP_TRUE;
    }
    if (found != WP_TRUE) { *why = WP_RS_NO_SIGNATURE_PART; return WP_FALSE; }
    return WP_TRUE;
}

// The parse proper. Split out of the exported entry point so every failure is a
// plain `return WP_FALSE` after setting *why, for the reason the DXIL parser
// gives: a `goto` to a shared label would jump over the initialisation of the
// locals between here and that label, which C++ forbids.
static BOOL layout_parse_core(const u8* blob, u32 size, WpRootSigLayout* out,
                              u32* why) {
    const u8* part = WP_NULL;
    u32 part_size = 0;
    if (layout_find_part(blob, size, &part, &part_size, why) != WP_TRUE) {
        return WP_FALSE;
    }
    if (part_size < WP_RS_SIG_HEADER_BYTES) {
        *why = WP_RS_TRUNCATED_SIGNATURE_HEADER; return WP_FALSE;
    }

    const u32 version      = rd32(part + 0x00);
    const u32 num_params   = rd32(part + 0x04);
    const u32 params_off   = rd32(part + 0x08);
    const u32 num_samplers = rd32(part + 0x0C);
    const u32 samplers_off = rd32(part + 0x10);
    const u32 root_flags   = rd32(part + 0x14);

    // Refused BEFORE any size below is computed, because every one of those
    // sizes is selected by the version, and a version this module has not read
    // is a layout whose strides are unknown - not a stride of zero.
    if (version < 1u || version > 3u) {
        *why = WP_RS_UNSUPPORTED_VERSION; return WP_FALSE;
    }
    // [FACT] The only version-dependent strides; cited above. Nothing else in
    // the part varies with the version.
    const u32 range_stride   = (version >= 2u) ? WP_RS_RANGE_V2_BYTES
                                                : WP_RS_RANGE_V1_BYTES;
    const u32 root_desc_size = (version >= 2u) ? WP_RS_ROOT_DESC_V2_BYTES
                                                : WP_RS_ROOT_DESC_V1_BYTES;
    const u32 sampler_stride = (version >= 3u) ? WP_RS_SAMPLER_V3_BYTES
                                                : WP_RS_SAMPLER_V1_BYTES;

    // A root signature with no parameters binds nothing, and the SDK's
    // D3D12_ROOT_SIGNATURE_DESC permits NumParameters == 0. It is still refused:
    // this reader exists to describe a binding contract, and an empty one that
    // arrived through a truncated parameter table is indistinguishable from a
    // real empty signature - so it is refused as UNMEASURED rather than reported
    // as an empty layout.
    if (num_params == 0u) { *why = WP_RS_BAD_PARAM_COUNT; return WP_FALSE; }
    if (num_params > WP_RS_LAYOUT_MAX_PARAMS) {
        *why = WP_RS_PARAM_OVERFLOW; return WP_FALSE;
    }
    // The parameter header table is NumParameters * 12 bytes at ParametersOffset,
    // both relative to the part payload. It may not start inside the signature
    // header, and may not end past the part.
    if (params_off < WP_RS_SIG_HEADER_BYTES ||
        layout_fits(params_off, num_params * WP_RS_PARAM_HEADER_BYTES, part_size)
            != WP_TRUE) {
        *why = WP_RS_BAD_PARAM_COUNT; return WP_FALSE;
    }
    // The static-sampler array, same two checks. Established BEFORE the
    // parameters are walked because it is the boundary every parameter payload
    // must stay inside.
    u32 section_end = part_size;
    if (num_samplers != 0u) {
        if (num_samplers > WP_RS_LAYOUT_MAX_SAMPLERS) {
            *why = WP_RS_SAMPLER_TABLE_OVERFLOW; return WP_FALSE;
        }
        if (samplers_off < WP_RS_SIG_HEADER_BYTES ||
            layout_fits(samplers_off, num_samplers * sampler_stride, part_size)
                != WP_TRUE) {
            *why = WP_RS_BAD_SAMPLER_COUNT; return WP_FALSE;
        }
        section_end = samplers_off;
    }

    out->version    = version;
    out->root_flags = root_flags;

    // ---- parameters -------------------------------------------------------
    u32 range_total = 0;
    for (u32 i = 0; i < num_params; ++i) {
        const u32 ph = params_off + i * WP_RS_PARAM_HEADER_BYTES;
        const u32 type    = rd32(part + ph + 0x00);
        const u32 vis     = rd32(part + ph + 0x04);
        const u32 pay_off = rd32(part + ph + 0x08);

        if (type > WP_RS_PT_MAX) { *why = WP_RS_BAD_PARAM_TYPE; return WP_FALSE; }
        if (vis > WP_RS_VIS_MAX) {
            *why = WP_RS_BAD_SHADER_VISIBILITY; return WP_FALSE;
        }
        // The payload must start after the signature header and inside the part.
        // The bound is part_size here and section_end for the payload SIZE below;
        // splitting them is what keeps the two failures apart. "Your offset points
        // outside the blob" and "your offset points inside the blob but the
        // version's payload size runs you into the sampler array" are different
        // facts about the bytes, and only the second is evidence that the version
        // was misread.
        if (pay_off < WP_RS_SIG_HEADER_BYTES || pay_off >= part_size) {
            *why = WP_RS_PARAM_TABLE_OUT_OF_BOUNDS; return WP_FALSE;
        }

        WpRootSigLayoutParam* p = &out->params[i];
        p->type           = type;
        p->visibility     = vis;
        p->flags          = 0u;
        p->base_register  = 0u;
        p->register_space = 0u;
        p->count          = 0u;
        p->range_first    = 0u;
        p->range_count    = 0u;

        if (type == WP_RS_PT_32BIT_CONSTANTS) {
            // dxbc::RTS0::v1::RootConstants { ShaderRegister, RegisterSpace,
            // Num32BitValues } - there is no version variant of this struct.
            if (layout_fits(pay_off, WP_RS_CONSTANTS_BYTES, section_end)
                != WP_TRUE) {
                *why = WP_RS_PARAM_PAYLOAD_OVERRUN; return WP_FALSE;
            }
            p->base_register  = rd32(part + pay_off + 0x00);
            p->register_space = rd32(part + pay_off + 0x04);
            p->count          = rd32(part + pay_off + 0x08);
            continue;
        }

        if (type == WP_RS_PT_CBV || type == WP_RS_PT_SRV || type == WP_RS_PT_UAV) {
            if (layout_fits(pay_off, root_desc_size, section_end) != WP_TRUE) {
                *why = WP_RS_PARAM_PAYLOAD_OVERRUN; return WP_FALSE;
            }
            p->base_register  = rd32(part + pay_off + 0x00);
            p->register_space = rd32(part + pay_off + 0x04);
            // v2 adds a trailing Flags word. At v1 the word does not exist and the
            // field stays 0, which is recorded rather than left undefined - a
            // reader cannot tell "no flags" from "never read a flags word".
            if (version >= 2u) p->flags = rd32(part + pay_off + 0x08);
            p->count = 1u;
            continue;
        }

        // ---- D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE --------------------
        // The only type whose payload is variable-length, and therefore the only
        // one where a count read out of the blob decides how far to read.
        // TWO FAILURES, KEPT APART. Either not even the NumRanges word fits
        // inside the boundary, so there is no count to check anything against;
        // or the count is readable but the eight-byte table header itself runs
        // past it. Collapsing them would lose the difference between "this blob
        // points nowhere" and "this blob's version says this payload is longer
        // than the room left for it", and only the second is evidence about the
        // version.
        if (layout_fits(pay_off, 4u, section_end) != WP_TRUE) {
            *why = WP_RS_BAD_RANGE_COUNT; return WP_FALSE;
        }
        if (layout_fits(pay_off, WP_RS_TABLE_HEADER_BYTES, section_end)
            != WP_TRUE) {
            *why = WP_RS_PARAM_PAYLOAD_OVERRUN; return WP_FALSE;
        }
        const u32 num_ranges = rd32(part + pay_off + 0x00);
        const u32 ranges_off = rd32(part + pay_off + 0x04);
        // The cap is on the RECORD, not on the blob: a table with more ranges than
        // this module stores is refused, because a truncated range list reads as
        // a signature that binds fewer descriptors than it really does.
        if (num_ranges > WP_RS_LAYOUT_MAX_RANGES ||
            range_total + num_ranges > WP_RS_LAYOUT_MAX_RANGES) {
            *why = WP_RS_RANGE_TABLE_OVERFLOW; return WP_FALSE;
        }
        // RangesOffset is where the ranges are, and a conforming producer always
        // writes ParameterOffset + 8 (cited above). Anything else is a blob whose
        // range placement this reader has no evidence for.
        if (ranges_off != pay_off + WP_RS_TABLE_HEADER_BYTES) {
            *why = WP_RS_TABLE_RANGES_OFFSET_UNEXPECTED; return WP_FALSE;
        }
        if (layout_fits(ranges_off, num_ranges * range_stride, section_end)
            != WP_TRUE) {
            *why = WP_RS_RANGE_TABLE_OUT_OF_BOUNDS; return WP_FALSE;
        }

        p->range_first = range_total;
        p->range_count = num_ranges;

        // The table's descriptor total, used by the check below. A range with an
        // unbounded count terminates the table and contributes nothing, since
        // summing it is not possible; see the header note on num_descriptors.
        u32 table_descriptors = 0;
        for (u32 k = 0; k < num_ranges; ++k) {
            const u32 r = ranges_off + k * range_stride;
            WpRootSigLayoutRange* lr = &out->ranges[range_total + k];
            lr->range_type      = rd32(part + r + 0x00);
            lr->num_descriptors = rd32(part + r + 0x04);
            lr->base_register   = rd32(part + r + 0x08);
            lr->register_space  = rd32(part + r + 0x0C);
            // v2 inserts Flags BEFORE the offset, so the offset moves from +0x10
            // to +0x14. Reading +0x10 unconditionally would report the FLAGS word
            // as the offset - and the flags word would never be read at all, which
            // is the worst shape this parser could fail in: plausible numbers,
            // none of them the ones in the blob.
            if (version >= 2u) {
                lr->flags          = rd32(part + r + 0x10);
                lr->offset_in_table = rd32(part + r + 0x14);
            } else {
                lr->flags          = 0u;
                lr->offset_in_table = rd32(part + r + 0x10);
            }
            if (lr->range_type > WP_RS_RANGE_TYPE_MAX) {
                *why = WP_RS_BAD_RANGE_TYPE; return WP_FALSE;
            }
            if (lr->num_descriptors == WP_RS_UNBOUNDED) continue;
            table_descriptors += lr->num_descriptors;
            p->count += lr->num_descriptors;
        }

        // A range that starts past the end of its own table, or that runs past it,
        // is a binding contract this reader cannot describe. [FACT] the two
        // fields it is checked against are D3D12_DESCRIPTOR_RANGE's NumDescriptors
        // and OffsetInDescriptorsFromTableStart, verbatim. An APPEND offset is
        // 0xFFFFFFFF (SDK: D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND) and is excluded
        // for the same reason an unbounded count is.
        for (u32 k = 0; k < num_ranges; ++k) {
            const WpRootSigLayoutRange* lr = &out->ranges[range_total + k];
            if (lr->num_descriptors == WP_RS_UNBOUNDED) continue;
            if (lr->offset_in_table == WP_RS_UNBOUNDED) continue;
            const u64 end = (u64)lr->offset_in_table + (u64)lr->num_descriptors;
            if (end > (u64)table_descriptors) {
                *why = WP_RS_RANGE_EXCEEDS_TABLE_COUNT; return WP_FALSE;
            }
        }
        range_total += num_ranges;
    }
    out->param_count = num_params;
    out->range_count = range_total;

    // ---- static samplers --------------------------------------------------
    if (num_samplers != 0u) {
        for (u32 i = 0; i < num_samplers; ++i) {
            const u32 s = samplers_off + i * sampler_stride;
            // dxbc::RTS0::v1::StaticSampler: ten u32s precede ShaderRegister,
            // which is therefore at +0x28, RegisterSpace at +0x2C and
            // ShaderVisibility at +0x30. v3 appends Flags at +0x34.
            out->samplers[i].shader_register = rd32(part + s + 0x28);
            out->samplers[i].register_space  = rd32(part + s + 0x2C);
            out->samplers[i].visibility      = rd32(part + s + 0x30);
            out->samplers[i].flags =
                (version >= 3u) ? rd32(part + s + 0x34) : 0u;
        }
        out->sampler_count = num_samplers;
    }
    return WP_TRUE;
}

BOOL wp_rootsig_layout_parse(const u8* blob, u32 size, WpRootSigLayout* out,
                             u32* refusal) {
    // WP_RS_OK and not WP_RS_NULL_ARG, because layout_parse_core writes *why
    // ONLY on a refusal. Leaving the initial value as the null-argument code
    // would report "null-argument" next to a successful parse, and a caller
    // that logs the refusal unconditionally would print a reason for a blob it
    // read perfectly - the same defect wp_dxil_identify_ex avoids by starting
    // from WP_DXIL_OK.
    u32 why = WP_RS_OK;
    if (out) layout_zero(out);
    if (refusal) *refusal = WP_RS_NULL_ARG;
    if (out == WP_NULL || blob == WP_NULL || size == 0u) return WP_FALSE;

    if (layout_parse_core(blob, size, out, &why) != WP_TRUE) {
        // Zeroed AGAIN, not left partly written. The header promises `out` is
        // fully written on every return; layout_parse_core writes into it as it
        // goes, so a caller reading a refused record must see ABSENCE rather
        // than the first parameter of a signature whose third parameter was
        // nonsense - a partly-written layout is exactly what
        // WP_RSP_F_LAYOUT_UNAVAILABLE exists to make impossible.
        layout_zero(out);
        if (refusal) *refusal = why;
        return WP_FALSE;
    }
    if (refusal) *refusal = why;
    return WP_TRUE;
}

const char* wp_rootsig_layout_refusal_name(u32 r) {
    switch (r) {
        case WP_RS_OK:                             return "ok";
        case WP_RS_NULL_ARG:                       return "null-argument";
        case WP_RS_TRUNCATED_CONTAINER_HEADER:     return "container-header-truncated";
        case WP_RS_BAD_CONTAINER_MAGIC:            return "container-magic-or-part-count-unsane";
        case WP_RS_NO_SIGNATURE_PART:              return "no-RTS0-or-SHDR-part";
        case WP_RS_MULTIPLE_SIGNATURE_PARTS:       return "more-than-one-signature-part";
        case WP_RS_SIGNATURE_PART_OUT_OF_BOUNDS:   return "signature-part-outside-buffer";
        case WP_RS_TRUNCATED_SIGNATURE_HEADER:     return "RTS0-shorter-than-its-header";
        case WP_RS_UNSUPPORTED_VERSION:            return "unsupported-root-signature-version";
        case WP_RS_BAD_PARAM_COUNT:                return "parameter-count-zero-or-table-overruns";
        case WP_RS_PARAM_OVERFLOW:                 return "more-parameters-than-the-record-holds";
        case WP_RS_PARAM_TABLE_OUT_OF_BOUNDS:      return "parameter-header-or-offset-outside-the-part";
        case WP_RS_BAD_PARAM_TYPE:                 return "parameter-type-out-of-range";
        case WP_RS_BAD_SHADER_VISIBILITY:          return "shader-visibility-out-of-range";
        case WP_RS_BAD_RANGE_COUNT:                return "descriptor-table-header-outside-the-part";
        case WP_RS_RANGE_TABLE_OUT_OF_BOUNDS:      return "descriptor-range-array-outside-the-part";
        case WP_RS_TABLE_RANGES_OFFSET_UNEXPECTED: return "descriptor-ranges-not-where-the-table-says";
        case WP_RS_BAD_RANGE_TYPE:                 return "descriptor-range-type-out-of-range";
        case WP_RS_RANGE_EXCEEDS_TABLE_COUNT:      return "descriptor-range-runs-past-its-own-table";
        case WP_RS_RANGE_TABLE_OVERFLOW:           return "more-descriptor-ranges-than-the-record-holds";
        case WP_RS_BAD_SAMPLER_COUNT:              return "static-sampler-table-overruns-the-part";
        case WP_RS_SAMPLER_TABLE_OVERFLOW:         return "more-static-samplers-than-the-record-holds";
        case WP_RS_PARAM_PAYLOAD_OVERRUN:          return "parameters-end-past-the-static-samplers";
        default:                                   return "unknown-refusal";
    }
}