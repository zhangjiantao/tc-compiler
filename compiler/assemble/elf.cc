/* elf.cc - ELF64 x86_64 relocatable objects -> blob (contract in elf.hh / common.hh).
 *
 * Layout: [.text][.rdata][.data][.bss][code stubs][GOT slots], each aligned to its
 * section alignment. Only PC-relative references exist inside the code/data sections,
 * so the blob stays valid when the game memcpy's it to an arbitrary executable buffer.
 */
#include "assemble/elf.hh"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

namespace tc {
namespace {

/* x86_64 ELF relocation types we accept. */
constexpr uint32_t kRX8664None = 0;
constexpr uint32_t kRX8664_64 = 1;
constexpr uint32_t kRX8664PC32 = 2;
constexpr uint32_t kRX8664PLT32 = 4;
constexpr uint32_t kRX8664GOTPCREL = 9;
constexpr uint32_t kRX8664GOTPCRELX = 41;
constexpr uint32_t kRX8664RexGOTPCRELX = 42;

struct Reloc {
  uint32_t offset = 0;
  uint32_t sym = 0;
  uint32_t type = 0;
  int64_t addend = 0;
};

struct Section {
  std::string name;
  uint64_t size = 0;
  std::vector<uint8_t> data;
  std::vector<Reloc> relocs;
  uint32_t align = 16;
  uint32_t sh_type = 0;
  uint64_t sh_flags = 0;
};

struct Sym {
  std::string name;
  int32_t sec = 0; /* 1-based; 0 = undefined; -1 = absolute */
  uint64_t value = 0;
  bool is_global = false;
};

struct Obj {
  std::string name;
  std::vector<Section> secs;
  std::vector<Sym> syms;
};

uint32_t r16(const uint8_t *p) { return p[0] | (uint32_t(p[1]) << 8); }
uint32_t r32(const uint8_t *p) {
  return p[0] | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) |
         (uint32_t(p[3]) << 24);
}
uint64_t r64(const uint8_t *p) {
  return uint64_t(r32(p)) | (uint64_t(r32(p + 4)) << 32);
}

bool read_cstr(const std::vector<uint8_t> &b, size_t off, std::string &out) {
  if (off >= b.size())
    return false;
  out.clear();
  while (off < b.size() && b[off] != 0)
    out.push_back(char(b[off++]));
  return true;
}

bool parse_elf64(const ObjectFile &f, Obj &o, std::string &err) {
  const std::vector<uint8_t> &b = f.bytes;
  if (b.size() < 64) {
    err = "fewer than 64 bytes: not ELF64";
    return false;
  }
  if (b[0] != 0x7F || b[1] != 'E' || b[2] != 'L' || b[3] != 'F') {
    err = "bad ELF magic";
    return false;
  }
  if (b[4] != 2 || b[5] != 1) {
    err = "only little-endian ELF64 is supported";
    return false;
  }
  if (r16(&b[18]) != 62) {
    err = "machine is not EM_X86_64 (62)";
    return false;
  }

  const uint64_t shoff = r64(&b[40]);
  const uint32_t shentsize = r16(&b[58]);
  const uint32_t shnum = r16(&b[60]);
  const uint32_t shstrndx = r16(&b[62]);
  if (shnum == 0 || shentsize < 64) {
    err = "invalid ELF section header table";
    return false;
  }
  if (shoff + uint64_t(shnum) * shentsize > b.size()) {
    err = "ELF section header table out of bounds";
    return false;
  }
  if (shstrndx >= shnum) {
    err = "ELF shstrndx out of bounds";
    return false;
  }

  auto shdr = [&](uint32_t idx) -> const uint8_t * {
    return &b[shoff + uint64_t(idx) * shentsize];
  };
  const uint8_t *shstr_hdr = shdr(shstrndx);
  const uint64_t shstr_off = r64(shstr_hdr + 24);
  const uint64_t shstr_sz = r64(shstr_hdr + 32);
  if (shstr_off + shstr_sz > b.size()) {
    err = "ELF shstrtab out of bounds";
    return false;
  }

  o.name = f.name;
  o.secs.resize(shnum);
  uint32_t symtab_idx = UINT32_MAX;
  for (uint32_t i = 0; i < shnum; ++i) {
    const uint8_t *sh = shdr(i);
    const uint32_t name_off = r32(sh + 0);
    const uint32_t sh_type = r32(sh + 4);
    const uint64_t sh_flags = r64(sh + 8);
    const uint64_t sh_offset = r64(sh + 24);
    const uint64_t sh_size = r64(sh + 32);
    const uint64_t sh_align = r64(sh + 48);

    Section &s = o.secs[i];
    if (i > 0 && name_off < shstr_sz)
      read_cstr(b, shstr_off + name_off, s.name);
    s.size = sh_size;
    s.align = sh_align > 0 ? uint32_t(sh_align) : 1u;
    s.sh_type = sh_type;
    s.sh_flags = sh_flags;
    if (sh_type == 2)
      symtab_idx = i; /* SHT_SYMTAB */
    if (sh_type != 8 && sh_type != 0 && sh_size > 0) {
      if (sh_offset + sh_size > b.size()) {
        err = "ELF section out of bounds: " + s.name;
        return false;
      }
      s.data.assign(b.begin() + sh_offset, b.begin() + sh_offset + sh_size);
    }
  }

  if (symtab_idx != UINT32_MAX) {
    const uint8_t *sym_sh = shdr(symtab_idx);
    const uint64_t sym_off = r64(sym_sh + 24);
    const uint64_t sym_sz = r64(sym_sh + 32);
    const uint32_t str_idx = r32(sym_sh + 40);
    const uint64_t entsz = r64(sym_sh + 56) ? r64(sym_sh + 56) : 24u;
    if (str_idx >= shnum) {
      err = "ELF symtab strtab out of bounds";
      return false;
    }
    const uint8_t *str_sh = shdr(str_idx);
    const uint64_t str_off = r64(str_sh + 24);
    const uint64_t str_sz = r64(str_sh + 32);
    if (sym_off + sym_sz > b.size() || str_off + str_sz > b.size()) {
      err = "ELF symtab out of bounds";
      return false;
    }
    const uint64_t nsym = sym_sz / entsz;
    o.syms.reserve(nsym);
    for (uint64_t i = 0; i < nsym; ++i) {
      const uint8_t *sp = &b[sym_off + i * entsz];
      const uint32_t st_name = r32(sp + 0);
      const uint8_t st_info = sp[4];
      const uint16_t st_shndx = uint16_t(r16(sp + 6));
      const uint64_t st_value = r64(sp + 8);
      const uint8_t bind = st_info >> 4;
      const uint8_t type = st_info & 0xF;

      Sym s;
      if (st_name != 0 && st_name < str_sz) {
        read_cstr(b, str_off + st_name, s.name);
      } else if (type == 3 && st_shndx < shnum) {
        s.name = o.secs[st_shndx].name;
      }
      s.value = st_value;
      if (st_shndx == 0)
        s.sec = 0;
      else if (st_shndx >= 0xFF00)
        s.sec = -1;
      else
        s.sec = int32_t(st_shndx) + 1;
      s.is_global = (bind != 0);
      o.syms.push_back(std::move(s));
    }
  }

  for (uint32_t i = 0; i < shnum; ++i) {
    const uint8_t *sh = shdr(i);
    const uint32_t sh_type = r32(sh + 4);
    if (sh_type != 4)
      continue; /* SHT_RELA */
    const uint64_t rel_off = r64(sh + 24);
    const uint64_t rel_sz = r64(sh + 32);
    const uint32_t target_sec = r32(sh + 44);
    const uint64_t entsz = r64(sh + 56) ? r64(sh + 56) : 24u;
    if (target_sec >= shnum)
      continue;
    if (rel_off + rel_sz > b.size()) {
      err = "ELF RELA out of bounds";
      return false;
    }
    const uint64_t nrel = rel_sz / entsz;
    for (uint64_t r = 0; r < nrel; ++r) {
      const uint8_t *rp = &b[rel_off + r * entsz];
      const uint64_t r_offset = r64(rp + 0);
      const uint64_t r_info = r64(rp + 8);
      const int64_t r_addend = static_cast<int64_t>(r64(rp + 16));
      const uint32_t sym = uint32_t(r_info >> 32);
      const uint32_t rtype = uint32_t(r_info & 0xFFFFFFFFu);
      if (rtype == kRX8664None)
        continue;
      o.secs[target_sec].relocs.push_back(
          Reloc{uint32_t(r_offset), sym, rtype, r_addend});
    }
  }
  return true;
}

enum class Cls { Text, RData, Data, Bss, Drop };

Cls classify(const Section &s) {
  const std::string &n = s.name;
  if (n.empty() || n.rfind(".comment", 0) == 0 || n.rfind(".note", 0) == 0 ||
      n.rfind(".eh_frame", 0) == 0 || n.rfind(".debug", 0) == 0 ||
      n.rfind(".llvm", 0) == 0)
    return Cls::Drop;
  /* Only SHF_ALLOC (0x2) sections enter the runtime blob. */
  if ((s.sh_flags & 0x2u) == 0)
    return Cls::Drop;
  if (n.rfind(".text", 0) == 0 || (s.sh_flags & 0x4u) != 0)
    return Cls::Text;
  if (s.sh_type == 8 || n.rfind(".bss", 0) == 0)
    return Cls::Bss;
  if (n.rfind(".rodata", 0) == 0 || n.rfind(".rdata", 0) == 0 ||
      (s.sh_flags & 0x1u) == 0)
    return Cls::RData;
  return Cls::Data;
}

const char *cls_name(Cls c) {
  switch (c) {
  case Cls::Text:
    return "text";
  case Cls::RData:
    return "rdata";
  case Cls::Data:
    return "data";
  case Cls::Bss:
    return "bss";
  case Cls::Drop:
    return "";
  }
  return "";
}

uint64_t align_up(uint64_t v, uint64_t a) {
  return (a > 1) ? ((v + a - 1) & ~(a - 1)) : v;
}

void write_u32(std::vector<uint8_t> &buf, size_t off, uint32_t v) {
  buf[off + 0] = uint8_t(v & 0xFF);
  buf[off + 1] = uint8_t((v >> 8) & 0xFF);
  buf[off + 2] = uint8_t((v >> 16) & 0xFF);
  buf[off + 3] = uint8_t((v >> 24) & 0xFF);
}

void write_u64(std::vector<uint8_t> &buf, size_t off, uint64_t v) {
  for (int i = 0; i < 8; ++i)
    buf[off + i] = uint8_t((v >> (8 * i)) & 0xFF);
}

bool is_got_reloc(uint32_t rtype) {
  return rtype == kRX8664GOTPCREL || rtype == kRX8664GOTPCRELX ||
         rtype == kRX8664RexGOTPCRELX;
}

} // namespace

AsmResult assemble_elf(const std::vector<ObjectFile> &files,
                       std::string_view entry_symbol, ExternResolver &resolver,
                       const AsmOptions &opt) {
  AsmResult res;
  std::vector<Obj> objs(files.size());
  for (size_t i = 0; i < files.size(); ++i) {
    std::string err;
    if (!parse_elf64(files[i], objs[i], err)) {
      res.status = AsmStatus::BadObject;
      res.detail = files[i].name + ": " + err;
      return res;
    }
    for (const auto &s : objs[i].secs) {
      if (s.name == ".debug_line") {
        res.debug_line_objs.push_back(uint32_t(i));
        break;
      }
    }
  }

  struct Placed {
    size_t obj = 0;
    size_t sec = 0;
    Cls cls = Cls::Drop;
    uint64_t off = 0;
  };
  std::vector<Placed> placed;
  std::vector<std::vector<int64_t>> sec_off(objs.size());
  for (size_t i = 0; i < objs.size(); ++i)
    sec_off[i].assign(objs[i].secs.size(), -1);

  uint64_t cursor = 0;
  const Cls order[] = {Cls::Text, Cls::RData, Cls::Data, Cls::Bss};
  for (Cls c : order) {
    const uint64_t cls_start = cursor;
    for (size_t i = 0; i < objs.size(); ++i) {
      for (size_t s = 0; s < objs[i].secs.size(); ++s) {
        const Section &sec = objs[i].secs[s];
        if (classify(sec) != c)
          continue;
        cursor = align_up(cursor, std::max<uint32_t>(sec.align, 1u));
        sec_off[i][s] = int64_t(cursor);
        placed.push_back(Placed{i, s, c, cursor});
        res.sections.push_back(AsmResult::SectionPlacement{
            uint32_t(i), uint32_t(s + 1), sec.name, cls_name(c), cursor,
            sec.size, std::max<uint32_t>(sec.align, 1u)});
        cursor += sec.size;
      }
    }
    const uint64_t cls_size = cursor - cls_start;
    if (c == Cls::Text)
      res.text_size = cls_size;
    else if (c == Cls::RData)
      res.rdata_size = cls_size;
    else if (c == Cls::Data)
      res.data_size = cls_size;
    else if (c == Cls::Bss)
      res.bss_size = cls_size;
  }

  res.body_end = cursor;
  res.stubs_base = cursor;

  /* Global symbol table: name -> offset from code start. */
  std::unordered_map<std::string, uint64_t> globals;
  for (size_t i = 0; i < objs.size(); ++i) {
    for (const Sym &sym : objs[i].syms) {
      if (!sym.is_global || sym.sec <= 0 || sym.name.empty())
        continue;
      const size_t sidx = size_t(sym.sec - 1);
      if (sidx >= objs[i].secs.size() || sec_off[i][sidx] < 0)
        continue;
      globals.emplace(sym.name, uint64_t(sec_off[i][sidx]) + sym.value);
    }
  }

  auto entry_it = globals.find(std::string(entry_symbol));
  if (entry_it == globals.end()) {
    res.status = AsmStatus::UndefinedSymbol;
    res.detail = "entry symbol not found: " + std::string(entry_symbol);
    return res;
  }
  const uint64_t entry_off = entry_it->second;

  /* Allocate code stubs (12 bytes: movabs rax, imm64; jmp rax) and GOT slots (8 bytes). */
  struct StubEntry {
    std::string name;
    uint64_t target = 0;
    uint64_t off = 0;
  };
  std::unordered_map<std::string, size_t> code_stub_idx;
  std::vector<StubEntry> code_stubs;
  std::unordered_map<std::string, size_t> got_slot_idx;
  std::vector<StubEntry> got_slots;

  auto get_code_stub = [&](const std::string &name, uint64_t &out_off) -> bool {
    auto it = code_stub_idx.find(name);
    if (it != code_stub_idx.end()) {
      out_off = code_stubs[it->second].off;
      return true;
    }
    uint64_t addr = 0;
    if (!resolver.resolve(name, addr)) {
      res.status = AsmStatus::UndefinedSymbol;
      res.detail = "undefined symbol: " + name;
      return false;
    }
    const size_t idx = code_stubs.size();
    code_stub_idx.emplace(name, idx);
    code_stubs.push_back(StubEntry{name, addr, 0});
    out_off = idx; /* patched after layout */
    return true;
  };

  auto get_got_slot = [&](const std::string &name, uint64_t &out_idx) -> bool {
    auto it = got_slot_idx.find(name);
    if (it != got_slot_idx.end()) {
      out_idx = it->second;
      return true;
    }
    uint64_t addr = 0;
    if (!resolver.resolve(name, addr)) {
      res.status = AsmStatus::UndefinedSymbol;
      res.detail = "undefined GOT symbol: " + name;
      return false;
    }
    const size_t idx = got_slots.size();
    got_slot_idx.emplace(name, idx);
    got_slots.push_back(StubEntry{name, addr, 0});
    out_idx = idx;
    return true;
  };

  /* Pass 1: discover all external stubs/GOT slots needed by placed sections. */
  for (const Placed &p : placed) {
    const Obj &o = objs[p.obj];
    const Section &sec = o.secs[p.sec];
    for (const Reloc &rel : sec.relocs) {
      if (rel.sym >= o.syms.size()) {
        res.status = AsmStatus::BadObject;
        res.detail = o.name + ": relocation symbol index out of bounds";
        return res;
      }
      const Sym &sym = o.syms[rel.sym];
      if (is_got_reloc(rel.type)) {
        if (sym.sec == 0 && globals.find(sym.name) == globals.end()) {
          uint64_t dummy = 0;
          if (!get_got_slot(sym.name, dummy))
            return res;
        }
        continue;
      }
      if (rel.type != kRX8664_64 && rel.type != kRX8664PC32 &&
          rel.type != kRX8664PLT32) {
        res.status = AsmStatus::UnsupportedReloc;
        char buf[128];
        std::snprintf(buf, sizeof buf, "%s(%s+0x%x): unsupported ELF reloc %u",
                      o.name.c_str(), sec.name.c_str(), rel.offset, rel.type);
        res.detail = buf;
        return res;
      }
      if (sym.sec == 0 && globals.find(sym.name) == globals.end()) {
        uint64_t dummy = 0;
        if (!get_code_stub(sym.name, dummy))
          return res;
      }
    }
  }

  /* Finalize stub and GOT slot offsets. */
  cursor = align_up(cursor, 16);
  res.stubs_base = cursor;
  for (StubEntry &st : code_stubs) {
    st.off = cursor;
    res.stubs.push_back(StubRef{cursor, st.name});
    cursor += 12;
  }
  cursor = align_up(cursor, 8);
  res.slots_base = cursor;
  for (StubEntry &sl : got_slots) {
    sl.off = cursor;
    res.stubs.push_back(StubRef{cursor, sl.name});
    cursor += 8;
  }
  res.stub_count = uint32_t(code_stubs.size() + got_slots.size());

  const uint64_t total_len = 8 + cursor;
  if (total_len > opt.max_blob) {
    res.status = AsmStatus::TooLarge;
    res.detail = "assembled blob exceeds max_blob";
    return res;
  }

  /* Build blob: [8-byte header][body][stubs][GOT slots]. */
  std::vector<uint8_t> out(size_t(total_len), 0);
  const uint64_t header = total_len | (1ull << 62);
  write_u64(out, 0, header);

  for (const Placed &p : placed) {
    const Section &sec = objs[p.obj].secs[p.sec];
    if (!sec.data.empty()) {
      std::memcpy(out.data() + 8 + p.off, sec.data.data(), sec.data.size());
    }
  }

  /* Emit code stubs: 48 B8 <imm64> FF E0 (movabs rax, target; jmp rax). */
  for (const StubEntry &st : code_stubs) {
    uint8_t *dst = out.data() + 8 + st.off;
    dst[0] = 0x48;
    dst[1] = 0xB8;
    write_u64(out, size_t(8 + st.off + 2), st.target);
    dst[10] = 0xFF;
    dst[11] = 0xE0;
  }
  for (const StubEntry &sl : got_slots) {
    write_u64(out, size_t(8 + sl.off), sl.target);
  }

  /* Pass 2: apply relocations. */
  for (const Placed &p : placed) {
    const Obj &o = objs[p.obj];
    const Section &sec = o.secs[p.sec];
    for (const Reloc &rel : sec.relocs) {
      const Sym &sym = o.syms[rel.sym];
      const uint64_t place = p.off + rel.offset;
      if (place + (rel.type == kRX8664_64 ? 8 : 4) > cursor) {
        res.status = AsmStatus::BadObject;
        res.detail = o.name + ": relocation offset out of section bounds";
        return res;
      }

      if (is_got_reloc(rel.type)) {
        auto git = got_slot_idx.find(sym.name);
        if (git != got_slot_idx.end()) {
          const int64_t disp =
              int64_t(got_slots[git->second].off) + rel.addend - int64_t(place);
          if (disp < INT32_MIN || disp > INT32_MAX) {
            res.status = AsmStatus::TooLarge;
            res.detail = "GOT relocation displacement overflow";
            return res;
          }
          write_u32(out, size_t(8 + place), uint32_t(int32_t(disp)));
          ++res.reloc_count;
          continue;
        }
        res.status = AsmStatus::UnsupportedReloc;
        res.detail = o.name + ": internal GOTPCREL unsupported for " + sym.name;
        return res;
      }

      uint64_t sym_val = 0;
      bool is_abs_ext = false;
      if (sym.sec > 0) {
        const size_t sidx = size_t(sym.sec - 1);
        if (sidx >= o.secs.size() || sec_off[p.obj][sidx] < 0) {
          res.status = AsmStatus::BadObject;
          res.detail = o.name + ": symbol references dropped section";
          return res;
        }
        sym_val = uint64_t(sec_off[p.obj][sidx]) + sym.value;
      } else if (sym.sec == -1) {
        sym_val = sym.value;
        is_abs_ext = true;
      } else {
        auto it = globals.find(sym.name);
        if (it != globals.end()) {
          sym_val = it->second;
        } else {
          auto sit = code_stub_idx.find(sym.name);
          if (sit == code_stub_idx.end()) {
            res.status = AsmStatus::UndefinedSymbol;
            res.detail = "undefined symbol: " + sym.name;
            return res;
          }
          if (rel.type == kRX8664_64) {
            sym_val = code_stubs[sit->second].target;
            is_abs_ext = true;
          } else {
            sym_val = code_stubs[sit->second].off;
          }
        }
      }

      if (rel.type == kRX8664_64) {
        if (!is_abs_ext) {
          res.status = AsmStatus::UnsupportedReloc;
          res.detail =
              o.name + ": internal R_X86_64_64 breaks position-independence (" +
              sym.name + ")";
          return res;
        }
        write_u64(out, size_t(8 + place),
                  uint64_t(int64_t(sym_val) + rel.addend));
      } else {
        /* R_X86_64_PC32 / R_X86_64_PLT32: S + A - P */
        const int64_t disp =
            int64_t(sym_val) + rel.addend - int64_t(place);
        if (disp < INT32_MIN || disp > INT32_MAX) {
          res.status = AsmStatus::TooLarge;
          res.detail = "PC32 relocation displacement overflow";
          return res;
        }
        write_u32(out, size_t(8 + place), uint32_t(int32_t(disp)));
      }
      ++res.reloc_count;
    }
  }

  res.blob.bytes = std::move(out);
  res.blob.entry_off = entry_off;
  res.status = AsmStatus::Ok;
  return res;
}

} // namespace tc
