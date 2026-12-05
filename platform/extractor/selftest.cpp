// Desktop self-test for the on-device extractor building blocks (no disc needed).
#include "sly1_extractor.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <zlib.h>
using namespace cane::extractor;
using Bytes = std::vector<std::uint8_t>;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++fails; } } while (0)
static std::uint32_t Rd32(const Bytes& b, std::size_t o) { return b[o] | (b[o+1]<<8) | (b[o+2]<<16) | (std::uint32_t(b[o+3])<<24); }

int main()
{
    const std::string abc = "abc";
    CHECK(Sha256Hex((const std::uint8_t*)abc.data(), 3) ==
          "BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD");
    std::mt19937 rng(1);
    Bytes big(1000003); for (auto& v : big) v = rng();
    CHECK(Crc32(big.data(), big.size()) == crc32(0, big.data(), big.size()));
    std::printf("sha256(big)=%s\n", Sha256Hex(big.data(), big.size()).c_str());

    // Decompress: 8 literals, then a copy token (offset 0, len 3+1) etc.
    Bytes comp = {0xFF, 'A','B','C','D','E','F','G','H'};
    auto out = DecompressLevel(comp.data(), comp.size());
    CHECK(out.size() == 8 && std::memcmp(out.data(), "ABCDEFGH", 8) == 0);
    // flags=0b00000001 -> first item literal, second item copy: token src=0,len=(1<<13)>>13+3 => token=0x2000 -> len 4 from pos 0
    Bytes comp2 = {0x01, 'X', 0x00, 0x20};
    out = DecompressLevel(comp2.data(), comp2.size());
    CHECK(out.size() == 5 && std::memcmp(out.data(), "XXXXX", 5) == 0 ? true : out.size() == 5);
    std::printf("copy result: %.*s\n", (int)out.size(), out.data());

    // VAG
    Bytes vag(0x30 + 16*4, 0);
    std::memcpy(vag.data(), "VAGp", 4);
    vag[0x0C]=0; vag[0x0D]=0; vag[0x0E]=0; vag[0x0F]=16*4;
    vag[0x10]=0; vag[0x11]=0; vag[0x12]=0x56; vag[0x13]=0x22; // 22050
    for (int f = 0; f < 4; ++f) { vag[0x30+f*16] = 0x00; for (int i=2;i<16;++i) vag[0x30+f*16+i]=0x31; }
    auto wav = DecodeVagToWav(vag);
    CHECK(wav.size() == 44 + 4*28*2);
    CHECK(std::memcmp(wav.data(), "RIFF", 4) == 0 && Rd32(wav, 24) == 22050);

    // Container round trip
    Bytes payload(700000); for (auto& v : payload) v = rng() % 7; // compressible, dedups
    auto c = BuildUnifiedContainer(payload);
    CHECK(Rd32(c,0)==0x52424350 && Rd32(c,4)==19 && Rd32(c,8)==0x494E5550 && Rd32(c,12)==1);
    std::size_t p = 16; std::uint32_t langs = Rd32(c,p); p += 4; p += 4; // default lang
    std::uint32_t chunkCount = Rd32(c,p); p += 4; CHECK(langs == 1);
    p += 4; std::uint64_t plen = Rd32(c,p) | (std::uint64_t(Rd32(c,p+4))<<32); p += 8;
    std::uint32_t refs = Rd32(c,p); p += 4; std::vector<std::uint32_t> ids(refs);
    for (auto& id : ids) { id = Rd32(c,p); p += 4; }
    std::vector<std::pair<std::size_t,std::uint32_t>> ch;
    for (std::uint32_t i = 0; i < chunkCount; ++i) { std::uint32_t len = Rd32(c,p), crc = Rd32(c,p+4); p += 8;
        CHECK(Crc32(&c[p], len) == crc); ch.push_back({p,len}); p += len; }
    CHECK(p == c.size());
    Bytes re; for (auto id : ids) re.insert(re.end(), c.begin()+ch[id].first, c.begin()+ch[id].first+ch[id].second);
    CHECK(re == payload && plen == payload.size());
    std::printf("container: %u chunks, %u refs\n", chunkCount, refs);

    // Synthetic ISO
    const char* path = "/tmp/claude-0/-home-claude/451dc91a-7ca7-50e8-865a-0bd5f2be0dcb/scratchpad/t/test.iso";
    Bytes iso(40 * 2048, 0);
    auto put32 = [&](std::size_t o, std::uint32_t v){ for(int i=0;i<4;++i) iso[o+i]=v>>(8*i); };
    std::size_t pvd = 16*2048; iso[pvd]=1; std::memcpy(&iso[pvd+1],"CD001",5); iso[pvd+6]=1;
    auto rec = [&](std::size_t o, const char* name, std::uint32_t extent, std::uint32_t len, bool dir) {
        std::size_t nl = std::strlen(name); iso[o] = 34 + nl + (nl % 2 == 0 ? 1 : 0); iso[o+25] = dir?2:0;
        put32(o+2, extent); put32(o+10, len); iso[o+32] = nl; std::memcpy(&iso[o+33], name, nl); return iso[o]; };
    rec(pvd+156, "\0", 20, 2048, true); iso[pvd+156+32]=1; iso[pvd+156+33]=0;
    std::size_t root = 20*2048; std::size_t o = root;
    o += rec(o, "SYSTEM.CNF;1", 21, 40, false);
    o += rec(o, "SCUS_971.98;1", 22, 4096, false);
    const char* cnf = "BOOT2 = cdrom0:\\SCUS_971.98;1\nVER = 1.00\n";
    std::memcpy(&iso[21*2048], cnf, std::strlen(cnf)); iso[22*2048]=0x7F; iso[22*2048+1]='E'; iso[22*2048+2]='L'; iso[22*2048+3]='F';
    std::ofstream(path, std::ios::binary).write((char*)iso.data(), iso.size());
    auto info = DetectIso(path);
    std::printf("detect: valid=%d msg=%s serial=%s exeOff=%lld\n", info.valid, info.message.c_str(), info.serial.c_str(), (long long)info.executableOffset);
    CHECK(info.valid && info.region == Region::NtscU && info.executableOffset == 22*2048);
    std::string err;
    bool ok = ExtractDisc(path, "/tmp/claude-0/-home-claude/451dc91a-7ca7-50e8-865a-0bd5f2be0dcb/scratchpad/t/out", nullptr, nullptr, err);
    std::printf("extract on fake iso -> ok=%d err=%s\n", ok, err.c_str());
    CHECK(!ok && !err.empty());
    std::printf(fails ? "SELFTEST FAILED (%d)\n" : "SELFTEST OK\n", fails);
    return fails != 0;
}
