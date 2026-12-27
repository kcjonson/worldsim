#include "OrderRecorder.h"

#include <cedar/utils/Log.h>

#include <algorithm>
#include <array>
#include <initializer_list>
#include <string_view>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		using ecs::ChecksumPart;

		struct Reach {
			std::string_view					verb;
			std::initializer_list<ChecksumPart> parts;
		};

		/// The parts of the simulation each order changes before the next update.
		const std::array kReaches = {
			Reach{"speed", {ChecksumPart::Clock}},
			Reach{"mark", {ChecksumPart::Goals}},
			Reach{"unmark", {ChecksumPart::Goals}},
			Reach{"craft", {ChecksumPart::Goals}},
			Reach{"uncraft", {ChecksumPart::Goals}},
			Reach{"store", {ChecksumPart::Goals}},
			Reach{"priority", {ChecksumPart::Goals}},
			Reach{"owner", {ChecksumPart::Inventories, ChecksumPart::Memories}},
			Reach{"communal", {ChecksumPart::Inventories, ChecksumPart::Memories}},
			Reach{"control", {ChecksumPart::Goals, ChecksumPart::Tasks, ChecksumPart::Routes, ChecksumPart::Memories}},
			Reach{"release", {ChecksumPart::Goals, ChecksumPart::Tasks, ChecksumPart::Routes}},
			Reach{"move", {ChecksumPart::Goals, ChecksumPart::Tasks, ChecksumPart::Routes}},
			Reach{"place", {ChecksumPart::Positions, ChecksumPart::Inventories, ChecksumPart::Goals}},
			Reach{"pack", {ChecksumPart::Positions, ChecksumPart::Inventories, ChecksumPart::Goals}},
			Reach{"foundation", {ChecksumPart::Positions, ChecksumPart::Construction}},
			Reach{"wall", {ChecksumPart::Positions, ChecksumPart::Construction}},
			Reach{"opening", {ChecksumPart::Positions, ChecksumPart::Construction}},
			Reach{"demolish", {ChecksumPart::Construction, ChecksumPart::Goals}},
		};

		bool reaches(const RecordedLine& line, ChecksumPart part) {
			const auto reach = std::ranges::find(kReaches, line.verb, &Reach::verb);
			return reach != kReaches.end() && std::ranges::find(reach->parts, part) != reach->parts.end();
		}

	} // namespace

	OrderRecorder::OrderRecorder(const Args& args)
		: world(args.world),
		  construction(args.construction),
		  entries(args.entries),
		  out(args.file, std::ios::binary | std::ios::trunc),
		  before(playerStateOf(world, construction)),
		  sumBefore(ecs::checksumOf(world, &construction)) {
		if (!out) {
			LOG_ERROR(Game, "The orders can't be recorded: %s can't be written", args.file.string().c_str());
		}
		out << textOf(args.start) << std::flush;
	}

	void OrderRecorder::beforeUpdate() {
		std::vector<RecordedLine> lines = ordersBetween(before, playerStateOf(world, construction), entries);
		// Something with no words for it is known to have changed, whatever parts it reached.
		if (std::ranges::find(lines, kUnrecordedVerb, &RecordedLine::verb) == lines.end()) {
			for (const ChecksumPart part : sumBefore.partsUnlike(ecs::checksumOf(world, &construction))) {
				if (std::ranges::none_of(lines, [part](const RecordedLine& line) { return reaches(line, part); })) {
					lines.push_back({.verb = kUnrecordedVerb, .values = {{"what", ecs::checksumPartName(part)}}});
				}
			}
		}
		for (RecordedLine& line : lines) {
			write(std::move(line));
		}
	}

	void OrderRecorder::afterUpdate(double seconds) {
		secondsRun += seconds;
		before = playerStateOf(world, construction);
		sumBefore = ecs::checksumOf(world, &construction);
	}

	void OrderRecorder::write(RecordedLine line) {
		out << textOf(RecordedOrder{.seconds = secondsRun, .line = std::move(line)}) << std::flush;
	}

} // namespace world_sim
