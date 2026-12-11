// See sly1_extractor.h. Faithful port of the File Extractor's C# services; where
// the C# has a quirk (table layouts, hex formats, file names) it is kept on
// purpose because the game loads these files by name.

#include "sly1_extractor.h"

#include "BrxWalker.h" // File Extractor GUI/NativeTools/BrxRebuilder

#include <algorithm>
#include <array>
#include <cctype>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <unordered_map>

namespace fs = std::filesystem;

namespace cane::extractor
{
namespace
{
using Bytes = std::vector<std::uint8_t>;

constexpr int kSectorSize = 0x800;
constexpr int kLevelCount = 46;
constexpr int kLevelInfoSize = 44;
constexpr int kChunkSize = 0x2000;
constexpr int kMaxMatch = 10;
constexpr std::uint32_t kMaxCompressedLevel = 256u * 1024u * 1024u;
constexpr std::uint32_t kElfVirtualBase = 0x00100000;
constexpr std::uint32_t kElfFileBase = 0x1000;
constexpr std::uint32_t kLevelTableVa = 0x00247AF0, kSoundTableVa = 0x00244F40,
    kCommentaryTableVa = 0x00248748, kAmbientTableVa = 0x002482D8,
    kCutsceneTableVa = 0x00248490, kPromptVa = 0x0026A118;
constexpr std::uint32_t kSplashSector = 0xC8F03, kSplashSize = 0xAB4004;

struct Cancelled {};

std::uint32_t Le32(const std::uint8_t* d)
{
    return d[0] | (d[1] << 8) | (d[2] << 16) | (static_cast<std::uint32_t>(d[3]) << 24);
}
std::uint32_t Be32(const std::uint8_t* d)
{
    return (static_cast<std::uint32_t>(d[0]) << 24) | (d[1] << 16) | (d[2] << 8) | d[3];
}
std::uint16_t Be16(const std::uint8_t* d) { return static_cast<std::uint16_t>((d[0] << 8) | d[1]); }

void Put32(Bytes& out, std::uint32_t v)
{
    for (int i = 0; i < 4; ++i)
        out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
void Put64(Bytes& out, std::uint64_t v)
{
    for (int i = 0; i < 8; ++i)
        out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
}
void Put16(Bytes& out, std::uint16_t v)
{
    out.push_back(static_cast<std::uint8_t>(v));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
}

std::string Hex(std::uint64_t v, int width = 0)
{
    char text[24];
    std::snprintf(text, sizeof(text), "%0*" PRIX64, width, v);
    return text;
}

// ---------------------------------------------------------------------------
// Disc image access
// ---------------------------------------------------------------------------
class IsoFile
{
public:
    explicit IsoFile(const fs::path& path) : stream_(path, std::ios::binary)
    {
        if (!stream_)
            throw std::runtime_error("The ISO could not be opened.");
        stream_.seekg(0, std::ios::end);
        length_ = static_cast<std::int64_t>(stream_.tellg());
        stream_.clear();
    }
    std::int64_t Length() const { return length_; }

    bool TryReadAt(std::int64_t offset, std::size_t size, Bytes& out)
    {
        if (offset < 0 || offset > length_ || static_cast<std::int64_t>(size) > length_ - offset)
            return false;
        out.resize(size);
        stream_.clear();
        stream_.seekg(offset, std::ios::beg);
        if (size != 0)
            stream_.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size));
        return static_cast<std::size_t>(stream_.gcount()) == size;
    }
    Bytes ReadAt(std::int64_t offset, std::size_t size)
    {
        Bytes out;
        if (!TryReadAt(offset, size, out))
            throw std::runtime_error("The data points outside the ISO (is the image complete?).");
        return out;
    }

private:
    std::ifstream stream_;
    std::int64_t length_ = 0;
};

std::int64_t VaOffset(std::int64_t exeOffset, std::uint32_t va)
{
    return exeOffset + static_cast<std::int64_t>(va - kElfVirtualBase) + kElfFileBase;
}

bool ReadExeString(IsoFile& iso, std::int64_t exeOffset, std::uint32_t va, std::string& out)
{
    if (va < kElfVirtualBase)
        return false;
    const std::int64_t at = VaOffset(exeOffset, va);
    Bytes block;
    const std::int64_t available = iso.Length() - at;
    if (at < 0 || available <= 0)
        return false;
    const std::size_t want = static_cast<std::size_t>(std::min<std::int64_t>(256, available));
    if (!iso.TryReadAt(at, want, block))
        return false;
    out.clear();
    for (std::size_t i = 0; i < block.size(); ++i)
    {
        if (block[i] == 0)
            return true;
        out.push_back(static_cast<char>(block[i]));
    }
    return false;
}

std::string SanitizeFileName(std::string name)
{
    for (char& c : name)
    {
        const unsigned char u = static_cast<unsigned char>(c);
        if (c == '<' || c == '>' || c == ':' || c == '"' || c == '/' || c == '\\' || c == '|' ||
            c == '?' || c == '*' || u < 0x20 || u == 0x7F)
            c = '_';
    }
    while (!name.empty() && (name.back() == ' ' || name.back() == '.'))
        name.pop_back();
    const bool blank = std::all_of(name.begin(), name.end(),
        [](unsigned char c) { return std::isspace(c) != 0; });
    return blank ? "Unnamed Level" : name;
}

std::string EpisodeName(std::uint32_t levelId)
{
    switch (levelId >> 8)
    {
    case 1: return "Tide of Terror";
    case 2: return "Sunset Snake Eyes";
    case 3: return "Vicious Voodoo";
    case 4: return "Fire in the sky";
    case 5: return "The Cold Heart of Hate";
    default: return "";
    }
}

void WriteFile(const fs::path& path, const std::uint8_t* data, std::size_t size)
{
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
        throw std::runtime_error("Could not write " + path.string());
    if (size != 0)
        out.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    out.flush();
    if (!out)
        throw std::runtime_error("Could not write " + path.string() + " (is the device full?)");
}
void WriteFile(const fs::path& path, const Bytes& bytes)
{
    WriteFile(path, bytes.data(), bytes.size());
}
void WriteText(const fs::path& path, const std::string& text, bool append = false)
{
    std::ofstream out(path, std::ios::binary | (append ? std::ios::app : std::ios::trunc));
    if (!out)
        throw std::runtime_error("Could not write " + path.string());
    out << text;
}

// ---------------------------------------------------------------------------
// SHA-256 (public domain style implementation) and CRC-32
// ---------------------------------------------------------------------------
struct Sha256
{
    std::uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                          0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    std::uint64_t length = 0;
    std::uint8_t buffer[64];
    std::size_t used = 0;

    static std::uint32_t Rotr(std::uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

    void Block(const std::uint8_t* p)
    {
        static const std::uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        std::uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = Be32(p + 4 * i);
        for (int i = 16; i < 64; ++i)
        {
            const std::uint32_t s0 = Rotr(w[i - 15], 7) ^ Rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = Rotr(w[i - 2], 17) ^ Rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        std::uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i)
        {
            const std::uint32_t s1 = Rotr(e, 6) ^ Rotr(e, 11) ^ Rotr(e, 25);
            const std::uint32_t ch = (e & f) ^ (~e & g);
            const std::uint32_t t1 = hh + s1 + ch + k[i] + w[i];
            const std::uint32_t s0 = Rotr(a, 2) ^ Rotr(a, 13) ^ Rotr(a, 22);
            const std::uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            const std::uint32_t t2 = s0 + maj;
            hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }

    void Update(const std::uint8_t* data, std::size_t size)
    {
        length += size;
        while (size > 0)
        {
            const std::size_t take = std::min(size, sizeof(buffer) - used);
            std::memcpy(buffer + used, data, take);
            used += take; data += take; size -= take;
            if (used == sizeof(buffer))
            {
                Block(buffer);
                used = 0;
            }
        }
    }

    std::array<std::uint8_t, 32> Finish()
    {
        const std::uint64_t bits = length * 8;
        const std::uint8_t one = 0x80, zero = 0;
        Update(&one, 1);
        while (used != 56)
            Update(&zero, 1);
        std::uint8_t tail[8];
        for (int i = 0; i < 8; ++i)
            tail[i] = static_cast<std::uint8_t>(bits >> (56 - 8 * i));
        Update(tail, 8);
        std::array<std::uint8_t, 32> out{};
        for (int i = 0; i < 8; ++i)
        {
            out[4 * i] = static_cast<std::uint8_t>(h[i] >> 24);
            out[4 * i + 1] = static_cast<std::uint8_t>(h[i] >> 16);
            out[4 * i + 2] = static_cast<std::uint8_t>(h[i] >> 8);
            out[4 * i + 3] = static_cast<std::uint8_t>(h[i]);
        }
        return out;
    }
};

// ---------------------------------------------------------------------------
// ADPCM / WAV / PSS
// ---------------------------------------------------------------------------
std::vector<std::int16_t> DecodeAdpcm(const std::uint8_t* data, std::size_t size)
{
    static const int filters[5][2] = {{0, 0}, {60, 0}, {115, -52}, {98, -55}, {122, -60}};
    std::vector<std::int16_t> pcm;
    pcm.reserve(size * 2);
    int h1 = 0, h2 = 0;
    for (std::size_t offset = 0; offset + 16 <= size; offset += 16)
    {
        const std::uint8_t* frame = data + offset;
        const int predictor = frame[0] >> 4;
        const int shift = frame[0] & 15;
        if (predictor >= 5)
            continue;
        bool end = frame[0] == 0 && frame[1] == 1;
        for (int i = 2; end && i < 16; ++i)
            end = frame[i] == 0x77;
        if (end)
            break;
        for (int i = 0; i < 28; ++i)
        {
            const int packed = frame[2 + i / 2];
            int nibble = (i & 1) != 0 ? packed >> 4 : packed & 15;
            if (nibble >= 8)
                nibble -= 16;
            int sample = (nibble * 4096) >> shift; // (nibble << 12) >> shift without UB on negatives
            sample += (h1 * filters[predictor][0] + h2 * filters[predictor][1] + 32) >> 6;
            sample = std::clamp(sample, -32768, 32767);
            h2 = h1;
            h1 = sample;
            pcm.push_back(static_cast<std::int16_t>(sample));
        }
    }
    return pcm;
}

std::vector<std::int16_t> DecodePcm(const Bytes& data, bool littleEndian)
{
    std::vector<std::int16_t> samples(data.size() / 2);
    for (std::size_t i = 0; i < samples.size(); ++i)
    {
        const std::uint16_t v = littleEndian
            ? static_cast<std::uint16_t>(data[2 * i] | (data[2 * i + 1] << 8))
            : static_cast<std::uint16_t>((data[2 * i] << 8) | data[2 * i + 1]);
        samples[i] = static_cast<std::int16_t>(v);
    }
    return samples;
}

Bytes WriteWav(const std::vector<std::int16_t>& left, const std::vector<std::int16_t>* right,
    int channels, std::uint32_t rate)
{
    const std::size_t frames = channels == 2 ? std::min(left.size(), right != nullptr ? right->size() : 0)
                                             : left.size();
    if (frames == 0)
        throw std::runtime_error("Audio decoder produced no samples.");
    const std::uint32_t dataSize = static_cast<std::uint32_t>(frames * channels * 2);
    Bytes out;
    out.reserve(44 + dataSize);
    const auto tag = [&](const char* s) { out.insert(out.end(), s, s + 4); };
    tag("RIFF"); Put32(out, 36 + dataSize); tag("WAVE"); tag("fmt "); Put32(out, 16);
    Put16(out, 1); Put16(out, static_cast<std::uint16_t>(channels)); Put32(out, rate);
    Put32(out, rate * static_cast<std::uint32_t>(channels) * 2);
    Put16(out, static_cast<std::uint16_t>(channels * 2)); Put16(out, 16);
    tag("data"); Put32(out, dataSize);
    for (std::size_t i = 0; i < frames; ++i)
    {
        Put16(out, static_cast<std::uint16_t>(left[i]));
        if (channels == 2)
            Put16(out, static_cast<std::uint16_t>((*right)[i]));
    }
    return out;
}

long FindBytes(const Bytes& data, const char* pattern, std::size_t patternSize, std::size_t start = 0)
{
    if (data.size() < patternSize)
        return -1;
    for (std::size_t i = start; i + patternSize <= data.size(); ++i)
        if (std::memcmp(data.data() + i, pattern, patternSize) == 0)
            return static_cast<long>(i);
    return -1;
}

// ---------------------------------------------------------------------------
// ISO9660 directory parsing (port of Sly1IsoDetector)
// ---------------------------------------------------------------------------
struct DirRecord
{
    std::uint32_t extent = 0;
    std::uint32_t length = 0;
    bool isDirectory = false;
    std::string name;
};

std::string NormalizeIsoName(std::string name)
{
    const auto trim = [](std::string& s) {
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
        std::size_t i = 0;
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        s.erase(0, i);
    };
    trim(name);
    std::replace(name.begin(), name.end(), '/', '\\');
    const std::size_t sep = name.rfind('\\');
    if (sep != std::string::npos)
        name = name.substr(sep + 1);
    const std::size_t ver = name.find(';');
    if (ver != std::string::npos)
        name = name.substr(0, ver);
    trim(name);
    return name;
}

bool ReadDirRecord(const Bytes& data, std::size_t offset, DirRecord& rec)
{
    if (offset + 34 > data.size())
        return false;
    const std::size_t recordLength = data[offset];
    const std::size_t nameLength = data[offset + 32];
    if (recordLength < 34 || offset + recordLength > data.size() || offset + 33 + nameLength > data.size())
        return false;
    rec.extent = Le32(&data[offset + 2]);
    rec.length = Le32(&data[offset + 10]);
    rec.isDirectory = (data[offset + 25] & 0x02) != 0;
    if (nameLength == 1 && data[offset + 33] == 0)
        rec.name = ".";
    else if (nameLength == 1 && data[offset + 33] == 1)
        rec.name = "..";
    else
        rec.name = NormalizeIsoName(std::string(reinterpret_cast<const char*>(&data[offset + 33]), nameLength));
    return true;
}

std::vector<DirRecord> ReadDirectory(const Bytes& data)
{
    std::vector<DirRecord> entries;
    std::size_t offset = 0;
    while (offset < data.size())
    {
        const std::size_t recordLength = data[offset];
        if (recordLength == 0)
        {
            offset = ((offset / kSectorSize) + 1) * kSectorSize;
            continue;
        }
        if (offset + recordLength > data.size())
            break;
        DirRecord rec;
        if (ReadDirRecord(data, offset, rec) && rec.name != "." && rec.name != "..")
            entries.push_back(rec);
        offset += recordLength;
    }
    return entries;
}

const DirRecord* FindFile(const std::vector<DirRecord>& entries, const std::string& name)
{
    const auto lower = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
        return s;
    };
    for (const DirRecord& e : entries)
        if (!e.isDirectory && lower(e.name) == lower(name))
            return &e;
    return nullptr;
}

IsoInfo Invalid(const std::string& message)
{
    IsoInfo info;
    info.message = message;
    return info;
}

// ---------------------------------------------------------------------------
// Dialog table (the same data file the C# tool embeds)
// ---------------------------------------------------------------------------
enum class DialogAudioSource { DIALOG, ASEG };
struct DialogEntry
{
    std::uint32_t levelId, sector, size, identity;
    DialogAudioSource source;
};
const DialogEntry kDialogs[] = {
#include "Data/DialogAudioTable.inc"
};

struct MusicEntry { const char* level; std::uint32_t id, sector, size; };
const MusicEntry kMusic[] = {
    {"Paris, France",0x55,0xC8E0E,0x7A6A0},{"The Hideout",0x43,0xD3411,0x6F7A0},{"A Cunning Disguise",0x47,0xC4602,0x72324},
    {"A Stealthy Approach",0x51,0xD44ED,0x745F8},{"High Class Heist",0x59,0xCDE0B,0x74674},{"Into the Machine",0x3F,0xC839D,0x7B414},
    {"Prowling the Grounds",0x44,0xBFA16,0x746D4},{"The Eye of the Storm",0x57,0xC354B,0x7A0C4},{"The Fire Down Below",0x46,0xC130C,0x775E0},
    {"The Gunboat Graveyard",0x42,0xCAC3D,0x70D4C},{"Treasure in the Depths",0x3E,0xD4E9D,0x748F8},{"A Rocky Start",0x50,0xBC6B4,0x64A34},
    {"At the Dog Track",0x4E,0xCFBE5,0x726F8},{"Back Alley Heist",0x4C,0xC1B99,0x77978},{"Boneyard Casino",0x49,0xCF341,0x71A18},
    {"Last Call",0x48,0xC02DE,0x731B8},{"Muggshot's Turf",0x40,0xCE9BB,0x5DB18},{"Murray's Big Gamble",0x4A,0xCD592,0x767B8},
    {"Straight to the Top",0x4C,0xD04EF,0x77978},{"Two to Tango",0x4D,0xD5A8B,0x788FC},{"A Deadly Dance",0x68,0xBE35F,0x771E8},
    {"A Ghastly Voyage",0x65,0xC6338,0x76D9C},{"A Grave Undertaking",0x55,0xCCD68,0x7A6A0},{"Descent into Danger",0x64,0xC25C6,0x6EBB8},
    {"Down Home Cooking",0x62,0xC50BB,0x73978},{"Piranha Lake",0x67,0xD4AFA,0x73978},{"The Dread Swamp Path",0x60,0xC6D86,0x76A60},
    {"The Lair of the Beast",0x64,0xCB6A5,0x6EBB8},{"The Swamp's Dark Center",0x64,0xD1852,0x6EBB8},{"A Desperate Race",0x4E,0xCBD9B,0x726F8},
    {"A Perilous Ascent",0x53,0xD2424,0x773CC},{"Duel by the Dragon",0x5B,0xBD2A0,0x6DA90},{"Flame Fu!",0x56,0xC4B48,0x6EA6C},
    {"Flaming Temple of Flame",0x54,0xBEF0F,0x7737C},{"Inside the Stronghold",0x5B,0xC7870,0x6DA90},{"Rapid Fire Assault",0x5D,0xC2F89,0x6C2BC},
    {"The King of the Hill",0x5C,0xD2D42,0x78064},{"The Unseen Foe",0x44,0xC5A33,0x746D4},{"A Daring Rescue",0x38,0xBD8B1,0x788F8},
    {"A Hazardous Path",0x35,0xC3CB5,0x77C7C},{"A Strange Reunion",0x34,0xC0AAC,0x95774},{"A Temporary Truce",0x39,0xD0BD7,0x74DAC},
    {"Bentley Comes Through",0x36,0xD50F1,0x8C528},{"Burning Rubber",0x3A,0xCC1CA,0x77614},{"Sinking Peril",0x37,0xD3A9E,0x77F08}};

const char* const kBankNames[7] = {"Common", "Intro", "Underwater", "Muggshot", "Voodoo", "Snow", "Clockwerk"};

struct Descriptor { std::uint32_t sector, size, identity; };

Descriptor ParseDescriptor(const std::uint8_t* d)
{
    return {Le32(d) ^ Le32(d + 20), Le32(d + 4) ^ Le32(d + 28), Le32(d + 8) ^ Le32(d + 24)};
}

class Job
{
public:
    Job(const fs::path& isoPath, const fs::path& output, const IsoInfo& info, const ProgressFn& progress,
        const std::atomic<bool>* cancel)
        : iso_(isoPath), output_(output), info_(info), progress_(progress), cancel_(cancel) {}

    void Run()
    {
        ExtractLevels();
        ExtractMedia();
    }

private:
    void Report(const std::string& item, double fraction)
    {
        if (cancel_ != nullptr && cancel_->load())
            throw Cancelled{};
        if (progress_)
            progress_(item, std::clamp(fraction, 0.0, 1.0));
    }

    // -- levels ------------------------------------------------------------
    void ExtractLevels()
    {
        const fs::path worlds = output_ / "Worlds";
        fs::create_directories(worlds);

        const std::int64_t exe = info_.executableOffset;
        const std::int64_t tableOffset = exe + (kLevelTableVa - kElfVirtualBase) + kElfFileBase;
        const Bytes table = iso_.ReadAt(tableOffset, kLevelCount * kLevelInfoSize);

        struct Level { std::uint32_t id; std::string name; std::int64_t offset; std::uint32_t size; };
        std::vector<Level> levels;
        std::uint64_t total = 0;
        for (int i = 0; i < kLevelCount; ++i)
        {
            const std::uint8_t* e = &table[i * kLevelInfoSize];
            const std::uint32_t encSector = Le32(e), encSize = Le32(e + 4), sectorKey = Le32(e + 20),
                sizeKey = Le32(e + 28), levelId = Le32(e + 32), nameVa = Le32(e + 36);
            const std::uint32_t sector = encSector ^ sectorKey;
            const std::uint32_t size = encSize ^ sizeKey;
            if (size == 0 || size > kMaxCompressedLevel)
                throw std::runtime_error("Level " + std::to_string(i) + " has an invalid compressed size.");
            const std::int64_t dataOffset = static_cast<std::int64_t>(sector) * kSectorSize;
            if (dataOffset > iso_.Length() || size > iso_.Length() - dataOffset)
                throw std::runtime_error("Level " + std::to_string(i) + " points outside the ISO.");

            std::string name;
            if (!ReadExeString(iso_, exe, nameVa, name))
                name.clear();
            name = SanitizeFileName(name.empty() ? "Level_" + std::to_string(i) : name);
            if ((levelId & 0xFFFFu) == 0x0003u)
                name = "Paris";
            levels.push_back({levelId, name, dataOffset, size});
            total += size;
        }

        std::uint64_t processed = 0;
        for (std::size_t i = 0; i < levels.size(); ++i)
        {
            const Level& level = levels[i];
            const std::string label = "Worlds / " + EpisodeName(level.id) + " / " + level.name;
            Report(label, 0.80 * static_cast<double>(processed) / static_cast<double>(total));

            const Bytes compressed = iso_.ReadAt(level.offset, level.size);
            const Bytes decompressed = DecompressLevel(compressed.data(), compressed.size());

            const fs::path levelDir = worlds / EpisodeName(level.id) / level.name;
            fs::create_directories(levelDir);
            Report("Rebuilding " + label, 0.80 * static_cast<double>(processed) / static_cast<double>(total));
            RebuildLevel(decompressed, levelDir / (level.name + ".brx"));

            processed += level.size;
        }
        Report("Levels done", 0.80);
    }

    static void RebuildLevel(const Bytes& decompressed, const fs::path& outputPath)
    {
        const fs::path dir = outputPath.parent_path();
        const fs::path temp = dir / "cane_level_tmp.brx";
        const fs::path rebuilt = dir / "cane_level_tmp_Rebuilt.brx";
        std::error_code ec;
        struct Cleanup
        {
            fs::path a, b;
            ~Cleanup() { std::error_code e; fs::remove(a, e); fs::remove(b, e); }
        } cleanup{temp, rebuilt};

        WriteFile(temp, decompressed);
        try
        {
            BrxWalker walker(StringEncoding::Narrow, BrxSourceRegion::Auto);
            walker.WalkFile(temp);
        }
        catch (const std::exception& ex)
        {
            throw std::runtime_error(std::string("Failed to rebuild level: ") + ex.what());
        }

        std::ifstream in(rebuilt, std::ios::binary);
        if (!in)
            throw std::runtime_error("The BRX rebuilder did not produce an output file.");
        Bytes payload((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (payload.size() < 8 || Le32(payload.data()) != 0x52424350u || Le32(payload.data() + 4) != 17u)
            throw std::runtime_error("The BRX rebuilder did not produce a PCBRX v17 file.");

        const Bytes container = BuildUnifiedContainer(payload);
        const fs::path partial = outputPath.string() + ".part";
        WriteFile(partial, container);
        fs::rename(partial, outputPath, ec);
        if (ec)
            throw std::runtime_error("Could not move the rebuilt level into place: " + ec.message());
    }

    // -- media -------------------------------------------------------------
    std::vector<Descriptor> ReadDescriptors(std::uint32_t va, int count)
    {
        const Bytes bytes = iso_.ReadAt(VaOffset(info_.executableOffset, va), static_cast<std::size_t>(count) * 32);
        std::vector<Descriptor> out;
        for (int i = 0; i < count; ++i)
            out.push_back(ParseDescriptor(&bytes[static_cast<std::size_t>(i) * 32]));
        return out;
    }

    void CopyDescriptor(const Descriptor& d, const fs::path& path, bool wav)
    {
        if (d.sector == 0 || d.size == 0)
            throw std::runtime_error("Invalid media descriptor.");
        const Bytes data = iso_.ReadAt(static_cast<std::int64_t>(d.sector) * kSectorSize, d.size);
        if (wav)
            WriteFile(path, DecodeVagToWav(data));
        else
            WriteFile(path, data);
    }

    void ExtractMedia()
    {
        const std::int64_t exe = info_.executableOffset;
        std::set<std::uint32_t> musicIds;
        for (const MusicEntry& m : kMusic)
            musicIds.insert(m.id);
        const std::size_t dialogCount = sizeof(kDialogs) / sizeof(kDialogs[0]);
        const double total = static_cast<double>(musicIds.size() + 7 + 33 + dialogCount + 18 + 6 + 1);
        double done = 0;
        const auto report = [&](const std::string& item) { Report(item, 0.80 + 0.20 * done / total); };

        const fs::path worlds = output_ / "Worlds";
        const fs::path sounds = worlds / "Sounds";
        const fs::path musicDir = worlds / "Music";
        fs::create_directories(musicDir);
        {
            std::string map;
            for (const MusicEntry& m : kMusic)
                map += std::string(m.level) + " | MUSID 0x" + Hex(m.id) + " | sector 0x" + Hex(m.sector) +
                    " | bytes 0x" + Hex(m.size) + "\n";
            WriteText(musicDir / "MusicMap.txt", map);
        }
        std::set<std::uint32_t> seenMusic;
        for (const MusicEntry& m : kMusic)
        {
            if (!seenMusic.insert(m.id).second)
                continue;
            const std::string name = "MUSID_" + Hex(m.id, 2) + ".mus";
            report("Music / " + name);
            WriteFile(musicDir / name, iso_.ReadAt(static_cast<std::int64_t>(m.sector) * kSectorSize, m.size));
            ++done;
        }

        const auto banks = ReadDescriptors(kSoundTableVa, 7);
        const fs::path bankDir = worlds / "Sound Banks";
        fs::create_directories(bankDir);
        for (int i = 0; i < 7; ++i)
        {
            report(std::string("Sound Banks / ") + kBankNames[i] + ".bnk");
            CopyDescriptor(banks[i], bankDir / (std::string(kBankNames[i]) + ".bnk"), false);
            ++done;
        }

        const Bytes commentary = iso_.ReadAt(VaOffset(exe, kCommentaryTableVa), 33 * 44);
        const fs::path commentaryDir = sounds / "Commentary";
        fs::create_directories(commentaryDir);
        std::string commentaryMap;
        for (int i = 0; i < 33; ++i)
        {
            const std::uint8_t* span = &commentary[static_cast<std::size_t>(i) * 44];
            const std::uint32_t levelId = Le32(span);
            float duration;
            std::uint32_t durationBits = Le32(span + 4);
            std::memcpy(&duration, &durationBits, 4);
            const Descriptor d = ParseDescriptor(span + 8);
            const std::uint32_t speakerVa = Le32(span + 40);
            if (d.sector == 0 || d.size == 0)
            {
                ++done;
                continue;
            }
            const std::string name = "VAG_" + Hex(d.identity, 4) + "_" + Hex(d.sector, 6) + ".wav";
            report("Sounds / Commentary / " + name);
            const Bytes vag = iso_.ReadAt(static_cast<std::int64_t>(d.sector) * kSectorSize, d.size);
            WriteFile(commentaryDir / name, DecodeVagToWav(vag));
            std::string speakers;
            if (!ReadExeString(iso_, exe, speakerVa, speakers))
                speakers = "Unknown";
            char durationText[48];
            std::snprintf(durationText, sizeof(durationText), "%.9g", static_cast<double>(duration));
            commentaryMap += name + " | levelId 0x" + Hex(levelId) + " | duration " + durationText +
                " | identity 0x" + Hex(d.identity) + " | sector 0x" + Hex(d.sector) + " | bytes 0x" +
                Hex(d.size) + " | speakers " + speakers + "\n";
            ++done;
        }
        WriteText(commentaryDir / "CommentaryMap.txt", commentaryMap);

        // Level names by id for the dialog folders.
        std::map<std::uint32_t, std::string> levelNames;
        {
            const Bytes table = iso_.ReadAt(VaOffset(exe, kLevelTableVa), kLevelCount * kLevelInfoSize);
            for (int i = 0; i < kLevelCount; ++i)
            {
                const std::uint8_t* span = &table[static_cast<std::size_t>(i) * kLevelInfoSize];
                std::string name;
                if (ReadExeString(iso_, exe, Le32(span + 36), name) && !name.empty() &&
                    !levelNames.count(Le32(span + 32)))
                    levelNames.emplace(Le32(span + 32), SanitizeFileName(name));
            }
        }
        std::set<std::uint32_t> initialized;
        for (const DialogEntry& dialog : kDialogs)
        {
            std::string levelName;
            if (dialog.levelId == 3) levelName = "Paris";
            else if (dialog.levelId == 4) levelName = "The Hideout";
            else if (levelNames.count(dialog.levelId)) levelName = levelNames[dialog.levelId];
            else levelName = "Level_" + std::to_string(dialog.levelId);
            const std::string episode = EpisodeName(dialog.levelId);
            const fs::path dir = worlds / episode / levelName / "Dialog";
            fs::create_directories(dir);
            const std::string name = "VAG_" + Hex(dialog.identity, 4) + "_" + Hex(dialog.sector, 6) + ".wav";
            report("Worlds / " + episode + " / " + levelName + " / Dialog / " + name);
            std::uint32_t size = dialog.size;
            if (size == 0)
            {
                const Bytes header = iso_.ReadAt(static_cast<std::int64_t>(dialog.sector) * kSectorSize, 0x30);
                size = Be32(&header[0x0C]) + 0x30;
            }
            const Bytes vag = iso_.ReadAt(static_cast<std::int64_t>(dialog.sector) * kSectorSize, size);
            WriteFile(dir / name, DecodeVagToWav(vag));
            const std::string line = name + " | levelId 0x" + Hex(dialog.levelId) + " | identity 0x" +
                Hex(dialog.identity) + " | sector 0x" + Hex(dialog.sector) + " | bytes 0x" + Hex(size) +
                " | source " + (dialog.source == DialogAudioSource::ASEG ? "ASEG" : "DIALOG") + "\n";
            WriteText(dir / "DialogMap.txt", line, !initialized.insert(dialog.levelId).second);
            ++done;
        }

        const auto cutscenes = ReadDescriptors(kCutsceneTableVa, 17);
        const fs::path cutsceneDir = output_ / "Cutscenes";
        fs::create_directories(cutsceneDir);
        for (int i = 0; i < 18; ++i)
        {
            const Descriptor d = i == 17 ? Descriptor{kSplashSector, kSplashSize, 0x344} : cutscenes[i];
            const int outputIndex = i == 17 ? 17 : (i == 0 ? 16 : i - 1);
            char stem[32];
            std::snprintf(stem, sizeof(stem), "Cutscene_%02d", outputIndex);
            report(std::string("Cutscenes / ") + stem);
            const Bytes pss = iso_.ReadAt(static_cast<std::int64_t>(d.sector) * kSectorSize, d.size);
            Bytes video, wav;
            std::string error;
            if (!DemuxPss(pss, video, wav, error))
                throw std::runtime_error(std::string(stem) + ": " + error);
            WriteFile(cutsceneDir / (std::string(stem) + ".m2v"), video);
            WriteFile(cutsceneDir / (std::string(stem) + ".wav"), wav);
            ++done;
        }

        const auto ambient = ReadDescriptors(kAmbientTableVa, 6);
        const fs::path ambientDir = sounds / "JLO Ambient";
        fs::create_directories(ambientDir);
        for (int i = 0; i < 6; ++i)
        {
            const std::string name = "JloAmbient_" + std::to_string(i + 1) + ".wav";
            report("Sounds / JLO Ambient / " + name);
            CopyDescriptor(ambient[i], ambientDir / name, true);
            ++done;
        }
        const Descriptor prompt = ReadDescriptors(kPromptVa, 1)[0];
        fs::create_directories(sounds / "Prompt");
        report("Sounds / Prompt / PromptPrk18.wav");
        CopyDescriptor(prompt, sounds / "Prompt" / "PromptPrk18.wav", true);
        Report("Media extraction complete", 1.0);
    }

    IsoFile iso_;
    fs::path output_;
    IsoInfo info_;
    ProgressFn progress_;
    const std::atomic<bool>* cancel_;
};

void WriteManifest(const fs::path& outputFolder, Region region)
{
    if (region != Region::NtscU)
        throw std::runtime_error("Only NTSC-U discs can be extracted on the device for now.");
    fs::create_directories(outputFolder);
    const std::string text =
        "{\n"
        "  \"schemaVersion\": 1,\n"
        "  \"game\": \"Sly Cooper and the Thievius Raccoonus\",\n"
        "  \"region\": \"NTSC-U\",\n"
        "  \"serial\": \"SCUS-971.98\",\n"
        "  \"levelFormat\": \"PCBRX\",\n"
        "  \"levelFormatVersion\": 19,\n"
        "  \"languages\": [\n"
        "    \"English\"\n"
        "  ],\n"
        "  \"voiceLanguages\": null\n"
        "}";
    const fs::path path = outputFolder / "extraction_manifest.json";
    const fs::path temp = path.string() + ".tmp";
    WriteText(temp, text);
    std::error_code ec;
    fs::rename(temp, path, ec);
    if (ec)
        throw std::runtime_error("Could not write the manifest: " + ec.message());
}
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------
std::string Sha256Hex(const std::uint8_t* data, std::size_t size)
{
    Sha256 sha;
    sha.Update(data, size);
    const auto digest = sha.Finish();
    static const char* digits = "0123456789ABCDEF";
    std::string out;
    for (std::uint8_t b : digest)
    {
        out.push_back(digits[b >> 4]);
        out.push_back(digits[b & 15]);
    }
    return out;
}

std::uint32_t Crc32(const std::uint8_t* data, std::size_t size)
{
    std::uint32_t crc = 0xFFFFFFFFu;
    for (std::size_t i = 0; i < size; ++i)
    {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

std::vector<std::uint8_t> DecompressLevel(const std::uint8_t* input, std::size_t size)
{
    Bytes output;
    output.reserve(size * 3);
    std::uint8_t work[kChunkSize + kMaxMatch] = {};
    std::size_t in = 0;
    std::size_t out = 0;
    std::uint32_t flags = 0;
    while (in < size)
    {
        flags >>= 1;
        if ((flags & 0x100u) == 0)
        {
            if (in >= size)
                break;
            flags = 0xFF00u | input[in++];
        }
        if (in >= size)
            break;
        const std::uint8_t first = input[in++];
        if ((flags & 1u) != 0)
        {
            work[out++] = first;
        }
        else
        {
            if (in >= size)
                break;
            const std::uint8_t second = input[in++];
            const std::uint16_t token = static_cast<std::uint16_t>(first | (second << 8));
            std::size_t source = token & 0x1FFF;
            const int length = (token >> 13) + 3;
            for (int i = 0; i < length; ++i)
                work[out++] = work[source++ & 0x1FFF];
        }
        if (out < kChunkSize)
            continue;
        output.insert(output.end(), work, work + kChunkSize);
        const std::size_t spill = out - kChunkSize;
        if (spill > 0)
            std::memmove(work, work + kChunkSize, spill);
        out = spill;
    }
    output.insert(output.end(), work, work + out);
    return output;
}

std::vector<std::uint8_t> DecodeVagToWav(const std::vector<std::uint8_t>& vag)
{
    if (vag.size() < 0x30 || vag[0] != 'V' || vag[1] != 'A' || vag[2] != 'G' || vag[3] != 'p')
        throw std::runtime_error("Missing Sony VAGp header.");
    const std::uint32_t declared = Be32(&vag[0x0C]);
    const std::uint32_t rate = Be32(&vag[0x10]);
    if (rate < 4000 || rate > 192000)
        throw std::runtime_error("Invalid VAG sample rate " + std::to_string(rate) + ".");
    const std::size_t available = vag.size() - 0x30;
    std::size_t size = declared == 0 ? available : std::min<std::size_t>(declared, available);
    size &= ~static_cast<std::size_t>(15);
    return WriteWav(DecodeAdpcm(vag.data() + 0x30, size), nullptr, 1, rate);
}

bool DemuxPss(const Bytes& pss, Bytes& videoOut, Bytes& wavOut, std::string& error)
{
    try
    {
        constexpr std::uint32_t End = 0x000001B9, Pack = 0x000001BA, System = 0x000001BB,
            Private = 0x000001BD, Padding = 0x000001BE, Video = 0x000001E0;
        Bytes video, sonyAds, directAudio;
        std::uint32_t format = 0, rate = 0, interleave = 0x800;
        std::uint8_t channels = 0;
        bool firstAudio = true;
        std::size_t offset = 0;
        const std::size_t n = pss.size();

        while (offset + 4 <= n)
        {
            const std::uint32_t id = Be32(&pss[offset]);
            if (id == End)
                break;
            if (id == Pack)
            {
                if (offset + 14 > n)
                    throw std::runtime_error("Truncated PSS pack header.");
                offset += 14 + (pss[offset + 13] & 7);
                continue;
            }
            if (id == System || id == Padding)
            {
                if (offset + 6 > n)
                    throw std::runtime_error("Truncated PSS packet.");
                offset += 6 + Be16(&pss[offset + 4]);
                continue;
            }
            if (id != Video && id != Private)
            {
                ++offset;
                continue;
            }
            if (offset + 9 > n)
                throw std::runtime_error("Truncated PSS PES packet.");
            const std::size_t packetSize = Be16(&pss[offset + 4]);
            if (offset + 6 + packetSize > n)
                throw std::runtime_error("Invalid PSS packet size.");
            const std::size_t extension = pss[offset + 8];
            const std::size_t payload = offset + 9 + extension;
            const long payloadSize = static_cast<long>(packetSize) - 3 - static_cast<long>(extension);
            if (payloadSize < 0 || payload + static_cast<std::size_t>(payloadSize) > n)
                throw std::runtime_error("Invalid PSS payload.");

            if (id == Video)
            {
                video.insert(video.end(), pss.begin() + payload, pss.begin() + payload + payloadSize);
            }
            else if (payloadSize > 4)
            {
                sonyAds.insert(sonyAds.end(), pss.begin() + payload + 4, pss.begin() + payload + payloadSize);
                if (pss[payload + 3] == 1)
                {
                    std::size_t audioOffset = payload + 4;
                    long audioSize = payloadSize - 4;
                    if (firstAudio)
                    {
                        if (audioSize < 0x800)
                            throw std::runtime_error("Truncated first PSS audio packet.");
                        rate = Be16(&pss[audioOffset + 6]);
                        channels = pss[audioOffset + 8];
                        format = 2;
                        audioOffset += 0x800;
                        audioSize -= 0x800;
                        firstAudio = false;
                    }
                    directAudio.insert(directAudio.end(), pss.begin() + audioOffset,
                        pss.begin() + audioOffset + audioSize);
                }
            }
            offset += 6 + packetSize;
        }

        Bytes adpcm = directAudio;
        if (adpcm.empty())
        {
            const long header = FindBytes(sonyAds, "SShd", 4);
            const long body = header < 0 ? -1 : FindBytes(sonyAds, "SSbd", 4, static_cast<std::size_t>(header) + 8);
            if (header < 0 || body < 0 || static_cast<std::size_t>(header) + 32 > sonyAds.size() ||
                static_cast<std::size_t>(body) + 8 > sonyAds.size())
                throw std::runtime_error("PSS audio headers were not found.");
            format = Le32(&sonyAds[header + 8]);
            rate = Le32(&sonyAds[header + 12]);
            channels = static_cast<std::uint8_t>(Le32(&sonyAds[header + 16]));
            interleave = Le32(&sonyAds[header + 20]);
            const std::size_t bodySize = std::min<std::size_t>(Le32(&sonyAds[body + 4]),
                sonyAds.size() - static_cast<std::size_t>(body) - 8);
            adpcm.assign(sonyAds.begin() + body + 8, sonyAds.begin() + body + 8 + bodySize);
        }

        if (video.empty() || adpcm.empty() || channels < 1 || channels > 2 || rate == 0)
            throw std::runtime_error("The PSS streams are incomplete.");

        Bytes channelBytes[2];
        if (channels == 1)
        {
            channelBytes[0] = adpcm;
        }
        else
        {
            std::size_t position = 0;
            int channel = 0;
            const std::size_t block = interleave == 0 ? 0x800 : interleave;
            while (position < adpcm.size())
            {
                const std::size_t count = std::min(block, adpcm.size() - position);
                channelBytes[channel].insert(channelBytes[channel].end(), adpcm.begin() + position,
                    adpcm.begin() + position + count);
                position += count;
                channel ^= 1;
            }
        }

        std::vector<std::int16_t> left, right;
        if (format == 2 || format == 0x10)
        {
            left = DecodeAdpcm(channelBytes[0].data(), channelBytes[0].size());
            if (channels == 2)
                right = DecodeAdpcm(channelBytes[1].data(), channelBytes[1].size());
        }
        else if (format == 0 || format == 1)
        {
            left = DecodePcm(channelBytes[0], format == 1);
            if (channels == 2)
                right = DecodePcm(channelBytes[1], format == 1);
        }
        else
        {
            throw std::runtime_error("Unsupported PSS audio format " + std::to_string(format) + ".");
        }
        videoOut = std::move(video);
        wavOut = WriteWav(left, channels == 2 ? &right : nullptr, channels, rate);
        return true;
    }
    catch (const std::exception& ex)
    {
        error = ex.what();
        return false;
    }
}

std::vector<std::uint8_t> BuildUnifiedContainer(const std::vector<std::uint8_t>& payload)
{
    // Content-defined chunking, identical to BrxRebuildService.SplitContentDefinedChunks.
    constexpr std::size_t minimumSize = 16 * 1024, maximumSize = 256 * 1024;
    constexpr std::uint64_t boundaryMask = (1ull << 16) - 1;
    const auto gear = [](std::uint8_t value) {
        std::uint64_t state = value + 0x9E3779B97F4A7C15ull;
        state ^= state >> 30;
        state *= 0xBF58476D1CE4E5B9ull;
        state ^= state >> 27;
        state *= 0x94D049BB133111EBull;
        return state ^ (state >> 31);
    };

    std::vector<std::pair<std::size_t, std::size_t>> pieces; // start, length
    std::size_t start = 0;
    std::uint64_t hash = 0;
    for (std::size_t index = 0; index < payload.size(); ++index)
    {
        hash = (hash << 1) + gear(payload[index]);
        const std::size_t length = index - start + 1;
        if (length < minimumSize || (length < maximumSize && (hash & boundaryMask) != 0))
            continue;
        pieces.emplace_back(start, length);
        start = index + 1;
        hash = 0;
    }
    if (start < payload.size())
        pieces.emplace_back(start, payload.size() - start);

    std::vector<std::pair<std::size_t, std::size_t>> chunks; // unique chunks
    std::unordered_map<std::string, std::uint32_t> ids;
    std::vector<std::uint32_t> references;
    for (const auto& piece : pieces)
    {
        const std::string key = Sha256Hex(payload.data() + piece.first, piece.second);
        const auto found = ids.find(key);
        if (found == ids.end())
        {
            const std::uint32_t id = static_cast<std::uint32_t>(chunks.size());
            ids.emplace(key, id);
            chunks.push_back(piece);
            references.push_back(id);
        }
        else
        {
            const auto& existing = chunks[found->second];
            if (existing.second != piece.second ||
                std::memcmp(payload.data() + existing.first, payload.data() + piece.first, piece.second) != 0)
                throw std::runtime_error("A content hash collision occurred while packing the level.");
            references.push_back(found->second);
        }
    }

    Bytes out;
    out.reserve(payload.size() + 64 + references.size() * 4 + chunks.size() * 8);
    Put32(out, 0x52424350u); // "PCBR"
    Put32(out, 19);
    Put32(out, 0x494E5550u); // "PUNI"
    Put32(out, 1);
    Put32(out, 1); // payload count
    Put32(out, 0); // default language
    Put32(out, static_cast<std::uint32_t>(chunks.size()));
    Put32(out, 0); // language id
    Put64(out, payload.size());
    Put32(out, static_cast<std::uint32_t>(references.size()));
    for (std::uint32_t id : references)
        Put32(out, id);
    for (const auto& chunk : chunks)
    {
        Put32(out, static_cast<std::uint32_t>(chunk.second));
        Put32(out, Crc32(payload.data() + chunk.first, chunk.second));
        out.insert(out.end(), payload.begin() + chunk.first, payload.begin() + chunk.first + chunk.second);
    }
    return out;
}

IsoInfo DetectIso(const fs::path& isoPath)
{
    std::error_code ec;
    if (!fs::exists(isoPath, ec))
        return Invalid("The selected ISO no longer exists.");
    std::string ext = isoPath.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
    if (ext != ".iso")
        return Invalid("Select a PlayStation 2 ISO file.");

    try
    {
        IsoFile iso(isoPath);
        Bytes volume;
        if (!iso.TryReadAt(16 * kSectorSize, kSectorSize, volume))
            return Invalid("The ISO is too small or could not be read.");
        if (volume[0] != 1 || std::memcmp(&volume[1], "CD001", 5) != 0 || volume[6] != 1)
            return Invalid("The image does not contain a valid ISO9660 filesystem.");

        DirRecord root;
        if (!ReadDirRecord(volume, 156, root) || !root.isDirectory)
            return Invalid("The ISO9660 root directory is invalid.");
        Bytes rootBytes;
        if (!iso.TryReadAt(static_cast<std::int64_t>(root.extent) * kSectorSize, root.length, rootBytes))
            return Invalid("The ISO9660 root directory could not be read.");
        const auto entries = ReadDirectory(rootBytes);

        const DirRecord* cnf = FindFile(entries, "SYSTEM.CNF");
        if (cnf == nullptr)
            return Invalid("SYSTEM.CNF was not found in the ISO.");
        Bytes cnfBytes;
        if (!iso.TryReadAt(static_cast<std::int64_t>(cnf->extent) * kSectorSize, cnf->length, cnfBytes))
            return Invalid("SYSTEM.CNF could not be read.");

        // BOOT2 = cdrom0:\SCUS_971.98;1
        const std::string text(cnfBytes.begin(), cnfBytes.end());
        std::string boot;
        std::size_t lineStart = 0;
        while (lineStart < text.size() && boot.empty())
        {
            std::size_t lineEnd = text.find_first_of("\r\n", lineStart);
            if (lineEnd == std::string::npos)
                lineEnd = text.size();
            std::string line = text.substr(lineStart, lineEnd - lineStart);
            lineStart = lineEnd + 1;
            std::size_t p = 0;
            while (p < line.size() && std::isspace(static_cast<unsigned char>(line[p]))) ++p;
            if (line.compare(p, 5, "BOOT2") != 0)
                continue;
            p += 5;
            while (p < line.size() && std::isspace(static_cast<unsigned char>(line[p]))) ++p;
            if (p >= line.size() || line[p] != '=')
                continue;
            ++p;
            while (p < line.size() && std::isspace(static_cast<unsigned char>(line[p]))) ++p;
            if (line.compare(p, 7, "cdrom0:") != 0)
                continue;
            p += 7;
            while (p < line.size() && line[p] == '\\') ++p;
            boot = NormalizeIsoName(line.substr(p));
        }
        if (boot.empty())
            return Invalid("SYSTEM.CNF does not contain a valid BOOT2 entry.");

        std::string upper = boot;
        std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return std::toupper(c); });
        IsoInfo info;
        if (upper == "SCUS_971.98") { info.region = Region::NtscU; info.serial = "SCUS-97198"; info.message = "Sly 1 NTSC-U detected."; }
        else if (upper == "SCES_509.17") { info.region = Region::Pal; info.serial = "SCES-50917"; info.message = "Sly 1 PAL detected."; }
        else if (upper == "SCPS_150.36") { info.region = Region::Japanese; info.serial = "SCPS-15036"; info.message = "Kaitou Sly Cooper Japanese release detected."; }
        else
            return Invalid("Unsupported PlayStation 2 build (" + boot + ").");

        const DirRecord* exe = FindFile(entries, boot);
        if (exe == nullptr)
            return Invalid(boot + " was not found in the ISO root.");
        const std::int64_t exeOffset = static_cast<std::int64_t>(exe->extent) * kSectorSize;
        Bytes magic;
        if (!iso.TryReadAt(exeOffset, 4, magic) || magic[0] != 0x7F || magic[1] != 'E' || magic[2] != 'L' ||
            magic[3] != 'F')
            return Invalid(boot + " is not a valid ELF executable.");

        info.valid = true;
        info.executableOffset = exeOffset;
        info.executableLength = exe->length;
        return info;
    }
    catch (const std::exception&)
    {
        return Invalid("The ISO could not be opened or read.");
    }
}

bool ExtractDisc(const fs::path& isoPath, const fs::path& outputFolder, const ProgressFn& progress,
    const std::atomic<bool>* cancel, std::string& error)
{
    try
    {
        const IsoInfo info = DetectIso(isoPath);
        if (!info.valid)
        {
            error = info.message;
            return false;
        }
        if (info.region != Region::NtscU)
        {
            error = std::string(info.message) +
                " Extracting PAL and Japanese discs on the device is not built yet; only NTSC-U (SCUS-971.98) is supported.";
            return false;
        }
        fs::create_directories(outputFolder);
        Job job(isoPath, outputFolder, info, progress, cancel);
        job.Run();
        WriteManifest(outputFolder, info.region); // last, so partial output is never mistaken for complete
        if (progress)
            progress("Extraction complete", 1.0);
        return true;
    }
    catch (const Cancelled&)
    {
        error = "Extraction was cancelled.";
        return false;
    }
    catch (const std::exception& ex)
    {
        error = ex.what();
        return false;
    }
}
}
