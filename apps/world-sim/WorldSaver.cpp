#include "WorldSaver.h"

#include <cedar/utils/Log.h>
#include <utils/WorldHash.h>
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
#include <type_traits>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		constexpr std::string_view kNamePrefix = "planet-";
		constexpr std::string_view kPartialSuffix = ".tmp"; // savePlanet's, on the file it is still writing
		// A partial file this old is a crash's, not one another running game is writing.
		constexpr std::chrono::hours kAbandonedAfter{1};
		// Past what file times and the clock differ by on their own.
		constexpr std::chrono::minutes kClockMargin{1};

		template <typename... Fields>
		std::uint64_t hashFields(std::uint64_t hash, const Fields&... fields) {
			static_assert((std::is_arithmetic_v<Fields> && ...), "a field with padding would hash bytes that hold nothing");
			((hash = foundation::hashBytes(&fields, sizeof(fields), hash)), ...);
			return hash;
		}

		std::uint64_t identityHash(const worldgen::GeneratedWorld& world) {
			// Every field in declaration order: a field added to PlanetParams stops this compiling until it is here too.
			const auto& [starMass, starRadius, starTemperature, starAge, planetRadius, planetMass, rotationRate, axialTilt,
						 tectonicPlateCount, waterAmount, atmosphereStrength, planetAge, semiMajorAxis, eccentricity, seed,
						 gridSubdivision] = world.params;
			return hashFields(
				world.worldHash, starMass, starRadius, starTemperature, starAge, planetRadius, planetMass, rotationRate, axialTilt,
				tectonicPlateCount, waterAmount, atmosphereStrength, planetAge, semiMajorAxis, eccentricity, seed, gridSubdivision
			);
		}

		std::string fileName(std::uint64_t seed, std::uint64_t identity) {
			return std::format("{}{}-{:016x}.wsplanet", kNamePrefix, seed, identity);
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
			std::uint64_t identity = 0;
			const auto [identityEnd, identityError] = std::from_chars(seedEnd + 1, end, identity, 16);
			return identityError == std::errc{} && name == fileName(seed, identity);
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
			bool							datedAhead; // written when the clock was wrong, so the time says nothing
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
			std::vector<WorldFile>				  older;
			std::vector<WorldFile>				  partial;
			const std::filesystem::file_time_type now = std::filesystem::file_time_type::clock::now();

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
					(isPartial ? partial : older)
						.push_back(
							{.path = entry->path(), .name = std::move(*name), .written = written, .datedAhead = written > now + kClockMargin}
						);
				}
			}
			if (error) {
				LOG_WARNING(Game, "Couldn't list the worlds folder, so no old world is deleted: %s", error.message().c_str());
				return;
			}

			for (const WorldFile& file : partial) {
				if (file.datedAhead || now - file.written > kAbandonedAfter) {
					removeFile(file);
				}
			}

			// Newest first, by name where the times tie
			std::ranges::sort(older, [](const WorldFile& left, const WorldFile& right) {
				if (left.datedAhead != right.datedAhead) {
					return right.datedAhead;
				}
				return left.written != right.written ? left.written > right.written : left.name < right.name;
			});
			for (std::size_t index = kKeptWorldCount - 1; index < older.size(); ++index) {
				removeFile(older[index]);
			}
		}

	} // namespace

	std::string worldFileName(const worldgen::GeneratedWorld& world) {
		return fileName(world.params.seed, identityHash(world));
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

	void WorldSaver::save(std::shared_ptr<const worldgen::GeneratedWorld> world) noexcept {
		try {
			// Before the queue takes the world, so without a thread nothing is left waiting for one.
			if (!worker.joinable()) {
				worker = std::jthread([this](const std::stop_token& stop) { run(stop); });
			}
			{
				const std::scoped_lock lock(mutex);
				waiting.push_back(std::move(world));
			}
			worldWaiting.notify_one();
		} catch (const std::exception& failure) {
			LOG_ERROR(Game, "The world landed on can't be saved: %s", failure.what());
		}
	}

	void WorldSaver::run(const std::stop_token& stop) {
		while (true) {
			std::shared_ptr<const worldgen::GeneratedWorld> world;
			{
				std::unique_lock lock(mutex);
				// A stop ends the wait, not the queue: the worlds still in it are written first.
				if (!worldWaiting.wait(lock, stop, [this] { return !waiting.empty(); })) {
					return;
				}
				world = std::move(waiting.front());
				waiting.pop_front();
			}
			try {
				saveWorld(*world, folder);
			} catch (const std::exception& failure) {
				LOG_ERROR(Game, "The world couldn't be saved: %s", failure.what());
			}
		}
	}

} // namespace world_sim
