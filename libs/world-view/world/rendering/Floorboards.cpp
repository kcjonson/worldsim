#include "world/rendering/Floorboards.h"

#include <assets/StrokeBands.h>

#include <cedar/vector/Tessellator.h>
#include <cedar/vector/Types.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <limits>
#include <optional>
#include <span>
#include <utility>

namespace worldview {

	namespace {

		using geometry::Vec2i64;

		/// A stretch of a joint under this long is not drawn.
		constexpr double kNoLengthMm = 1.0;

		std::uint64_t splitMix64(std::uint64_t value) {
			value += 0x9E3779B97F4A7C15ULL;
			value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9ULL;
			value = (value ^ (value >> 27U)) * 0x94D049BB133111EBULL;
			return value ^ (value >> 31U);
		}

		/// A number in [0, 1) from the material's seed and the row.
		double rowNoise(std::uint32_t seed, std::int64_t row) {
			const std::uint64_t mixed = splitMix64((static_cast<std::uint64_t>(seed) << 32U) ^ static_cast<std::uint64_t>(row));
			return static_cast<double>(mixed >> 11U) * 0x1.0p-53;
		}

		/// The board lattice: `s` along the boards and `t` across them, millimetres from the world origin.
		struct Lattice {
			glm::dvec2 along{1.0, 0.0};
			glm::dvec2 across{0.0, 1.0};

			explicit Lattice(Vec2i64 direction) {
				const glm::dvec2 vector{static_cast<double>(direction.x), static_cast<double>(direction.y)};
				const double	 length = glm::length(vector);
				if (length > 0.0) {
					along = vector / length;
					across = {-along.y, along.x};
				}
			}

			[[nodiscard]] glm::dvec2 of(Vec2i64 point) const {
				const glm::dvec2 plan{static_cast<double>(point.x), static_cast<double>(point.y)};
				return {glm::dot(plan, along), glm::dot(plan, across)};
			}

			/// The plan point of a lattice point, unrounded.
			[[nodiscard]] glm::dvec2 planOf(double s, double t) const { return along * s + across * t; }
		};

		glm::vec2 fromOrigin(glm::dvec2 point, Vec2i64 origin) {
			return {
				static_cast<float>((point.x - static_cast<double>(origin.x)) * 0.001),
				static_cast<float>((point.y - static_cast<double>(origin.y)) * 0.001),
			};
		}

		glm::vec2 fromOrigin(Vec2i64 point, Vec2i64 origin) {
			return {
				static_cast<float>(static_cast<double>(point.x - origin.x) * 0.001),
				static_cast<float>(static_cast<double>(point.y - origin.y) * 0.001),
			};
		}

		void appendTessellated(const std::vector<std::vector<glm::vec2>>& rings, cedar::Color color, FloorMesh& out) {
			std::vector<cedar::VectorPath> contours;
			for (const std::vector<glm::vec2>& ring : rings) {
				if (ring.size() >= 3) {
					contours.emplace_back(ring, true);
				}
			}
			if (contours.empty()) {
				return;
			}
			cedar::TessellatedMesh mesh;
			cedar::Tessellator	   tessellator;
			if (!tessellator.Tessellate(std::span<const cedar::VectorPath>(contours), mesh, cedar::TessellatorOptions{.useNonZeroFillRule = true})) {
				return;
			}
			const auto base = static_cast<std::uint32_t>(out.positions.size());
			out.positions.insert(out.positions.end(), mesh.vertices.begin(), mesh.vertices.end());
			out.colors.insert(out.colors.end(), mesh.vertices.size(), color);
			for (const std::uint16_t index : mesh.indices) {
				out.indices.push_back(base + index);
			}
		}

		/// One member's joints as they are found: the ring in lattice coordinates, and each centre line cut to the ring.
		class JointCutter {
		  public:
			JointCutter(const geometry::Ring& ring, const Lattice& lattice, double jointMm)
				: lattice(lattice),
				  jointMm(jointMm) {
				corners.reserve(ring.size());
				for (const Vec2i64& point : ring) {
					corners.push_back(lattice.of(point));
				}
			}

			/// The line `fixed` from `runFrom` to `runTo` along it, inside the ring: a row joint runs along `s` at a
			/// fixed `t`, an end joint along `t` at a fixed `s`. Empty when none of it is inside.
			[[nodiscard]] std::vector<std::array<glm::dvec2, 2>> cut(bool rowJoint, double fixed, double runFrom, double runTo) const {
				std::vector<std::array<glm::dvec2, 2>> spans;
				const std::vector<double>			   crossings = crossingsOf(rowJoint, fixed);
				for (const auto& [clearFrom, clearTo] : clearOfEdges(rowJoint, fixed, runFrom, runTo)) {
					for (std::size_t index = 0; index + 1 < crossings.size(); index += 2) {
						const double from = std::max(clearFrom, crossings[index]);
						const double to = std::min(clearTo, crossings[index + 1]);
						if (to - from > kNoLengthMm) {
							spans.push_back(rowJoint ? std::array{lattice.planOf(from, fixed), lattice.planOf(to, fixed)}
													 : std::array{lattice.planOf(fixed, from), lattice.planOf(fixed, to)});
						}
					}
				}
				return spans;
			}

			/// How far along the rows the ring reaches between the lines `t = low` and `t = high`: the least and most
			/// `s` of its corners in the band and of its edges' crossings of the two lines. None when the ring has no
			/// part in the band.
			[[nodiscard]] std::optional<std::pair<double, double>> reachIn(double low, double high) const {
				double			  least = std::numeric_limits<double>::max();
				double			  most = std::numeric_limits<double>::lowest();
				const std::size_t count = corners.size();
				for (std::size_t index = 0; index < count; ++index) {
					const glm::dvec2 first = corners[index];
					const glm::dvec2 second = corners[(index + 1) % count];
					if (first.y >= low && first.y <= high) {
						least = std::min(least, first.x);
						most = std::max(most, first.x);
					}
					for (const double line : {low, high}) {
						if ((first.y > line) != (second.y > line)) {
							const double along = first.x + (line - first.y) * (second.x - first.x) / (second.y - first.y);
							least = std::min(least, along);
							most = std::max(most, along);
						}
					}
				}
				if (least > most) {
					return std::nullopt;
				}
				return std::pair{least, most};
			}

		  private:
			/// Where the line crosses the ring, ascending along it: the line is inside the ring between each odd
			/// crossing and the next. An edge counts when its two ends are on different sides, an end on the line
			/// being on the low side, so a corner on the line is counted once or twice as the ring passes or turns
			/// back there.
			[[nodiscard]] std::vector<double> crossingsOf(bool rowJoint, double fixed) const {
				std::vector<double> crossings;
				const std::size_t	count = corners.size();
				for (std::size_t index = 0; index < count; ++index) {
					const glm::dvec2 first = corners[index];
					const glm::dvec2 second = corners[(index + 1) % count];
					const double	 firstOff = (rowJoint ? first.y : first.x) - fixed;
					const double	 secondOff = (rowJoint ? second.y : second.x) - fixed;
					if ((firstOff > 0.0) == (secondOff > 0.0)) {
						continue;
					}
					const double firstRun = rowJoint ? first.x : first.y;
					const double secondRun = rowJoint ? second.x : second.y;
					crossings.push_back(firstRun - firstOff * (secondRun - firstRun) / (secondOff - firstOff));
				}
				std::sort(crossings.begin(), crossings.end());
				return crossings;
			}

			/// The stretches of [runFrom, runTo] no ring edge runs along.
			[[nodiscard]] std::vector<std::pair<double, double>> clearOfEdges(bool rowJoint, double fixed, double runFrom, double runTo) const {
				std::vector<std::pair<double, double>> covered;
				const std::size_t					   count = corners.size();
				for (std::size_t index = 0; index < count; ++index) {
					const glm::dvec2 first = corners[index];
					const glm::dvec2 second = corners[(index + 1) % count];
					const double	 firstOff = (rowJoint ? first.y : first.x) - fixed;
					const double	 secondOff = (rowJoint ? second.y : second.x) - fixed;
					// Along the line: its two ends as near one line parallel to it as corners rounded to the millimetre
					// can be.
					const bool alongLine = std::abs(firstOff - secondOff) <= static_cast<double>(construction::kFoundationTouchToleranceMm);
					if (std::abs(firstOff) <= jointMm * 0.5 && std::abs(secondOff) <= jointMm * 0.5 && alongLine) {
						const double firstRun = rowJoint ? first.x : first.y;
						const double secondRun = rowJoint ? second.x : second.y;
						covered.emplace_back(std::min(firstRun, secondRun), std::max(firstRun, secondRun));
					}
				}
				std::sort(covered.begin(), covered.end());
				std::vector<std::pair<double, double>> clear;
				double								   from = runFrom;
				for (const auto& [coveredFrom, coveredTo] : covered) {
					if (coveredFrom - from > kNoLengthMm) {
						clear.emplace_back(from, std::min(coveredFrom, runTo));
					}
					from = std::max(from, coveredTo);
					if (from >= runTo) {
						break;
					}
				}
				if (runTo - from > kNoLengthMm) {
					clear.emplace_back(from, runTo);
				}
				return clear;
			}

			const Lattice&			lattice;
			double					jointMm;
			std::vector<glm::dvec2> corners; // the ring's, as (s, t)
		};

	} // namespace

	void appendMesh(const cedar::TessellatedMesh& mesh, FloorMesh& out) {
		const auto base = static_cast<std::uint32_t>(out.positions.size());
		out.positions.insert(out.positions.end(), mesh.vertices.begin(), mesh.vertices.end());
		out.colors.insert(out.colors.end(), mesh.colors.begin(), mesh.colors.end());
		for (const std::uint16_t index : mesh.indices) {
			out.indices.push_back(base + index);
		}
	}

	void appendFloorFill(const std::vector<geometry::Ring>& rings, Vec2i64 origin, cedar::Color color, FloorMesh& out) {
		std::vector<std::vector<glm::vec2>> contours;
		contours.reserve(rings.size());
		for (const geometry::Ring& ring : rings) {
			std::vector<glm::vec2>& contour = contours.emplace_back();
			contour.reserve(ring.size());
			for (const Vec2i64& point : ring) {
				contour.push_back(fromOrigin(point, origin));
			}
		}
		appendTessellated(contours, color, out);
	}

	double floorboardRowOffsetMm(const assets::FloorboardsLook& look, std::uint32_t seed, std::int64_t row) {
		const double turns =
			static_cast<double>(row) * static_cast<double>(look.rowStaggerFraction) + static_cast<double>(look.rowJitterFraction) * rowNoise(seed, row);
		return static_cast<double>(look.boardLengthMm) * (turns - std::floor(turns));
	}

	std::vector<FloorJoint> floorboardJoints(
		const construction::FloorMember& member, const assets::FloorboardsLook& look, std::uint32_t seed, double jointMeters, double featherMeters
	) {
		std::vector<FloorJoint> joints;
		const double			widthMm = static_cast<double>(look.boardWidthMm);
		const double			lengthMm = static_cast<double>(look.boardLengthMm);
		const double			jointMm = jointMeters * 1000.0;
		if (member.ring.size() < 3 || !(widthMm > 0.0) || !(lengthMm > 0.0) || !(jointMm > 0.0) || !(jointMm < widthMm)) {
			return joints;
		}
		// A row joint is whole from half a feather inside its band's edge, so an end joint cut square there has no
		// lighter notch where the two meet.
		const double	  wholeFromMm = std::max(0.0, (jointMm - featherMeters * 1000.0) * 0.5);
		const Lattice	  lattice(member.floorDirection);
		const JointCutter cutter(member.ring, lattice, jointMm);
		glm::dvec2		  low = lattice.of(member.ring.front());
		glm::dvec2		  high = low;
		for (const Vec2i64& point : member.ring) {
			const glm::dvec2 corner = lattice.of(point);
			low = {std::min(low.x, corner.x), std::min(low.y, corner.y)};
			high = {std::max(high.x, corner.x), std::max(high.y, corner.y)};
		}
		const auto firstRow = static_cast<std::int64_t>(std::floor((low.y - jointMm * 0.5) / widthMm));
		const auto lastRow = static_cast<std::int64_t>(std::ceil((high.y + jointMm * 0.5) / widthMm));
		for (std::int64_t row = firstRow; row <= lastRow; ++row) {
			const double rowLine = static_cast<double>(row) * widthMm;
			if (rowLine + jointMm * 0.5 >= low.y && rowLine - jointMm * 0.5 <= high.y) {
				std::vector<std::array<glm::dvec2, 2>> spans = cutter.cut(true, rowLine, low.x - 1.0, high.x + 1.0);
				if (!spans.empty()) {
					joints.push_back({.row = row, .endJoint = false, .spans = std::move(spans)});
				}
			}
			const double boardLow = rowLine + wholeFromMm;
			const double boardHigh = rowLine + widthMm - wholeFromMm;
			if (boardHigh <= low.y || boardLow >= high.y) {
				continue;
			}
			// Only the stretch of the row the ring reaches is tried, so the work follows the joints there are and not
			// the box round the ring.
			const std::optional<std::pair<double, double>> reach = cutter.reachIn(boardLow, boardHigh);
			if (!reach.has_value()) {
				continue;
			}
			const double offset = floorboardRowOffsetMm(look, seed, row);
			const auto	 firstJoint = static_cast<std::int64_t>(std::floor((reach->first - jointMm * 0.5 - offset) / lengthMm));
			const auto	 lastJoint = static_cast<std::int64_t>(std::ceil((reach->second + jointMm * 0.5 - offset) / lengthMm));
			for (std::int64_t joint = firstJoint; joint <= lastJoint; ++joint) {
				std::vector<std::array<glm::dvec2, 2>> spans = cutter.cut(false, offset + static_cast<double>(joint) * lengthMm, boardLow, boardHigh);
				if (!spans.empty()) {
					joints.push_back({.row = row, .endJoint = true, .spans = std::move(spans)});
				}
			}
			if (joints.size() > kMaxFloorJoints) {
				return {};
			}
		}
		return joints;
	}

	FloorboardCounts appendFloorboards(
		const construction::FloorMember& member, const assets::PatternDef& pattern, cedar::Color color, double jointMeters, double featherMeters,
		Vec2i64 origin, FloorMesh& out
	) {
		FloorboardCounts counts;
		appendFloorFill({member.ring}, origin, color, out);
		if (!pattern.floorboards.has_value() || !(jointMeters > 0.0)) {
			return counts;
		}
		const assets::FloorboardsLook& look = *pattern.floorboards;
		const cedar::Color			   jointColor{
			static_cast<float>(look.jointColor.r) / 255.0F,
			static_cast<float>(look.jointColor.g) / 255.0F,
			static_cast<float>(look.jointColor.b) / 255.0F,
			static_cast<float>(look.jointColor.a) / 255.0F,
		};
		cedar::TessellatedMesh line;
		for (const FloorJoint& joint : floorboardJoints(member, look, pattern.seed, jointMeters, featherMeters)) {
			++(joint.endJoint ? counts.endJoints : counts.rowJoints);
			for (const std::array<glm::dvec2, 2>& span : joint.spans) {
				line.vertices.clear();
				line.colors.clear();
				line.indices.clear();
				assets::appendFeatheredLine(
					fromOrigin(span[0], origin), fromOrigin(span[1], origin), jointColor, static_cast<float>(jointMeters), static_cast<float>(featherMeters),
					line
				);
				appendMesh(line, out);
			}
		}
		return counts;
	}

} // namespace worldview
