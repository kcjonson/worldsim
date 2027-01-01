#include "OrderRecorder.h"

#include <assets/AssetRegistry.h>
#include <cedar/utils/Log.h>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace world_sim {

	namespace {

		using ecs::ChecksumPart;

		struct Reach {
			std::string_view		  verb;
			std::vector<ChecksumPart> parts;
		};

		/// The parts of the simulation each order changes before the next update.
		const std::array kReaches = {
			Reach{"speed", {ChecksumPart::Clock}},
			Reach{"mark", {ChecksumPart::Goals}},
			Reach{"unmark", {ChecksumPart::Goals}},
			Reach{"craft", {ChecksumPart::Goals}},
			Reach{"uncraft", {ChecksumPart::Goals}},
			Reach{"store", {ChecksumPart::Goals}},
			Reach{"priority", {ChecksumPart::Goals, ChecksumPart::Tasks}}, // the needs a colonist was forbidden go stale
			Reach{"owner", {ChecksumPart::Inventories, ChecksumPart::Memories}},
			Reach{"communal", {ChecksumPart::Inventories, ChecksumPart::Memories}},
			Reach{"control", {ChecksumPart::Goals, ChecksumPart::Tasks, ChecksumPart::Routes, ChecksumPart::Memories}},
			Reach{"release", {ChecksumPart::Goals, ChecksumPart::Tasks, ChecksumPart::Routes}},
			Reach{"move", {ChecksumPart::Goals, ChecksumPart::Tasks, ChecksumPart::Routes}},
			Reach{"place", {ChecksumPart::Positions, ChecksumPart::Inventories, ChecksumPart::Goals, ChecksumPart::Memories}},
			Reach{"pack", {ChecksumPart::Positions, ChecksumPart::Inventories, ChecksumPart::Goals, ChecksumPart::Memories}},
			Reach{"take_apart", {ChecksumPart::Positions, ChecksumPart::Inventories, ChecksumPart::Construction, ChecksumPart::Goals, ChecksumPart::Memories}},
			Reach{"cancel_take_apart", {ChecksumPart::Construction, ChecksumPart::Goals}},
			Reach{"foundation", {ChecksumPart::Positions, ChecksumPart::Construction}},
			Reach{"wall", {ChecksumPart::Positions, ChecksumPart::Construction}},
			Reach{"opening", {ChecksumPart::Positions, ChecksumPart::Construction}},
			Reach{"door", {ChecksumPart::Construction}},
			Reach{"demolish", {ChecksumPart::Construction, ChecksumPart::Goals}},
			Reach{"field", {ChecksumPart::Positions, ChecksumPart::Fields}},
			Reach{"field_rows", {ChecksumPart::Fields}},
			Reach{"field_crop", {ChecksumPart::Fields}},
			Reach{"field_name", {ChecksumPart::Fields}},
			Reach{"field_remove", {ChecksumPart::Positions, ChecksumPart::Goals, ChecksumPart::Fields}},
		};

		/// A site goes with its order, and the checksum counts every thing there is among the inventories.
		const std::array kRemovedSiteReaches = {ChecksumPart::Positions, ChecksumPart::Inventories, ChecksumPart::Memories};

		bool removesSite(const RecordedLine& line) {
			if (line.verb != "unmark") {
				return false;
			}
			const auto* definition = assets::AssetRegistry::Get().getDefinition(std::string(line.value("thing")));
			return definition != nullptr && definition->isSite();
		}

		bool reaches(const RecordedLine& line, ChecksumPart part) {
			if (removesSite(line) && std::ranges::find(kRemovedSiteReaches, part) != kRemovedSiteReaches.end()) {
				return true;
			}
			const auto reach = std::ranges::find(kReaches, line.verb, &Reach::verb);
			return reach != kReaches.end() && std::ranges::find(reach->parts, part) != reach->parts.end();
		}

	} // namespace

	std::unique_ptr<OrderRecorder> OrderRecorder::begin(const std::filesystem::path& file, const Args& args) {
		std::ofstream out(file, std::ios::binary | std::ios::trunc);
		out << textOf(args.start) << std::flush;
		if (!out) {
			LOG_ERROR(Game, "The orders can't be recorded: %s can't be written", file.string().c_str());
			return nullptr;
		}
		LOG_INFO(Game, "Recording orders to %s", file.string().c_str());
		return std::unique_ptr<OrderRecorder>(new OrderRecorder(std::move(out), args));
	}

	OrderRecorder::OrderRecorder(std::ofstream file, const Args& args)
		: world(args.world),
		  construction(args.construction),
		  fields(args.fields),
		  worked(args.worked),
		  entries(args.entries),
		  out(std::move(file)),
		  before(playerStateOf(world, construction, fields)),
		  sumBefore(ecs::checksumOf(world, &construction, &fields, &worked)) {}

	void OrderRecorder::beforeUpdate() {
		std::vector<RecordedLine> lines = ordersBetween(before, playerStateOf(world, construction, fields), entries);
		// Something with no words for it is known to have changed, whatever parts it reached.
		if (std::ranges::find(lines, kUnrecordedVerb, &RecordedLine::verb) == lines.end()) {
			for (const ChecksumPart part : sumBefore.partsUnlike(ecs::checksumOf(world, &construction, &fields, &worked))) {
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
		before = playerStateOf(world, construction, fields);
		sumBefore = ecs::checksumOf(world, &construction, &fields, &worked);
	}

	void OrderRecorder::write(RecordedLine line) {
		if (!out) {
			return;
		}
		const bool		  unrecorded = line.verb == kUnrecordedVerb;
		const std::string text = textOf(RecordedOrder{.seconds = secondsRun, .line = std::move(line)});
		out << text << std::flush;
		if (!out) {
			LOG_ERROR(Game, "The orders are recorded no further: the file can't be written");
		} else if (unrecorded && !toldOfUnrecorded) {
			toldOfUnrecorded = true;
			LOG_WARNING(Game, "The recording won't play out the same: %s", text.c_str());
		}
	}

	std::unique_ptr<OrderRecorder> OrderRecordings::next(const OrderRecorder::Args& args) {
		std::filesystem::path file = first;
		std::error_code		  unreadable; // then the open fails too, and says so
		for (int number = 2; begun && (file == first || std::filesystem::exists(file, unreadable)); ++number) {
			file.replace_filename(first.stem());
			file += "-" + std::to_string(number);
			file += first.extension();
		}
		std::unique_ptr<OrderRecorder> recorder = OrderRecorder::begin(file, args);
		begun = begun || recorder != nullptr;
		return recorder;
	}

} // namespace world_sim
