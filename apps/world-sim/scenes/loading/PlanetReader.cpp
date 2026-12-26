#include "scenes/loading/PlanetReader.h"

#include <chrono>
#include <utility>

namespace world_sim {

	PlanetReader::~PlanetReader() {
		cancel();
	}

	void PlanetReader::start(std::filesystem::path path) {
		cancel();
		share = 0.0F;
		stopping = std::stop_source();
		read = std::async(std::launch::async, [this, path = std::move(path), stop = stopping.get_token()] {
			return worldgen::readPlanet(path, stop, [this](float done) { share = done; });
		});
	}

	bool PlanetReader::reading() const {
		return read.valid() && read.wait_for(std::chrono::seconds(0)) != std::future_status::ready;
	}

	std::optional<worldgen::PlanetRead> PlanetReader::take() {
		if (!read.valid() || reading()) {
			return std::nullopt;
		}
		return read.get();
	}

	void PlanetReader::requestStop() {
		stopping.request_stop();
	}

	void PlanetReader::cancel() {
		requestStop();
		if (read.valid()) {
			read.wait();
			read = {};
		}
	}

} // namespace world_sim
