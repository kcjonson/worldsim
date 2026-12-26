#pragma once

// Reads one planet file on a worker, so the frames go on while its gigabytes come in and are checked.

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

		// Cancels any read already running, then starts this file's.
		void start(std::filesystem::path path);
		// The share of the file read and checked, 0 to 1.
		[[nodiscard]] float progress() const { return share; }
		// True from start until the worker is done, stopped or not.
		[[nodiscard]] bool reading() const;
		// What the read came to, once, after the worker is done.
		[[nodiscard]] std::optional<worldgen::PlanetRead> take();

		// Asks the read to end early, without waiting for it.
		void requestStop();
		// Requests stop and waits for the worker; what it read is dropped.
		void cancel();

	  private:
		std::atomic<float>				  share{0.0F};
		std::stop_source				  stopping;
		std::future<worldgen::PlanetRead> read;
	};

} // namespace world_sim
