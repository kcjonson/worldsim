#pragma once

// Builds a list of selection silhouettes in the background (AssetRegistry::prewarmSilhouettes), on the pattern of the
// renderer's LevelBuilder: one std::jthread, stopped and joined by its destructor. Each job builds one silhouette and
// hands it to `file`; nothing here waits on the caller, and the caller never waits on it but to stop it. Between jobs,
// and before handing a result over, the stop token is checked, so a stop waits for at most the build in progress.
// One thread, not a pool: in Debug, eight building threads held the game's own load from 35 s to 111 s and two to
// 55 s, all of it contention for what the load shares with them (the debug heap's one lock, which the unions take on
// every allocation), not for cores.

#include "assets/MeshSilhouette.h"

#include <atomic>
#include <cstddef>
#include <functional>
#include <optional>
#include <stop_token>
#include <thread>

namespace assets {

	class SilhouettePrewarm {
	  public:
		/// Builds the silhouette of one job (by its index), on the worker; nullopt when there is nothing to file. The
		/// stop token is the worker's, for a build that wants to end early.
		using BuildFn = std::function<std::optional<AssetSilhouette>(size_t job, const std::stop_token& stop)>;
		/// Takes one finished silhouette, on the worker, never after a stop was requested.
		using FileFn = std::function<void(size_t job, AssetSilhouette&& silhouette)>;

		SilhouettePrewarm(size_t jobCount, BuildFn build, FileFn file);
		~SilhouettePrewarm();
		SilhouettePrewarm(const SilhouettePrewarm&) = delete;
		SilhouettePrewarm& operator=(const SilhouettePrewarm&) = delete;
		SilhouettePrewarm(SilhouettePrewarm&&) = delete;
		SilhouettePrewarm& operator=(SilhouettePrewarm&&) = delete;

		/// Whether every job has been built and filed (false while stopped short).
		[[nodiscard]] bool done() const { return finished.load(std::memory_order_acquire); }

		/// Blocks until every job is filed. Never returns for one that is stopped short: for tests, on a builder nothing stops.
		void waitUntilDone() const { finished.wait(false, std::memory_order_acquire); }

	  private:
		void run(const std::stop_token& stop);

		size_t			  jobCount = 0;
		BuildFn			  build;
		FileFn			  file;
		std::atomic<bool> finished{false};

		std::jthread worker; // last: started once everything it reads is constructed, joined first
	};

} // namespace assets
