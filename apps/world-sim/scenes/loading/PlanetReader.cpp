#include "scenes/loading/PlanetReader.h"

#include <chrono>
#include <utility>

namespace world_sim {

	PlanetReader::~PlanetReader() {
		stop();
	}

	void PlanetReader::start(std::filesystem::path path) {
		if (read.valid() || (finished && finished->world)) {
			return;
		}
		finished.reset();
		share = 0.0F;
		stopping = std::stop_source();
		read = std::async(std::launch::async, [this, path = std::move(path), stop = stopping.get_token()] {
			return worldgen::readPlanet(path, stop, [this](float done) { share = done; });
		});
	}

	const worldgen::PlanetRead* PlanetReader::result() {
		if (read.valid() && read.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
			finished = read.get();
		}
		return finished ? &*finished : nullptr;
	}

	void PlanetReader::stop() {
		stopping.request_stop();
		if (read.valid()) {
			read.wait();
			read = {};
		}
	}

	PlanetReader& quickstartPlanetReader() {
		static PlanetReader reader;
		return reader;
	}

} // namespace world_sim
