// bao-nx (2026-12-22): where each shader container sits in a UE3 game's packages, for the web installer (the page finds
// the player's shaders there; the release carries none). The scan is tools/dmc_ue3_shader_scan.cpp's (GPL-3.0, see its
// head), used as it is; this only writes positions and hashes, never shader bytes. tools/bao_shader_records.py picks the
// smallest set of blocks from the output.
// Build: as dmc_ue3_shader_scan.cpp (its head), with this file in its place and lzxd.c without its pad byte: after an
// odd-sized stored block libmspack skips one byte, and XMemCompress writes none (47 blocks of Batman's packages did not
// unpack, and the scanner gave up on the rest of those packages: 456 shaders missed until 2026-12-22):
//   sed 's/(lzx->block_length & 1))/0)/' lzxd.c > lzxd_xmem.c
//   bao_ue3_shader_index.exe <root> <list file: one path under the root a line> > index.txt
// Lines (tab-separated; "virtual" = the unpacked package):
//   F path size            a file
//   B off comp virt size bits   an LZX block: its place in the file and in the virtual package
//                          (bits 0: stored as it is, -1: did not unpack)
//   H size                 the package's plain head (virtual 0..size = file 0..size)
//   R at len name          a container in the file's own bytes
//   C at len name          a container at a virtual offset
//   N virt comp size bits  a block inside the virtual package (SeekFreeShaderCache); its containers follow:
//   I at len name          a container at an offset of the N block's data
#define main dmc_scan_main
#include "dmc_ue3_shader_scan.cpp"
#undef main

#include <fstream>
#include <functional>

namespace {

void Find(const char *tag, const uint8_t *buf, size_t len) {
  if (len < 0x24)
    return;
  for (size_t i = 0; i + 0x24 <= len; ++i) {
    if (buf[i] != 0x10 || buf[i + 1] != 0x2A || buf[i + 2] != 0x11)
      continue;
    const uint32_t flags = Be32(buf + i), virt = Be32(buf + i + 4), phys = Be32(buf + i + 8);
    const uint32_t ct = Be32(buf + i + 0x10), dt = Be32(buf + i + 0x14), so = Be32(buf + i + 0x18);
    if (virt < 0x24 || virt >= 0x10000 || phys == 0 || phys >= 0x100000 || i + virt + phys > len)
      continue;
    if (ct >= virt || dt >= virt || so < 0x24 || so + 8 > virt)
      continue;
    if (Be32(buf + i + so) + Be32(buf + i + so + 4) != phys)
      continue;
    const size_t n = size_t(virt) + phys;
    std::printf("%s\t%zu\t%zu\t%s_%016llx\n", tag, i, n, (flags & 1u) ? "vs" : "ps",
                static_cast<unsigned long long>(XXH3_64bits(buf + i, n)));
    i += n - 1;
  }
}

// One 0x9E2A83C1 chunk: its blocks unpacked onto vbuf, a B line each. next: the offset after it.
bool Chunk(const std::vector<uint8_t> &d, size_t off, std::vector<uint8_t> &vbuf, size_t *next) {
  if (off + 16 > d.size() || Be32(d.data() + off) != 0x9E2A83C1u)
    return false;
  const uint32_t block = Be32(d.data() + off + 4), total = Be32(d.data() + off + 12);
  if (block == 0 || block > 0x100000 || total == 0 || total > 256u * 1024u * 1024u)
    return false;
  const uint32_t n = (total + block - 1) / block;
  size_t table = off + 16, in = table + size_t(n) * 8;
  if (in > d.size())
    return false;
  const int bits = block <= 0x8000 ? 15 : block <= 0x10000 ? 16 : 17;
  for (uint32_t i = 0; i < n; ++i) {
    const uint32_t c = Be32(d.data() + table + i * 8), u = Be32(d.data() + table + i * 8 + 4);
    if (u == 0 || in + c > d.size())
      return false;
    const size_t at = vbuf.size();
    vbuf.resize(at + u);
    int how = bits;
    if (!DecompXMemBlock(d.data() + in, c, vbuf.data() + at, u, bits)) {
      if (c == u) {  // stored as it is
        std::memcpy(vbuf.data() + at, d.data() + in, u);
        how = 0;
      } else {  // left as zeros, so the blocks after it keep their virtual offsets
        std::memset(vbuf.data() + at, 0, u);
        how = -1;
      }
    }
    std::printf("B\t%zu\t%u\t%zu\t%u\t%d\n", in, c, at, u, how);
    in += c;
  }
  if (next)
    *next = in;
  return true;
}

void NestedCaches(const std::vector<uint8_t> &v, size_t pos_counts) {
  // the summary's counts and offsets, as the scanner reads them
  const uint32_t name_cnt = Be32(v.data() + pos_counts), name_off = Be32(v.data() + pos_counts + 4);
  const uint32_t exp_cnt = Be32(v.data() + pos_counts + 8), exp_off = Be32(v.data() + pos_counts + 12);
  if (name_off >= v.size() || exp_off >= v.size())
    return;
  std::vector<std::string> names;
  size_t p = name_off;
  for (uint32_t i = 0; i < name_cnt && p + 4 <= v.size(); ++i) {
    const int32_t l = Be32s(v.data() + p);
    p += 4;
    std::string s;
    if (l > 0 && p + size_t(l) <= v.size()) {
      s.assign(reinterpret_cast<const char *>(v.data() + p), size_t(l - 1));
      p += size_t(l);
    } else if (l < 0 && p + size_t(-int64_t(l)) * 2 <= v.size()) {
      p += size_t(-int64_t(l)) * 2;
    } else {
      break;
    }
    p += 8;
    names.push_back(std::move(s));
  }
  p = exp_off;
  std::vector<uint8_t> out;
  for (uint32_t i = 0; i < exp_cnt && p + 48 <= v.size(); ++i) {
    p += 12;
    const uint32_t ni = Be32(v.data() + p);
    p += 20;
    const uint32_t sz = Be32(v.data() + p), so = Be32(v.data() + p + 4);
    p += 12;
    if (p + 4 > v.size())
      break;
    p += 4 + size_t(Be32(v.data() + p)) * 4 + 20;
    if (ni >= names.size() || names[ni] != "SeekFreeShaderCache" || uint64_t(so) + sz > v.size())
      continue;
    const uint8_t *sc = v.data() + so;
    if (sz < 24 || Be32(sc) != 0xFFFFFFFFu)
      continue;
    size_t q = 17;
    const uint32_t types = Be32(sc + q);
    q += 4;
    if (types > 2048)
      continue;
    for (uint32_t t = 0; t < types; ++t) {
      if (q + 12 > sz)
        break;
      q += 8;
      const uint32_t nsh = Be32(sc + q);
      q += 4;
      if (nsh > 65536 || q + size_t(nsh) * 24 + 4 > sz)
        break;
      q += size_t(nsh) * 24;
      const uint32_t nch = Be32(sc + q);
      q += 4;
      if (nch > 4096)
        break;
      bool bad = false;
      for (uint32_t c = 0; c < nch; ++c) {
        if (q + 8 > sz) { bad = true; break; }
        const uint32_t cu = Be32(sc + q), cc = Be32(sc + q + 4);
        q += 8;
        if (q + cc > sz || cu == 0 || cu > 32u * 1024u * 1024u) { bad = true; break; }
        out.assign(cu, 0);
        for (int bits : {17, 16, 15}) {
          if (!DecompXMemBlock(sc + q, cc, out.data(), cu, bits))
            continue;
          std::printf("N\t%zu\t%u\t%u\t%d\n", size_t(so) + q, cc, cu, bits);
          Find("I", out.data(), out.size());
          break;
        }
        q += cc;
      }
      if (bad)
        break;
    }
  }
}

void Index(const fs::path &root, const std::string &rel) {
  std::ifstream f(root / rel, std::ios::binary);
  std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  if (d.empty())
    return;
  std::printf("F\t%s\t%zu\n", rel.c_str(), d.size());
  Find("R", d.data(), d.size());
  if (d.size() < 32 || Be32(d.data()) != 0x9E2A83C1u)
    return;
  std::vector<uint8_t> v;
  const uint32_t w1 = Be32(d.data() + 4);
  if (w1 == 0x20000u || w1 == 0x10000u || w1 == 0x8000u) {
    size_t off = 0, next = 0;
    while (off + 16 <= d.size() && Chunk(d, off, v, &next) && next > off)
      off = next;
    Find("C", v.data(), v.size());
    return;
  }
  size_t pos = 12;
  const int32_t flen = Be32s(d.data() + pos);
  pos += 4 + (flen > 0 ? size_t(flen) : size_t(-int64_t(flen)) * 2);
  if (pos + 68 > d.size() || !(Be32(d.data() + pos) & 0x02000000u))
    return;
  const size_t counts = pos + 4;
  pos += 64;
  const uint32_t gens = Be32(d.data() + pos);
  pos += 4;
  if (gens > 64 || pos + size_t(gens) * 12 + 16 > d.size())
    return;
  pos += size_t(gens) * 12 + 8;
  const uint32_t flags = Be32(d.data() + pos), chunks = Be32(d.data() + pos + 4);
  pos += 8;
  if (flags != 4 || chunks == 0 || chunks > 4096 || pos + size_t(chunks) * 16 > d.size())
    return;
  const uint32_t head = Be32(d.data() + pos);
  if (head > d.size())
    return;
  v.assign(d.begin(), d.begin() + head);
  std::printf("H\t%u\n", head);
  for (uint32_t c = 0; c < chunks; ++c)
    if (!Chunk(d, Be32(d.data() + pos + c * 16 + 8), v, nullptr)) {
      std::fprintf(stderr, "%s: chunk %u did not unpack\n", rel.c_str(), c);
      return;
    }
  Find("C", v.data(), v.size());
  NestedCaches(v, counts);
}

}  // namespace

int main(int argc, char **argv) {
  if (argc != 3) {
    std::fprintf(stderr, "usage: bao_ue3_shader_index <root> <list file>\n");
    return 2;
  }
  std::ifstream list(argv[2]);
  std::string line;
  while (std::getline(list, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n'))
      line.pop_back();
    if (!line.empty())
      Index(argv[1], line);
  }
  return 0;
}
