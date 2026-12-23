#include "WorldSaver.h"

#include <cedar/utils/Log.h>
#include <worldgen/io/PlanetIO.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <exception>
#include <format>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		constexpr std::string_view kNamePrefix = "planet-";
		constexpr std::string_view kPartialSuffix = ".tmp"; // savePlanet's, on the file it is still writing
		// A partial file this old is a crash's, not one another running game is writing.
		constexpr std::chrono::hours kAbandonedAfter{1};

		std::string fileName(std::uint64_t seed, std::uint64_t worldHash) {
			return std::format("{}{}-{:016x}.wsplanet", kNamePrefix, seed, worldHash);
		}

		bool isWorldFileName(std::string_view name) {
			if (!name.starts_with(kNamePrefix)) {
				return false;
			}
			const char* const end = name.data() + name.size();
			std::uint64_t	  seed = 0;
			const auto [seedEnd, seedError] = std::from_chars(name.data() + kNamePrefix.size(), end, seed);
			if (seedError != std::errc{} || seedEnd == end || *seedEnd != '-') {
				return false;
			}
			std::uint64_t worldHash = 0;
			const auto [hashEnd, hashError] = std::from_chars(seedEnd + 1, end, worldHash, 16);
			return hashError == std::errc{} && name == fileName(seed, worldHash);
		}

		// The file's name, or nothing when it isn't ASCII, as every name written here is. path::string() throws on
		// Windows for a name the code page hasn't got.
		std::optional<std::string> asciiName(const std::filesystem::path& path) {
			const std::filesystem::path name = path.filename();
			std::string					ascii;
			for (const std::filesystem::path::value_type character : name.native()) {
				if (character <= 0 || character > 127) {
					return std::nullopt;
				}
				ascii.push_back(static_cast<char>(character));
			}
			return ascii;
		}

		struct WorldFile {
			std::filesystem::path			path;
			std::string						name;
			std::filesystem::file_time_type written;
		};

		void removeFile(const WorldFile& file) {
			std::error_code error;
			std::filesystem::remove(file.path, error);
			if (error) {
				LOG_WARNING(Game, "Couldn't delete the old world file %s: %s", file.name.c_str(), error.message().c_str());
			} else {
				LOG_INFO(Game, "Deleted the old world file %s", file.name.c_str());
			}
		}

		void removeOldWorlds(const std::filesystem::path& folder, const std::string& justWritten) {
			std::vector<WorldFile> older;
			std::vector<WorldFile> partial;

			std::error_code						error;
			std::filesystem::directory_iterator entry(folder, error);
			for (; !error && entry != std::filesystem::directory_iterator(); entry.increment(error)) {
				std::optional<std::string> name = asciiName(entry->path());
				if (!name || *name == justWritten) {
					continue;
				}
				std::string_view worldName = *name;
				const bool		 isPartial = worldName.ends_with(kPartialSuffix);
				if (isPartial) {
					worldName.remove_suffix(kPartialSuffix.size());
				}
				std::error_code fileError;
				if (!isWorldFileName(worldName) || !std::filesystem::is_regular_file(entry->symlink_status(fileError))) {
					continue;
				}
				const std::filesystem::file_time_type written = entry->last_write_time(fileError);
				if (!fileError) {
					(isPartial ? partial : older).push_back({.path = entry->path(), .name = std::move(*name), .written = written});
				}
			}
			if (error) {
				LOG_WARNING(Game, "Couldn't list the worlds folder, so no old world is deleted: %s", error.message().c_str());
				return;
			}

			const std::filesystem::file_time_type now = std::filesystem::file_time_type::clock::now();
			for (const WorldFile& file : partial) {
				if (now - file.written > kAbandonedAfter) {
					removeFile(file);
				}
			}

			// Newest first, by name where the times tie
			std::ranges::sort(older, [](const WorldFile& left, const WorldFile& right) {
				return left.written != right.written ? left.written > right.written : left.name < right.name;
			});
			for (std::size_t index = kKeptWorldCount - 1; index < older.size(); ++index) {
				removeFile(older[index]);
			}
		}

	} // namespace

	std::string worldFileName(const worldgen::GeneratedWorld& world) {
		return fileName(world.params.seed, world.worldHash);
	}

	bool saveWorld(const worldgen::GeneratedWorld& world, const std::filesystem::path& folder) {
		const std::string name = worldFileName(world);
		if (!worldgen::savePlanet(world, folder / name)) {
			LOG_ERROR(Game, "The world %s couldn't be saved", name.c_str());
			return false;
		}
		LOG_INFO(Game, "Saved the world %s", name.c_str());
		removeOldWorlds(folder, name);
		return true;
	}

	WorldSaver::WorldSaver(std::filesystem::path worldsFolder)
		: folder(std::move(worldsFolder)) {}

	void WorldSaver::save(std::shared_ptr<const worldgen::GeneratedWorld> world) {
		worker = std::jthread([folder = folder, world = std::move(world), earlier = std::move(worker)]() mutable {
			if (earlier.joinable()) {
				earlier.join();
			}
			// savePlanet's error logs convert the path to the code page, which throws for a user name it hasn't got.
			try {
				saveWorld(*world, folder);
			} catch (const std::exception& failure) {
				LOG_ERROR(Game, "The world couldn't be saved: %s", failure.what());
			}
		});
	}

} // namespace world_sim
