#pragma once

// Keeps the worlds the player lands on as planet files in one folder, the newest kKeptWorldCount of them.
// Nothing reads them yet: a saved game will need the world it was played on.

#include <worldgen/data/GeneratedWorld.h>

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <stop_token>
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
	/// files a crash left. A file dated in the future, by a clock that was wrong, counts as the oldest. Only regular files directly in `folder` with exactly the names written here count.
	/// False, logged, with nothing deleted, when the world couldn't be written.
	bool saveWorld(const worldgen::GeneratedWorld& world, const std::filesystem::path& folder);

	/// Runs saveWorld on a worker. Main owns it, outside every scene, so a save goes on whichever scene is up, and
	/// the destructor waits for every save asked for: a world landed on is always kept. That wait at a quit is the
	/// rest of the running write and all of each one queued behind it, 1.4 GB apiece at the world creator's largest
	/// planet. A queued save holds its world in memory. One that ends during a quit logs after the App has closed
	/// the log file, so how it went is only on stdout.
	class WorldSaver {
	  public:
		explicit WorldSaver(std::filesystem::path worldsFolder);

		/// Returns at once and never throws: a save that can't be queued is logged and dropped. Saves run one at a
		/// time, in the order asked for.
		void save(std::shared_ptr<const worldgen::GeneratedWorld> world) noexcept;

	  private:
		void run(const std::stop_token& stop);

		std::filesystem::path										 folder;
		std::mutex													 mutex;
		std::condition_variable_any									 worldWaiting;
		std::deque<std::shared_ptr<const worldgen::GeneratedWorld>> waiting; // under mutex
		std::jthread												 worker;  // from the first save; last, so it ends first
	};

} // namespace world_sim
