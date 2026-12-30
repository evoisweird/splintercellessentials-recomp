"""Local fixes to PSPRecomp (applied once; result is saved as patches/psprecomp.patch)."""
import sys
R=sys.argv[1]
def sub(f,a,b):
    s=open(R+f).read(); assert s.count(a)==1,(f,s.count(a),a[:60]); open(R+f,'w').write(s.replace(a,b))
sub('/tools/codegen_main.cpp','''                                 << "    return;\\n";
                            continue;
''','''                                 << "    return;\\n";
                            break; // the block ends here; `continue` re-emitted this pc forever
''')
P='/src/program_analysis.cpp'
sub(P,'''    std::sort(ranges.begin(), ranges.end(), [](const auto &a, const auto &b) { return a.start < b.start; });
    return ranges;
''','''    std::sort(ranges.begin(), ranges.end(), [](const auto &a, const auto &b) { return a.start < b.start; });

    // Statically linked titles often use one R+X segment for code *and* data.
    // When section headers survive, only SHF_EXECINSTR sections are code.
    std::vector<ExecutableRange> code;
    for (const auto &section : elf.sections()) {
        if (section.type != 1u || (section.flags & 4u) == 0u || section.size < 4u) continue;
        const std::uint32_t start = elf.section_runtime_address(section, load_base);
        const std::uint32_t end = start + (section.size & ~3u);
        const bool inside = std::any_of(ranges.begin(), ranges.end(),
            [&](const auto &range) { return start >= range.start && end <= range.end; });
        if (inside) code.push_back({start, end});
    }
    if (code.empty()) return ranges;
    std::sort(code.begin(), code.end(), [](const auto &a, const auto &b) { return a.start < b.start; });
    std::vector<ExecutableRange> merged;
    for (const auto &range : code) {
        if (!merged.empty() && range.start <= merged.back().end)
            merged.back().end = std::max(merged.back().end, range.end);
        else
            merged.push_back(range);
    }
    return merged;
''')
sub(P,'''std::map<std::uint32_t, std::string> collect_initial_seeds(''','''// Function symbols, when the title shipped with .symtab intact.
void collect_symbol_functions(const Elf32Image &elf, std::uint32_t load_base,
                              const std::vector<ExecutableRange> &ranges,
                              std::map<std::uint32_t, std::string> &seeds) {
    const auto &bytes = elf.bytes();
    const auto word = [&](std::size_t at) {
        return static_cast<std::uint32_t>(bytes[at]) | (static_cast<std::uint32_t>(bytes[at + 1u]) << 8u) |
               (static_cast<std::uint32_t>(bytes[at + 2u]) << 16u) | (static_cast<std::uint32_t>(bytes[at + 3u]) << 24u);
    };
    for (const auto &section : elf.sections()) {
        if (section.type != 2u) continue;
        for (std::size_t at = section.offset; at + 16u <= std::size_t{section.offset} + section.size; at += 16u) {
            if ((bytes[at + 12u] & 0xFu) != 2u || (bytes[at + 14u] | bytes[at + 15u]) == 0u) continue;
            const std::uint32_t value = word(at + 4u);
            add_seed(seeds, ranges, elf.is_psp_prx() ? value + load_base : value, "symbol_function");
        }
    }
}

// Non-relocatable (ET_EXEC) images carry no relocation records, so vtables,
// callback tables and switch tables are found by scanning initialized data.
void collect_static_data_code_pointers(const Elf32Image &elf, const GuestMemory &memory,
                                       const std::vector<ExecutableRange> &ranges,
                                       std::map<std::uint32_t, std::string> &seeds) {
    if (elf.is_psp_prx()) return;
    for (const auto &section : elf.sections()) {
        if (section.type != 1u || (section.flags & 2u) == 0u || (section.flags & 4u) != 0u) continue;
        for (std::uint32_t at = (section.address + 3u) & ~3u; at + 4u <= section.address + section.size; at += 4u)
            add_seed(seeds, ranges, memory.load32(at), "static_data_code_pointer");
    }
}

std::map<std::uint32_t, std::string> collect_initial_seeds(''')
sub(P,'''    add_seed(seeds, ranges, entry, "elf_entry");
''','''    add_seed(seeds, ranges, entry, "elf_entry");
    collect_symbol_functions(elf, load_base, ranges, seeds);
    collect_static_data_code_pointers(elf, memory, ranges, seeds);
''')
