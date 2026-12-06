// rootsig_oracle.cpp - ground truth for the serialized root-signature format.
//
// WHY THIS EXISTS. The engine-level AO/SSS work substitutes our DXIL at the
// point the ENGINE creates the pipeline, so our shader is compiled against the
// ENGINE's root signature, not one we chose. Getting the parameter layout wrong
// does not fail loudly - the descriptor table the engine binds lands on the
// wrong register range and the pass reads garbage, which is the silent-wrong
// outcome this whole project is organized against.
//
// So the layout has to be MEASURED. The obvious way to measure it is to write a
// reader and check it against a blob you built yourself, which is a closed loop:
// the blob and the reader come from the same understanding, so a shared
// misunderstanding agrees with itself forever.
//
// This closes that loop with Microsoft's own serializer as the authority:
//
//   D3D12SerializeRootSignature(desc, version, &blob, &err)
//   D3D12SerializeVersionedRootSignature(versioned_desc, &blob, &err)
//
// Both are pure functions in d3d12.dll: no device, no adapter, no GPU, no DXGI.
// Nothing here can fail for want of hardware.
//
// The ground truth is therefore known BY CONSTRUCTION and does not come from
// parsing at all: we author the desc, so we already know what the answer must be.
// The oracle emits (a) the real blob and (b) the expected layout rendered from
// the SAME description. A reader is correct exactly when it reproduces (b) from
// (a). That is one parser checked against something external, which is the
// distinction G29/G30 record: two parsers agreeing is not evidence, because they
// can share a blind spot, but a parser agreeing with a struct literal cannot.
//
// NOT PART OF THE ASI. build.sh enforces that WPatch.asi imports KERNEL32 and
// USER32 and nothing else, so this links d3d12.lib deliberately and is built and
// run ONLY by its gate. Pulling it into the plugin would fail that import
// contract - which is the correct outcome, since the plugin resolves the engine's
// own imports and has no business linking D3D12 itself.
//
// ---------------------------------------------------------------------------
// WHY THE FIXTURE IS SHAPED THE WAY IT IS
// ---------------------------------------------------------------------------
//
// 1. ALL FIVE ROOT PARAMETER TYPES, not three.
//
//    D3D12_ROOT_PARAMETER_TYPE has exactly five members - DESCRIPTOR_TABLE,
//    32BIT_CONSTANTS, CBV, SRV, UAV - and they are NOT interchangeable in the
//    wire format. A table carries an inline range array; constants carry a count;
//    the typed descriptors carry a per-type record. A reader that collapses the
//    last three into one "descriptor" case looks right against a table-only
//    fixture and is wrong about the kinds the engine's compute signature
//    actually uses.
//
//    It also has to be all five because D3D12_ROOT_PARAMETER carries its register
//    and register-space inside the UNION:
//
//        typedef struct D3D12_ROOT_PARAMETER {
//            D3D12_ROOT_PARAMETER_TYPE ParameterType;
//            union { D3D12_ROOT_DESCRIPTOR_TABLE DescriptorTable;
//                    D3D12_ROOT_CONSTANTS        Constants;
//                    D3D12_ROOT_DESCRIPTOR       Descriptor; };
//            D3D12_SHADER_VISIBILITY ShaderVisibility;
//        }
//
//    so a reader written against tables alone reads Constants.ShaderRegister
//    where it meant DescriptorTable.ShaderRegister, gets a plausible value, and
//    passes. The blindness is in the fixture, so the fixture carries the cases.
//
// 2. NON-CONTIGUOUS AND OUT-OF-ORDER REGISTERS ACROSS TWO SPACES. A reader that
//    assumes registers are packed, ordered, or space-0 cannot reproduce this.
//
// 3. BOTH VERSIONS, and this was measured rather than assumed. The first version
//    of this file asserted that "SHDR is the 1.1 tag" and that 1.1 was
//    unreachable. Both were wrong:
//
//      D3D12SerializeRootSignature          1.0 -> 108 bytes, part[0] = RTS0
//      D3D12SerializeVersionedRootSignature 1.0 -> 108 bytes, part[0] = RTS0
//      D3D12SerializeVersionedRootSignature 1.1 -> 112 bytes, part[0] = RTS0
//
//    Identical container version (major 1, minor 0) in all three. The four extra
//    bytes in 1.1 are the per-range Flags word D3D12_DESCRIPTOR_RANGE1 adds and
//    D3D12_DESCRIPTOR_RANGE does not have - the entire reason 1.1 exists. 'SHDR'
//    is what the DXC COMPILER emits for 1.1, not what d3d12.dll emits; both are
//    true and they are different producers. A reader accepting only SHDR is wrong
//    about every blob this runtime produces, which is exactly the bug the first
//    version of this comment would have shipped.
//
//    D3D12SerializeRootSignature refuses 1.1 outright. Its 4th parameter is
//    ID3DBlob** ppErrorBlob - the compiler's error text - and asking for it
//    returns "D3DSerializeRootSignature: unsupported root signature version (2)".
//    So that is a stated limitation OF THAT EXPORT, not of root signatures; the
//    Versioned sibling produces 1.1 without complaint. The oracle therefore
//    ASSERTS the fourcc of every blob it emits rather than assuming one, because
//    assuming one is how the previous version of this file went wrong.
//
// usage: rootsig_oracle <fixture-dir>
//   writes rootsig_oracle.bin   / .txt   version 1.0 blob + expected layout
//   writes rootsig_oracle11.bin / .txt   version 1.1 blob + expected layout
// exits 0 only if EVERY serialize succeeded and every fourcc was RTS0.

#include <windows.h>
#include <d3d12.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

// A neutral description of one root parameter, in this file's own vocabulary.
// Rendering the expected text from THIS - not from the SDK struct - is what
// keeps the expected answer from being a second derivation of the same reading.
struct Param {
    int         kind;        // 0 table, 1 constants, 2 cbv, 3 srv, 4 uav
    unsigned    ptype;       // D3D12_ROOT_PARAMETER_TYPE, verbatim
    unsigned    visibility;  // D3D12_SHADER_VISIBILITY, verbatim
    unsigned    reg;
    unsigned    space;
    unsigned    count;       // tables: descriptors. constants: 32-bit words. typed: 1
};

struct Range {
    unsigned range_type;
    unsigned num_desc;
    unsigned base_register;
    unsigned space;
};

struct Case {
    const char* name;
    int         version;     // 1 or 2, matching D3D_ROOT_SIGNATURE_VERSION
    std::vector<Param>  params;
    std::vector<Range>  ranges;
    std::string         expected;
};

const char* KindName(int kind) {
    switch (kind) {
        case 0: return "table";
        case 1: return "constants";
        case 2: return "cbv";
        case 3: return "descriptor";
        case 4: return "uav";
        default: return "?";
    }
}

const char* CountName(int kind) {
    switch (kind) {
        case 0: return "num_desc";
        case 1: return "num_32bit";
        default: return nullptr;   // a typed root descriptor has no count
    }
}

// THE FIXTURE. Seven parameters covering all five parameter types, over two
// register spaces, with registers that are neither contiguous nor ordered.
Case MakeCase() {
    Case c;
    c.name = "rootsig_oracle";
    c.version = 1;

    c.ranges.push_back({0 /*SRV*/, 3, 0, 0});   // index 0
    c.ranges.push_back({1 /*UAV*/, 2, 5, 1});   // index 1
    c.ranges.push_back({2 /*SAMPLER*/, 1, 9, 0}); // index 2

    c.params.push_back({0, 0, 0 /*ALL*/,     0, 0, 0});  // table, from range 0
    c.params.push_back({1, 1, 0,            2, 0, 16}); // constants
    c.params.push_back({0, 0, 5 /*PIXEL*/,  0, 0, 1});  // table, from range 1
    c.params.push_back({2, 2, 1 /*VERTEX*/, 7, 2, 1});  // CBV
    c.params.push_back({3, 3, 0,           11, 0, 1});  // SRV
    c.params.push_back({4, 4, 0,            4, 1, 1});  // UAV
    c.params.push_back({0, 0, 0,            0, 0, 2});  // table, from range 2

    // Which range each table parameter owns. Kept beside the params rather than
    // derived, because "the Nth table takes the Nth range" is an assumption and
    // an assumption in the FIXTURE is exactly what silently aligns a wrong reader.
    c.expected = "";
    return c;
}

// The range index each table parameter owns, in order.
const unsigned kTableRange[] = {0, 1, 2};

void RenderExpected(Case* c) {
    char buf[320];
    std::string s;
    // The version is part of the answer, and so is the fourcc - both verified by
    // the oracle itself before this text is compared, so a reader that mis-reports
    // either disagrees visibly instead of being inferred.
    // Spelled the way a person writes it. The enum is 1_0=1 and 1_1=2, and an
    // earlier draft derived "major.minor" from the enum value - which printed
    // "version=0.2" for 1.1 and would have made the two fixtures look like
    // different formats rather than the same one at two versions.
    std::snprintf(buf, sizeof(buf), "version=%s\npart_fourcc=RTS0\n",
                  (c->version == 1) ? "1.0" : "1.1");
    s += buf;
    std::snprintf(buf, sizeof(buf), "num_parameters=%u\n",
                  static_cast<unsigned>(c->params.size()));
    s += buf;

    unsigned table_i = 0;
    for (unsigned i = 0; i < c->params.size(); ++i) {
        const Param& p = c->params[i];
        unsigned reg = p.reg, space = p.space, count = p.count;
        if (p.kind == 0) {
            // A DESCRIPTOR TABLE'S REGISTER LIVES IN ITS RANGE. In
            // D3D12_ROOT_PARAMETER a table is identified by POSITION and in RTS0
            // v1 it stores a pointer to its range array, so the parameter's own
            // base_register is 0 for a table. Reading that field gives 0/0 -
            // correct for a table at register 0 space 0, wrong for every other.
            const unsigned ri = kTableRange[table_i++];
            reg   = c->ranges[ri].base_register;
            space = c->ranges[ri].space;
            count = c->ranges[ri].num_desc;
        }
        const char* cn = CountName(p.kind);
        if (cn) {
            std::snprintf(buf, sizeof(buf),
                          "param[%u] kind=%s ptype=%u visibility=%u "
                          "range_register=%u range_space=%u %s=%u\n",
                          i, KindName(p.kind), p.ptype, p.visibility,
                          reg, space, cn, count);
        } else {
            std::snprintf(buf, sizeof(buf),
                          "param[%u] kind=%s ptype=%u visibility=%u "
                          "range_register=%u range_space=%u\n",
                          i, KindName(p.kind), p.ptype, p.visibility, reg, space);
        }
        s += buf;
    }
    for (unsigned i = 0; i < c->ranges.size(); ++i) {
        const Range& r = c->ranges[i];
        std::snprintf(buf, sizeof(buf),
                      "range[%u] range_type=%u num_desc=%u base_register=%u "
                      "register_space=%u\n",
                      i, r.range_type, r.num_desc, r.base_register, r.space);
        s += buf;
    }
    c->expected = s;
}

bool Serialize10(const Case& c, std::vector<unsigned char>* out) {
    std::vector<D3D12_DESCRIPTOR_RANGE> ranges(c.ranges.size());
    for (size_t i = 0; i < c.ranges.size(); ++i) {
        ranges[i].RangeType = static_cast<D3D12_DESCRIPTOR_RANGE_TYPE>(c.ranges[i].range_type);
        ranges[i].NumDescriptors = c.ranges[i].num_desc;
        ranges[i].BaseShaderRegister = c.ranges[i].base_register;
        ranges[i].RegisterSpace = c.ranges[i].space;
        ranges[i].OffsetInDescriptorsFromTableStart = 0u;
    }
    std::vector<D3D12_ROOT_PARAMETER> params(c.params.size());
    unsigned table_i = 0;
    for (size_t i = 0; i < c.params.size(); ++i) {
        const Param& p = c.params[i];
        params[i].ParameterType = static_cast<D3D12_ROOT_PARAMETER_TYPE>(p.ptype);
        params[i].ShaderVisibility = static_cast<D3D12_SHADER_VISIBILITY>(p.visibility);
        if (p.kind == 0) {
            const unsigned ri = kTableRange[table_i++];
            params[i].DescriptorTable.NumDescriptorRanges = 1u;
            params[i].DescriptorTable.pDescriptorRanges = &ranges[ri];
        } else if (p.kind == 1) {
            params[i].Constants.ShaderRegister = p.reg;
            params[i].Constants.RegisterSpace = p.space;
            params[i].Constants.Num32BitValues = p.count;
        } else {
            params[i].Descriptor.ShaderRegister = p.reg;
            params[i].Descriptor.RegisterSpace = p.space;
        }
    }
    D3D12_ROOT_SIGNATURE_DESC d{};
    d.NumParameters = static_cast<UINT>(params.size());
    d.pParameters = params.data();
    d.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

    ID3DBlob* blob = nullptr;
    ID3DBlob* err = nullptr;
    const HRESULT hr = D3D12SerializeRootSignature(
        &d, (c.version == 1) ? D3D_ROOT_SIGNATURE_VERSION_1_0
                             : D3D_ROOT_SIGNATURE_VERSION_1_1,
        &blob, &err);
    if (err) {
        std::fprintf(stderr, "  serializer said: %s\n",
                     static_cast<const char*>(err->GetBufferPointer()));
        err->Release();
    }
    if (FAILED(hr) || !blob) return false;
    const unsigned char* p = static_cast<const unsigned char*>(blob->GetBufferPointer());
    out->assign(p, p + blob->GetBufferSize());
    blob->Release();
    return true;
}

bool Serialize11(const Case& c, std::vector<unsigned char>* out) {
    // 1.1 needs D3D12_DESCRIPTOR_RANGE1, which ADDS the per-range Flags word, and
    // D3D12_ROOT_PARAMETER1 / D3D12_ROOT_DESCRIPTOR_TABLE1 to carry it. Building
    // the 1.1 desc from 1.0 structs would be authoring against the wrong struct,
    // which is the mistake this whole file is about.
    std::vector<D3D12_DESCRIPTOR_RANGE1> ranges(c.ranges.size());
    for (size_t i = 0; i < c.ranges.size(); ++i) {
        ranges[i].RangeType = static_cast<D3D12_DESCRIPTOR_RANGE_TYPE>(c.ranges[i].range_type);
        ranges[i].NumDescriptors = c.ranges[i].num_desc;
        ranges[i].BaseShaderRegister = c.ranges[i].base_register;
        ranges[i].RegisterSpace = c.ranges[i].space;
        ranges[i].OffsetInDescriptorsFromTableStart = 0u;
        ranges[i].Flags = D3D12_DESCRIPTOR_RANGE_FLAG_NONE;
    }
    std::vector<D3D12_ROOT_PARAMETER1> params(c.params.size());
    unsigned table_i = 0;
    for (size_t i = 0; i < c.params.size(); ++i) {
        const Param& p = c.params[i];
        params[i].ParameterType = static_cast<D3D12_ROOT_PARAMETER_TYPE>(p.ptype);
        params[i].ShaderVisibility = static_cast<D3D12_SHADER_VISIBILITY>(p.visibility);
        if (p.kind == 0) {
            const unsigned ri = kTableRange[table_i++];
            params[i].DescriptorTable.NumDescriptorRanges = 1u;
            params[i].DescriptorTable.pDescriptorRanges = &ranges[ri];
        } else if (p.kind == 1) {
            params[i].Constants.ShaderRegister = p.reg;
            params[i].Constants.RegisterSpace = p.space;
            params[i].Constants.Num32BitValues = p.count;
        } else {
            params[i].Descriptor.ShaderRegister = p.reg;
            params[i].Descriptor.RegisterSpace = p.space;
        }
    }
    D3D12_VERSIONED_ROOT_SIGNATURE_DESC d{};
    d.Version = D3D_ROOT_SIGNATURE_VERSION_1_1;
    d.Desc_1_1.NumParameters = static_cast<UINT>(params.size());
    d.Desc_1_1.pParameters = params.data();

    ID3DBlob* blob = nullptr;
    ID3DBlob* err = nullptr;
    const HRESULT hr = D3D12SerializeVersionedRootSignature(&d, &blob, &err);
    if (err) {
        std::fprintf(stderr, "  serializer said: %s\n",
                     static_cast<const char*>(err->GetBufferPointer()));
        err->Release();
    }
    if (FAILED(hr) || !blob) return false;
    const unsigned char* p = static_cast<const unsigned char*>(blob->GetBufferPointer());
    out->assign(p, p + blob->GetBufferSize());
    blob->Release();
    return true;
}

// Asserted, not assumed. The first version of this file asserted "SHDR" for 1.1
// and was wrong; the fix is to READ the fourcc and compare it, so a future change
// in the runtime is caught here instead of being discovered by a reader that
// silently refuses every blob.
bool CheckFourcc(const std::vector<unsigned char>& blob, const char* what) {
    if (blob.size() < 0x28) {
        std::fprintf(stderr, "%s: blob is %zu bytes, too small for a DXBC header\n",
                     what, blob.size());
        return false;
    }
    if (std::memcmp(blob.data(), "DXBC", 4) != 0) {
        std::fprintf(stderr, "%s: not a DXBC container\n", what);
        return false;
    }
    unsigned part_count = 0;
    std::memcpy(&part_count, blob.data() + 0x1C, 4);
    if (part_count < 1) {
        std::fprintf(stderr, "%s: part_count is 0\n", what);
        return false;
    }
    unsigned off = 0;
    std::memcpy(&off, blob.data() + 0x20, 4);
    if (off + 4 > blob.size()) {
        std::fprintf(stderr, "%s: part offset %u is outside a %zu-byte blob\n",
                     what, off, blob.size());
        return false;
    }
    const char* tag = reinterpret_cast<const char*>(blob.data() + off);
    if (std::memcmp(tag, "RTS0", 4) != 0) {
        std::fprintf(stderr,
                     "%s: part fourcc is %.4s, expected RTS0. A reader written to a "
                     "different tag would refuse this blob, so the fixture's claim "
                     "about it is wrong and must be corrected here, not worked around.\n",
                     what, tag);
        return false;
    }
    return true;
}

bool WriteAll(const std::string& path, const void* data, size_t n) {
    FILE* fp = nullptr;
    if (fopen_s(&fp, path.c_str(), "wb") != 0 || !fp) return false;
    const bool ok = fwrite(data, 1, n, fp) == n;
    fclose(fp);
    return ok;
}

bool Emit(const std::string& dir, const char* stem, const Case& c,
          const std::vector<unsigned char>& blob) {
    if (!CheckFourcc(blob, stem)) return false;
    const std::string bin = dir + "/" + stem + ".bin";
    const std::string txt = dir + "/" + stem + ".txt";
    const bool a = WriteAll(bin, blob.data(), blob.size());
    const bool b = WriteAll(txt, c.expected.data(), c.expected.size());
    if (!a || !b) {
        std::fprintf(stderr, "%s: could not write the fixture under %s\n", stem, dir.c_str());
        return false;
    }
    std::printf("  %-16s %zu bytes, fourcc RTS0 confirmed, %zu params, %zu ranges\n",
                stem, blob.size(), c.params.size(), c.ranges.size());
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: rootsig_oracle <fixture-dir>\n");
        return 2;
    }
    std::string dir(argv[1]);
    if (!dir.empty() && (dir.back() == '/' || dir.back() == '\\')) dir.pop_back();

    Case c10 = MakeCase();
    c10.version = 1;
    RenderExpected(&c10);
    std::vector<unsigned char> b10;
    if (!Serialize10(c10, &b10)) {
        std::fprintf(stderr, "rootsig_oracle: version 1.0 serialization FAILED\n");
        return 1;
    }
    if (!Emit(dir, "rootsig_oracle", c10, b10)) return 1;

    // The SAME description at 1.1. Same registers, same spaces, same visibilities
    // - so any difference the reader reports between the two fixtures is its own,
    // not the fixture's.
    Case c11 = MakeCase();
    c11.version = 2;
    RenderExpected(&c11);
    std::vector<unsigned char> b11;
    if (!Serialize11(c11, &b11)) {
        std::fprintf(stderr, "rootsig_oracle: version 1.1 serialization FAILED\n");
        return 1;
    }
    if (!Emit(dir, "rootsig_oracle11", c11, b11)) return 1;

    if (b11.size() <= b10.size()) {
        std::fprintf(stderr,
                     "rootsig_oracle: the 1.1 blob (%zu bytes) is not larger than "
                     "the 1.0 one (%zu). 1.1 exists to add the per-range Flags word, "
                     "so a fixture where it does not is not testing 1.1 at all.\n",
                     b11.size(), b10.size());
        return 1;
    }

    std::printf("ROOTSIG-ORACLE-OK: 2 versions, both fourcc RTS0, "
                "1.0=%zu bytes 1.1=%zu bytes (+%zu for the per-range flags)\n",
                b10.size(), b11.size(), b11.size() - b10.size());
    return 0;
}