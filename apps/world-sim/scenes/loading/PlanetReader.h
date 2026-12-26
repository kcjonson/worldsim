#pragma once

// Reads one planet file on a worker, so the frames go on while its gigabytes come in and are checked, and keeps the
// planet for everyone who asks. Its calls are the main thread's.

#include <worldgen/io/PlanetIO.h>

#include <atomic>
#include <filesystem>
#include <future>
#include <optional>
#include <stop_token>

namespace world_sim {

	class PlanetReader {
	  public:
		PlanetReader() = default;
		PlanetReader(const PlanetReader&) = delete;
		PlanetReader& operator=(const PlanetReader&) = delete;
		~PlanetReader();

		// Starts the file's read, unless one is going on or has given its planet. One that failed is tried again.
		void start(std::filesystem::path path);
		// The share of the file read and checked, 0 to 1.
		[[nodiscard]] float progress() const { return share; }
		// What the read came to, null until its worker is done. Good until the next start.
		[[nodiscard]] const worldgen::PlanetRead* result();
		// Ends a read going on early and drops it, waiting for its worker: some milliseconds, plus giving back the
		// memory it had read into.
		void stop();

	  private:
		std::atomic<float>				  share{0.0F};
		std::stop_source				  stopping;
		std::future<worldgen::PlanetRead> read;
		std::optional<worldgen::PlanetRead> finished;
	};

	// The run's one reader of the Quick Start planet, for the menu's backdrop and the loading scene. Its planet is kept
	// to the end of the run, and a read still going on then is stopped.
	PlanetReader& quickstartPlanetReader();

} // namespace world_sim
