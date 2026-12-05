// Native (C++) port of the File Extractor's NTSC-U path, so a disc image can be
// turned into game data on the device itself (no .NET, no child processes).
//
// Ported from "File Extractor GUI/Services": Sly1IsoDetector, Sly1ExtractionService,
// BrxRebuildService (single-language path), Sly1MediaExtractionService,
// Sly1AudioCodec and ExtractionManifestService. The level rebuilding itself is the
// existing native Sly1BrxRebuilder code, linked in as a library.
//
// PAL and Japanese discs are detected but not extracted yet (see ExtractDisc).
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace cane::extractor
{
enum class Region { Unknown, NtscU, Pal, Japanese };

struct IsoInfo
{
    bool valid = false;
    std::string message;
    std::string serial;
    std::int64_t executableOffset = 0;
    std::int64_t executableLength = 0;
    Region region = Region::Unknown;
};

// `fraction` is 0..1 over the whole extraction.
using ProgressFn = std::function<void(const std::string& item, double fraction)>;

IsoInfo DetectIso(const std::filesystem::path& isoPath);

// Extracts everything the game needs into `outputFolder` (Worlds, Cutscenes and,
// last, extraction_manifest.json). Returns true on success. On failure or
// cancellation returns false and fills `error`.
bool ExtractDisc(const std::filesystem::path& isoPath, const std::filesystem::path& outputFolder,
    const ProgressFn& progress, const std::atomic<bool>* cancel, std::string& error);

// Building blocks, exposed for tests.
std::vector<std::uint8_t> DecompressLevel(const std::uint8_t* data, std::size_t size);
std::vector<std::uint8_t> DecodeVagToWav(const std::vector<std::uint8_t>& vag);
bool DemuxPss(const std::vector<std::uint8_t>& pss, std::vector<std::uint8_t>& video,
    std::vector<std::uint8_t>& wav, std::string& error);
std::string Sha256Hex(const std::uint8_t* data, std::size_t size);
std::uint32_t Crc32(const std::uint8_t* data, std::size_t size);
std::vector<std::uint8_t> BuildUnifiedContainer(const std::vector<std::uint8_t>& payload);
}
