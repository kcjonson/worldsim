#pragma once

// Builds skeleton figures' meshes on threads of its own (docs/technical/rendering/skeleton-figures.md, section 5.15).
// The frame asks for each figure's newest pose and draws the newest mesh it has been given meanwhile. A figure has one
// build queued or running at most: a newer pose takes the place of one still queued, and waits for one that runs, so
// when there are more figures than the threads keep up with, each is built in turn and all of them skip steps alike.
// What a frame cannot draw without is built at once on the same threads, ahead of the queue, with the caller helping.
//
// A job holds everything its build reads, so the asset registry may reload and the figure may go while it runs.

#include "world/rendering/FigureKey.h"

#include <assets/figure/FigureCover.h>
#include <assets/figure/FigureLook.h>
#include <assets/figure/FigureMesh.h>
#include <ecs/EntityID.h>

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <stop_token>
#include <thread>
#include <unordered_map>
#include <vector>

namespace worldview {

	class FigureBuilder {
	  public:
		struct Job {
			ecs::EntityID							  figure = 0;
			FigureBuild								  build;
			std::shared_ptr<const assets::FigureLook> look;
			std::shared_ptr<const assets::CoverCloth> cloth; ///< null for none
		};
		struct Finished {
			Job										  job;
			std::shared_ptr<const assets::FigureMesh> mesh; ///< never null; its `error` says why a build failed
			uint32_t								  microseconds = 0;
		};

		/// Three threads on a machine of eight hardware threads and five on a larger one: the game's own frame, the sim's
		/// and the terrain's workers need the rest.
		[[nodiscard]] static unsigned threadsFor(unsigned hardwareThreads);

		explicit FigureBuilder(unsigned threadCount = threadsFor(std::thread::hardware_concurrency()));
		/// Waits for the builds that run and drops the rest.
		~FigureBuilder();
		FigureBuilder(const FigureBuilder&) = delete;
		FigureBuilder& operator=(const FigureBuilder&) = delete;

		/// The mesh `job.figure` wants next. In place of the one it has queued; ignored while one of its own runs.
		void ask(Job job);
		/// `figure` wants nothing any more: what it asked for is not built, or not handed over.
		void drop(ecs::EntityID figure);
		void dropAll();

		/// What was built since the last call.
		[[nodiscard]] std::vector<Finished> takeFinished();

		/// Builds every one of `jobs` before returning, in their order.
		[[nodiscard]] std::vector<Finished> buildNow(std::vector<Job> jobs);

		/// Until nothing is queued or running, for a test that wants what was asked for.
		void waitUntilIdle();

	  private:
		/// The jobs buildNow waits for.
		struct Together {
			std::vector<Job>	  jobs;
			std::vector<Finished> results;
			size_t				  next = 0;
			size_t				  done = 0;
		};
		struct Queued {
			uint64_t number = 0;
			Job		 job;
		};

		void			run(const std::stop_token& stop);
		static Finished built(Job job);
		/// Builds the next of `together`, with `lock` let go while it does.
		void buildOne(std::unique_lock<std::mutex>& lock);

		std::mutex					mutex;
		std::condition_variable_any wake;	 // there is something to build
		std::condition_variable		settled; // something was built
		std::deque<Queued>			queue;	 // longest waiting first
		/// The number of each figure's job that is queued or running and still wanted.
		std::unordered_map<ecs::EntityID, uint64_t> wanted;
		std::vector<Finished>						finished;
		Together*									together = nullptr;
		size_t										running = 0;
		uint64_t									numbered = 0;
		std::vector<std::jthread>					threads; // last: joined before what they read goes
	};

} // namespace worldview
