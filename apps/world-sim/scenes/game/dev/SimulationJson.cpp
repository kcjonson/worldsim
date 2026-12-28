#include "scenes/game/dev/SimulationJson.h"

#include "scenes/game/dev/DevJson.h"

#include <iomanip>
#include <sstream>

namespace world_sim {

	namespace {

		constexpr double kMicrosecondsPerMillisecond = 1000.0;

		double microsecondsEach(double milliseconds, uint64_t count) {
			return count > 0 ? kMicrosecondsPerMillisecond * milliseconds / static_cast<double>(count) : 0.0;
		}

		void write(std::ostringstream& out, const char* name, const ecs::MoverCost& cost) {
			if (cost.visits > 0) {
				out << ",\"" << name << "\":{\"visits\":" << cost.visits
					<< ",\"microsecondsEach\":" << jsonNumber(microsecondsEach(cost.milliseconds, cost.visits)) << "}";
			}
		}

		void write(std::ostringstream& out, const ecs::SightCounts& sight) {
			const auto eachPass = [&](uint64_t count) { return jsonNumber(static_cast<double>(count) / static_cast<double>(sight.passes)); };
			out << ",\"sight\":{\"passes\":" << sight.passes << ",\"looksEach\":" << eachPass(sight.looks)
				<< ",\"stoodStillEach\":" << eachPass(sight.stoodStill) << ",\"unchangedEach\":" << eachPass(sight.unchanged)
				<< ",\"microsecondsEach\":" << jsonNumber(microsecondsEach(sight.milliseconds, sight.passes))
				<< ",\"countingMicrosecondsEach\":" << jsonNumber(microsecondsEach(sight.countingMilliseconds, sight.passes)) << ",\"parts\":{";
			for (std::size_t index = 0; index < ecs::kSightPartNames.size(); ++index) {
				out << (index > 0 ? "," : "") << "\"" << ecs::kSightPartNames[index]
					<< "\":" << jsonNumber(microsecondsEach(sight.partMilliseconds[index], sight.passes));
			}
			out << "}}";
		}

		void write(std::ostringstream& out, const ecs::DecisionCount& count) {
			out << "{\"made\":" << count.made << ",\"changed\":" << count.changed << ",\"milliseconds\":" << jsonNumber(count.milliseconds)
				<< "}";
		}

		void write(std::ostringstream& out, const char* name, const ecs::DecisionCounts& counts, ecs::MoverKind kind) {
			out << "\"" << name << "\":{\"total\":";
			write(out, counts.total(kind));
			out << ",\"causes\":{";
			const char* comma = "";
			for (std::size_t index = 0; index < ecs::kDecisionCauses; ++index) {
				const ecs::DecisionCount& count = counts.of(kind, static_cast<ecs::DecisionCause>(index));
				if (count.made > 0) {
					out << comma << "\"" << ecs::kDecisionCauseNames[index] << "\":";
					write(out, count);
					comma = ",";
				}
			}
			out << "}}";
		}

	} // namespace

	std::string costJson(const std::vector<ecs::SystemCost>& costs, const ecs::SightCounts& sight, const MoversNow& movers, bool timesMovers) {
		std::ostringstream out;
		out << "{\"colonists\":" << movers.colonists << ",\"animals\":" << movers.animals
			<< ",\"timesMovers\":" << (timesMovers ? "true" : "false") << ",\"systems\":[";
		const char* comma = "";
		for (const ecs::SystemCost& cost : costs) {
			out << comma << "{\"name\":\"" << jsonEscape(cost.name) << "\",\"updates\":" << cost.updates
				<< ",\"microsecondsEach\":" << jsonNumber(microsecondsEach(cost.updateMilliseconds, cost.updates))
				<< ",\"longestMicroseconds\":" << jsonNumber(kMicrosecondsPerMillisecond * cost.longestUpdateMilliseconds)
				<< ",\"endTickMicrosecondsEach\":" << jsonNumber(microsecondsEach(cost.endTickMilliseconds, cost.updates));
			write(out, "colonists", cost.colonists);
			write(out, "animals", cost.animals);
			out << "}";
			comma = ",";
		}
		out << "]";
		if (sight.passes > 0) {
			write(out, sight);
		}
		out << "}";
		return out.str();
	}

	std::string decisionsJson(const ecs::DecisionCounts& counts) {
		std::ostringstream out;
		out << "{";
		write(out, "colonists", counts, ecs::MoverKind::Colonist);
		out << ",";
		write(out, "animals", counts, ecs::MoverKind::Animal);
		out << ",\"claimIndexBuilds\":" << counts.claimIndexBuilds() << "}";
		return out.str();
	}

	std::string checksumJson(const ecs::SimulationChecksum& sum) {
		std::ostringstream out;
		out << "{" << std::hex << std::setfill('0');
		for (std::size_t index = 0; index < ecs::kChecksumParts; ++index) {
			out << (index > 0 ? "," : "") << "\"" << ecs::checksumPartName(static_cast<ecs::ChecksumPart>(index)) << "\":\""
				<< std::setw(16) << sum.parts[index] << "\"";
		}
		out << "}";
		return out.str();
	}

} // namespace world_sim
