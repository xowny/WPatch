// rootsig_driver.cpp - runs the project's OWN RTS0 reader over the oracle's blob
// and prints what it recovered, in the oracle's text format.
//
// WHY THIS EXISTS. tools/rootsig_oracle.cpp produces ground truth by a route
// that cannot be self-consistent: it hands a D3D12_ROOT_SIGNATURE_DESC to
// Microsoft's D3D12SerializeRootSignature and renders the expected answer from
// the SAME desc. Nothing in that path parses anything, so the expected text is
// known by construction rather than by agreement.
//
// This program is the other half. It reads the blob BYTES back through
// src/dxil/'s wp_rootsig_layout_parse and prints what the reader recovered. The
// checker then compares the two texts.
//
// The distinction is the one G29/G30 already record for this repo: two parsers
// agreeing proves nothing, because they can share a blind spot. A parser
// agreeing with a struct literal cannot, because no parsing was involved in
// producing the thing it agrees with.
//
// It also prints the refusal name on failure. A reader that refused would
// otherwise be indistinguishable from one that recovered nothing, which is the
// "refused every blob" failure the reader's own header warns about.
//
// usage: rootsig_driver <blob.bin>
//   reads the raw blob fixture, parses it, prints the layout to stdout
//   exit 0 = parsed, exit 1 = refused (the reason is on stdout), exit 2 = usage

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "../src/dxil/dxil_container.h"

namespace {

// The oracle's spelling of each root parameter type. Deliberately its own table
// rather than the reader's: if the driver reused a name the reader also uses,
// a disagreement about the VALUE could hide behind agreement about the NAME.
const char* KindName(u32 type) {
    switch (type) {
        case 0u: return "table";       // D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE
        case 1u: return "constants";   // D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS
        case 2u: return "cbv";         // D3D12_ROOT_PARAMETER_TYPE_CBV
        case 3u: return "descriptor";  // D3D12_ROOT_PARAMETER_TYPE_SRV
        case 4u: return "uav";         // D3D12_ROOT_PARAMETER_TYPE_UAV
        default: return "?";
    }
}

// RAW BYTES, deliberately not hex. The blob CreateRootSignature was handed is a
// byte buffer, so a fixture that re-encodes it as text would test the hex
// decoder as much as the layout reader - and a decoder bug would read as a
// layout bug. This is the same shape as the blob itself.
bool ReadBlob(const char* path, std::vector<unsigned char>* out) {
    FILE* fp = nullptr;
    if (fopen_s(&fp, path, "rb") != 0 || !fp) return false;
    unsigned char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), fp)) > 0)
        out->insert(out->end(), buf, buf + n);
    const bool bad = ferror(fp) != 0;
    fclose(fp);
    return !bad && !out->empty();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: rootsig_driver <blob.hex>\n");
        return 2;
    }
    std::vector<unsigned char> blob;
    if (!ReadBlob(argv[1], &blob)) {
        std::fprintf(stderr, "rootsig_driver: could not read the blob from %s\n",
                     argv[1]);
        return 2;
    }

    WpRootSigLayout layout;
    u32 refusal = WP_RS_OK;
    const BOOL ok = wp_rootsig_layout_parse(
        static_cast<const u8*>(blob.data()),
        static_cast<u32>(blob.size()), &layout, &refusal);

    if (!ok) {
        // The refusal NAME is the payload here. A reader that refused every blob
        // scores the same as a correct one unless the reason is printed.
        std::printf("REFUSED %s\n", wp_rootsig_layout_refusal_name(refusal));
        return 1;
    }

    // Version and fourcc. The blob's part tag is not re-derived here - the reader
    // reports the parsed version, and the oracle pins part_fourcc=RTS0 - so a
    // version disagreement shows up as a text difference rather than being
    // silently normalised away.
    // The reader reports the ENUM (1_0 = 1, 1_1 = 2). Print it the way a person
    // writes the version, and print something UNMAPPED for anything else rather
    // than folding an unknown value into "1.0" - a version this driver silently
    // rounded down to 1.0 would compare equal to the wrong fixture.
    if (layout.version == 1u) {
        std::printf("version=1.0\n");
    } else if (layout.version == 2u) {
        std::printf("version=1.1\n");
    } else {
        std::printf("version=UNMAPPED_ENUM_%u\n", layout.version);
    }
    std::printf("part_fourcc=RTS0\n");
    std::printf("num_parameters=%u\n", layout.param_count);

    // A DESCRIPTOR TABLE'S REGISTER LIVES IN ITS RANGES, NOT ON THE PARAMETER.
    // This is the one place a driver can be wrong in a way that looks like the
    // reader being wrong, so it is spelled out:
    //
    //   In D3D12_ROOT_PARAMETER a descriptor table is identified by its POSITION
    //   in the signature. There is no register on the table itself - the
    //   registers are properties of the ranges inside it. The RTS0 v1 record is
    //   the same shape: a table stores a pointer to its range array, not a
    //   register. So WpRootSigLayoutParam::base_register is 0 for a table, and
    //   the register is ranges[p.range_first].base_register.
    //
    //   Printing p.base_register for a table produced 0/0 for every table, which
    //   HAPPENS to be correct for a table whose range is at register 0 in space
    //   0 and wrong for every other one. A fixture whose only table sits at 0/0
    //   would have passed that driver. This one does not.
    for (u32 i = 0; i < layout.param_count && i < WP_RS_LAYOUT_MAX_PARAMS; ++i) {
        const WpRootSigLayoutParam& p = layout.params[i];
        char buf[320];
        const char* count_name = nullptr;
        u32 reg = p.base_register;
        u32 space = p.register_space;
        u32 count = p.count;

        if (p.type == 0u) {                      // DESCRIPTOR_TABLE
            count_name = "num_desc";
            if (p.range_count > 0u && p.range_first < WP_RS_LAYOUT_MAX_RANGES) {
                const WpRootSigLayoutRange& r = layout.ranges[p.range_first];
                reg   = r.base_register;
                space = r.register_space;
                count = r.num_descriptors;
            } else {
                // No range to read: say so rather than printing 0/0, which is
                // indistinguishable from a range genuinely at register 0.
                std::snprintf(buf, sizeof(buf),
                              "param[%u] kind=table ptype=%u visibility=%u "
                              "NO_RANGE range_count=%u range_first=%u\n",
                              i, p.type, p.visibility, p.range_count, p.range_first);
                std::printf("%s", buf);
                continue;
            }
        } else if (p.type == 1u) {               // 32BIT_CONSTANTS
            count_name = "num_32bit";
        }
        // 2/3/4 (CBV/SRV/UAV) carry no count in the wire format, so the expected
        // text omits the pair entirely rather than printing a placeholder that
        // reads like a value.

        if (count_name != nullptr) {
            std::snprintf(buf, sizeof(buf),
                          "param[%u] kind=%s ptype=%u visibility=%u "
                          "range_register=%u range_space=%u %s=%u\n",
                          i, KindName(p.type), p.type, p.visibility,
                          reg, space, count_name, count);
        } else {
            std::snprintf(buf, sizeof(buf),
                          "param[%u] kind=%s ptype=%u visibility=%u "
                          "range_register=%u range_space=%u\n",
                          i, KindName(p.type), p.type, p.visibility, reg, space);
        }
        std::printf("%s", buf);
    }

    // Every range, so the ranges are compared rather than inferred from the
    // parameters. The oracle's expected text does not list these yet; this line
    // exists so the reader's range recovery is VISIBLE instead of assumed, and
    // the oracle is expected to grow the matching section.
    for (u32 i = 0; i < layout.range_count && i < WP_RS_LAYOUT_MAX_RANGES; ++i) {
        const WpRootSigLayoutRange& r = layout.ranges[i];
        std::printf("range[%u] range_type=%u num_desc=%u base_register=%u "
                    "register_space=%u\n",
                    i, r.range_type, r.num_descriptors, r.base_register,
                    r.register_space);
    }
    return 0;
}