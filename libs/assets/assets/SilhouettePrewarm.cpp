#include "assets/SilhouettePrewarm.h"

#include <utils/Log.h>

#include <chrono>
#include <exception>
#include <utility>

namespace assets {

	SilhouettePrewarm::SilhouettePrewarm(size_t jobCount, BuildFn build, FileFn file, HoldFn hold)
		: jobCount(jobCount),
		  build(std::move(build)),
		  file(std::move(file)),
		  hold(std::move(hold)),
		  worker([this](const std::stop_token& stop) { run(stop); }) {}

	SilhouettePrewarm::~SilhouettePrewarm() {
		worker.request_stop();
	}

	void SilhouettePrewarm::run(const std::stop_token& stop) {
		const auto start = std::chrono::steady_clock::now();
		for (size_t job = 0; job < jobCount; ++job) {
			if (hold) {
				hold(stop);
			}
			if (stop.stop_requested()) {
				return;
			}
			try {
				std::optional<AssetSilhouette> silhouette = build(job);
				if (stop.stop_requested()) {
					return;
				}
				if (silhouette.has_value()) {
					file(job, std::move(*silhouette));
				}
			} catch (const std::exception& failure) {
				LOG_ERROR(Engine, "A background silhouette build threw: %s", failure.what());
			}
		}
		finished.store(true, std::memory_order_release);
		LOG_INFO(
			Engine,
			"Built %zu selection silhouettes in the background in %.1f ms",
			jobCount,
			std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()
		);
	}

} // namespace assets
