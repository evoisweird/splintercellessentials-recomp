"""Adds addi, vi2s and vrnd* to PSPRecomp (emitted inline, no runtime header changes)."""
import sys
R=sys.argv[1]
def sub(f,a,b):
    s=open(R+f).read(); assert s.count(a)==1,(f,s.count(a),a[:70]); open(R+f,'w').write(s.replace(a,b))
sub('/include/psprecomp/decoder.hpp','    Addiu, Slti,','    Addi, Vi2s, Vrnd, Addiu, Slti,')
sub('/src/decoder.cpp','    case 0x09: d.kind = OpcodeKind::Addiu;','    case 0x08: d.kind = OpcodeKind::Addi; d.mnemonic = "addi"; break;\n    case 0x09: d.kind = OpcodeKind::Addiu;')
sub('/src/decoder.cpp','''        } else if (group == 1u && operation == 18u) {''','''        } else if (group == 1u && operation == 31u) {
            d.kind = OpcodeKind::Vi2s;
            d.mnemonic = "vi2s";
        } else if (group == 1u && operation <= 3u) {
            d.kind = OpcodeKind::Vrnd;
            d.mnemonic = "vrnd";
        } else if (group == 1u && operation == 18u) {''')
sub('/src/program_analysis.cpp','    case OpcodeKind::Addiu:','    case OpcodeKind::Addi:\n    case OpcodeKind::Addiu:')
sub('/tools/codegen_main.cpp','    case psprecomp::OpcodeKind::Addiu: out','''    case psprecomp::OpcodeKind::Addi:
        out << "    { const std::int64_t wide = static_cast<std::int64_t>(static_cast<std::int32_t>(" << reg(d.rs)
            << ")) + (" << imm << ");\\n"
            << "      if (wide != static_cast<std::int32_t>(wide)) { rt.arithmetic_overflow(" << psprecomp::hex32(pc)
            << "u, " << psprecomp::hex32(d.word) << "u); return; }\\n"
            << "      ctx.set_gpr(" << d.rt << ", static_cast<std::uint32_t>(wide)); }\\n";
        break;
    case psprecomp::OpcodeKind::Addiu: out''')
sub('/tools/codegen_main.cpp','    case psprecomp::OpcodeKind::Vx2i: {','''    case psprecomp::OpcodeKind::Vi2s: {
        // Keep the high half of each 32-bit lane and pack lanes in pairs.
        const std::uint32_t length = (((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u)) + 1u;
        out << "    { float vfpu_s[4]{}, vfpu_d[4]{};\\n"
            << "      ctx.read_vfpu_vector(vfpu_s, " << ((d.word >> 8u) & 0x7Fu) << "u, " << length << "u);\\n"
            << "      ctx.apply_vfpu_source_prefix(vfpu_s, " << length << "u, 0u);\\n"
            << "      for (std::uint32_t vfpu_i = 0; vfpu_i < 2u; ++vfpu_i)\\n"
            << "        vfpu_d[vfpu_i] = std::bit_cast<float>((std::bit_cast<std::uint32_t>(vfpu_s[vfpu_i * 2u]) >> 16u) |\\n"
            << "          (std::bit_cast<std::uint32_t>(vfpu_s[vfpu_i * 2u + 1u]) & 0xFFFF0000u));\\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_d, " << (d.word & 0x7Fu) << "u, "
            << (length > 2u ? 2u : 1u) << "u); }\\n";
        break;
    }
    case psprecomp::OpcodeKind::Vrnd: {
        // vrnds (seed) is accepted but ignored: the sequence need not match hardware.
        const std::uint32_t operation = (d.word >> 16u) & 3u;
        const std::uint32_t length = (((d.word >> 7u) & 1u) | (((d.word >> 15u) & 1u) << 1u)) + 1u;
        if (operation == 0u) { out << "    ctx.eat_vfpu_prefixes();\\n"; break; }
        out << "    { static std::uint32_t vfpu_seed = " << psprecomp::hex32(pc) << "u; float vfpu_d[4]{};\\n"
            << "      for (std::uint32_t vfpu_i = 0; vfpu_i < " << length << "u; ++vfpu_i) {\\n"
            << "        vfpu_seed ^= vfpu_seed << 13u; vfpu_seed ^= vfpu_seed >> 17u; vfpu_seed ^= vfpu_seed << 5u;\\n"
            << "        vfpu_d[vfpu_i] = std::bit_cast<float>("
            << (operation == 1u ? "vfpu_seed" : operation == 2u ? "(vfpu_seed >> 9u) | 0x3F800000u" : "(vfpu_seed >> 9u) | 0x40000000u")
            << ");\\n      }\\n"
            << "      ctx.write_vfpu_vector_with_destination_prefix(vfpu_d, " << (d.word & 0x7Fu) << "u, " << length << "u); }\\n";
        break;
    }
    case psprecomp::OpcodeKind::Vx2i: {''')
