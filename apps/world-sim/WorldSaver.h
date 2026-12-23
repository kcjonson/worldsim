#pragma once

// Keeps the worlds the player lands on as planet files in one folder, the newest kKeptWorldCount of them.
// Nothing reads them yet: a saved game will need the world it was played on.

#include <worldgen/data/GeneratedWorld.h>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

namespace world_sim {

	inline constexpr std::size_t kKeptWorldCount = 10;

	/// planet-<seed>-<identity>.wsplanet, the identity a hash of the world hash and every planet parameter: one seed
	/// with other settings is another planet, and the world hash misses a setting no tile shows (the axial tilt).
	/// A planet loaded back from its file has the same name.
	[[nodiscard]] std::string worldFileName(const worldgen::GeneratedWorld& world);

	/// Writes the world into `folder`, which it makes if need be, over the file of an earlier landing on the same
	/// world. Then deletes the oldest world files past kKeptWorldCount, never the one just written, and the partial
	/// files a crash left. Only regular files directly in `folder` with exactly the names written here count.
	/// False, logged, with nothing deleted, when the world couldn't be written.
	bool saveWorld(const worldgen::GeneratedWorld& world, const std::filesystem::path& folder);

	/// Runs saveWorld on a worker. Main owns it, outside every scene, so a save goes on whichever scene is up, and
	/// the destructor waits for it: a world landed on is always kept. That wait at a quit is at most the rest of
	/// the write, 1.4 GB at the world creator's largest planet.
	class WorldSaver {
	  public:
		explicit WorldSaver(std::filesystem::path worldsFolder);

		/// Returns at once. Saves run one at a time, in the order asked for.
		void save(std::shared_ptr<const worldgen::GeneratedWorld> world);

	  private:
		std::filesystem::path folder;
		std::jthread		  worker; // the newest save, which joins the one before it
	};

} // namespace world_sim
