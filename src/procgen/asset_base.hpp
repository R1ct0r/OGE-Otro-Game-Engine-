#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace oge {

/// Writes the built-in assets of a generator (base.json and base.bin) for the script that makes the .blend.
bool WriteBaseTemplate(bool city, const std::filesystem::path& dir, std::string* outError);

struct AssetBase;

/// New .blend with every built-in asset of a generator. Never replaces a file. Takes a while: call it from a thread.
bool CreateBlenderBase(bool city, const std::filesystem::path& blend, std::string* outError, const std::atomic<bool>* cancel = nullptr);
/// What the user changed or added in it. Null if it fails. Takes a while too.
std::shared_ptr<const AssetBase> ReadBlenderBase(const std::filesystem::path& blend, std::string* outError, const std::atomic<bool>* cancel = nullptr);
/// Modification time (0: there is no file).
int64_t FileStamp(const std::filesystem::path& file);

} // namespace oge
