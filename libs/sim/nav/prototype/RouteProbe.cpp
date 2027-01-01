#include "RouteProbe.h"

#include "Checks.h"
#include "InPlaceMesh.h"
#include "Stage.h"

#include <nav/NavInputBuilder.h>

#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace prototype {

	using geometry::globe::KindMesh;
	using geometry::globe::NavOutline;
	using geometry::globe::PatchEdits;
	using geometry::globe::Place;

	namespace {

		struct SolidEdge {
			glm::dvec2	 from;
			glm::dvec2	 to;
			std::int64_t provenance;
		};

		double across(const glm::dvec2& one, const glm::dvec2& other) {
			return one.x * other.y - one.y * other.x;
		}

		struct Near {
			double	   meters = std::numeric_limits<double>::infinity();
			glm::dvec2 onWay{};
			glm::dvec2 onSolid{};
		};

		void takeNearest(Near& near, const glm::dvec2& spot, const glm::dvec2& from, const glm::dvec2& to, bool isSpotOnWay) {
			const glm::dvec2 line = to - from;
			const double	 along = std::clamp(glm::dot(spot - from, line) / std::max(glm::dot(line, line), 1.0e-12), 0.0, 1.0);
			const glm::dvec2 foot = from + line * along;
			const double	 meters = glm::length(foot - spot);
			if (meters < near.meters) {
				near = isSpotOnWay ? Near{meters, spot, foot} : Near{meters, foot, spot};
			}
		}

		Near between(const glm::dvec2& from, const glm::dvec2& to, const SolidEdge& edge) {
			const double one = across(to - from, edge.from - from);
			const double other = across(to - from, edge.to - from);
			if (one * other < 0.0 && across(edge.to - edge.from, from - edge.from) * across(edge.to - edge.from, to - edge.from) < 0.0) {
				const glm::dvec2 meeting = edge.from + (edge.to - edge.from) * (one / (one - other));
				return {0.0, meeting, meeting};
			}
			Near near;
			takeNearest(near, edge.from, from, to, false);
			takeNearest(near, edge.to, from, to, false);
			takeNearest(near, from, edge.from, edge.to, true);
			takeNearest(near, to, edge.from, edge.to, true);
			return near;
		}

		// The edges of everything solid that has been asked for, as it was drawn.
		class Solids {
		  public:
			Solids(const CountryMap& map, const PatchEdits& edits) {
				for (const NavOutline& outline : edits.adds) {
					if (!outline.blocked || outline.coverOnly) {
						continue;
					}
					std::vector<glm::dvec2> corners;
					for (const Place& place : outline.ring) {
						corners.push_back(map.frame().toMeters(place));
					}
					for (std::size_t at = 0; at < corners.size(); ++at) {
						const auto id = static_cast<std::uint32_t>(edges.size());
						edges.push_back({corners[at], corners[(at + 1) % corners.size()], outline.provenanceId});
						eachCell(edges.back().from, edges.back().to, 0.0, [&](std::int64_t cell) { cells[cell].push_back(id); });
					}
				}
			}

			template <typename Visit>
			void eachNear(const glm::dvec2& from, const glm::dvec2& to, double reach, const Visit& visit) const {
				std::unordered_set<std::uint32_t> seen;
				eachCell(from, to, reach, [&](std::int64_t cell) {
					if (const auto found = cells.find(cell); found != cells.end()) {
						for (const std::uint32_t id : found->second) {
							if (seen.insert(id).second) {
								visit(edges[id]);
							}
						}
					}
				});
			}

		  private:
			// The cells within `reach` of a line, and some more.
			template <typename Visit>
			static void eachCell(const glm::dvec2& from, const glm::dvec2& to, double reach, const Visit& visit) {
				constexpr double kCell = 2.0;
				const double	 half = kCell * 0.7072 + reach;
				const glm::dvec2 low = glm::floor((glm::min(from, to) - reach) / kCell);
				const glm::dvec2 high = glm::floor((glm::max(from, to) + reach) / kCell);
				for (auto y = static_cast<std::int64_t>(low.y); y <= static_cast<std::int64_t>(high.y); ++y) {
					for (auto x = static_cast<std::int64_t>(low.x); x <= static_cast<std::int64_t>(high.x); ++x) {
						Near near;
						takeNearest(near, (glm::dvec2(x, y) + 0.5) * kCell, from, to, false);
						if (near.meters <= half) {
							visit(x * 4'000'000 + y);
						}
					}
				}
			}

			std::vector<SolidEdge>										 edges;
			std::unordered_map<std::int64_t, std::vector<std::uint32_t>> cells;
		};

		void writePoint(std::ofstream& file, const glm::dvec2& at) {
			char text[80];
			std::snprintf(text, sizeof text, "[%.6f,%.6f]", at.x, at.y);
			file << text;
		}

		template <typename Places>
		void writePlaces(std::ofstream& file, const CountryMap& map, const Places& places) {
			file << "[";
			for (std::size_t at = 0; at < places.size(); ++at) {
				file << (at > 0 ? "," : "");
				writePoint(file, map.frame().toMeters(places[at]));
			}
			file << "]";
		}

		// All of the mesh and of what was asked for that a way not much longer than the answer could come by.
		void writeRoute(
			const CountryMap& map, const InPlaceMesh& variant, const PatchEdits& edits, const RouteRequest& route, const RouteReply& answer,
			const std::filesystem::path& path
		) {
			constexpr double kMoreMeters = 3.0;
			const glm::dvec2 start = map.frame().toMeters(route.start);
			const glm::dvec2 goal = map.frame().toMeters(route.goals.front());
			const auto		 isNear = [&](const glm::dvec2& from, const glm::dvec2& to) {
				  Near near;
				  takeNearest(near, start, from, to, true);
				  Near other;
				  takeNearest(other, goal, from, to, true);
				  return near.meters + other.meters <= answer.lengthMeters + kMoreMeters;
			};
			std::ofstream file(path);
			file << "{\"start\":";
			writePoint(file, start);
			file << ",\"goal\":";
			writePoint(file, goal);
			file << ",\"length\":" << std::to_string(answer.lengthMeters) << ",\"waypoints\":";
			writePlaces(file, map, answer.waypoints);
			for (const auto& [way, text] : {std::pair{SearchWay::FromStart, "fromStart"}, std::pair{SearchWay::FromGoal, "fromGoal"}}) {
				const auto found = variant.searchAgain(answer.version, route, way);
				file << ",\"" << text << "\":{\"length\":" << std::to_string(found ? found->lengthMeters : -1.0) << ",\"waypoints\":";
				writePlaces(file, map, found ? found->waypoints : std::vector<Place>{});
				file << "}";
			}
			file << ",\n\"outlines\":[";
			bool isFirst = true;
			for (const NavOutline& outline : edits.adds) {
				bool isIn = false;
				for (std::size_t at = 0; at < outline.ring.size() && !isIn; ++at) {
					isIn = isNear(map.frame().toMeters(outline.ring[at]), map.frame().toMeters(outline.ring[(at + 1) % outline.ring.size()]));
				}
				if (!isIn) {
					continue;
				}
				file << (isFirst ? "\n" : ",\n") << "{\"blocked\":" << outline.blocked << ",\"coverOnly\":" << outline.coverOnly
					 << ",\"holeCapable\":" << outline.holeCapable << ",\"provenance\":" << outline.provenanceId << ",\"ring\":";
				writePlaces(file, map, outline.ring);
				file << "}";
				isFirst = false;
			}
			file << "],\n\"triangles\":[";
			isFirst = true;
			const KindMesh& mesh = variant.newestMesh();
			for (std::int32_t id = 0; id < static_cast<std::int32_t>(mesh.triangles().size()); ++id) {
				if (!mesh.triangleLive(id)) {
					continue;
				}
				const auto&				 triangle = mesh.triangles()[static_cast<std::size_t>(id)];
				std::array<glm::dvec2, 3> corners{};
				for (std::size_t at = 0; at < 3; ++at) {
					corners[at] = map.frame().toMeters(mesh.vertices()[triangle.v[at]]);
				}
				if (!isNear(corners[0], corners[1]) && !isNear(corners[1], corners[2]) && !isNear(corners[2], corners[0])) {
					continue;
				}
				file << (isFirst ? "\n" : ",\n") << "{\"id\":" << id << ",\"detailed\":" << mesh.isDetailed(id) << ",\"blocker\":" << triangle.faceBlocker
					 << ",\"v\":[" << triangle.v[0] << "," << triangle.v[1] << "," << triangle.v[2] << "],\"neighbor\":[" << triangle.neighbor[0] << ","
					 << triangle.neighbor[1] << "," << triangle.neighbor[2] << "],\"width\":[" << triangle.edgePairWidthMm[0] << ","
					 << triangle.edgePairWidthMm[1] << "," << triangle.edgePairWidthMm[2] << "],\"wallWidth\":[" << triangle.edgePairWallWidthMm[0]
					 << "," << triangle.edgePairWallWidthMm[1] << "," << triangle.edgePairWallWidthMm[2] << "],\"fixed\":["
					 << !mesh.edgeSources(id, 0).empty() << "," << !mesh.edgeSources(id, 1).empty() << "," << !mesh.edgeSources(id, 2).empty()
					 << "],\"at\":[";
				for (std::size_t at = 0; at < 3; ++at) {
					file << (at > 0 ? "," : "");
					writePoint(file, corners[at]);
				}
				file << "]}";
				isFirst = false;
			}
			file << "]}\n";
		}

		// A line for every solid edge the way comes nearer to than the walker's radius, but for what an end is that near to already:
		// route, who, its length, bends, leg, the distance, the most it could have been, where, what, and the nearest bend.
		std::size_t writeClearance(
			std::ofstream& file, const CountryMap& map, const Solids& solids, const RouteRequest& route, const RouteReply& answer
		) {
			constexpr double		kRadius = kMoverRadiusMillimeters / 1000.0;
			std::vector<glm::dvec2> ways;
			for (const Place& place : answer.waypoints) {
				ways.push_back(map.frame().toMeters(place));
			}
			std::size_t lines = 0;
			for (std::size_t leg = 1; leg < ways.size(); ++leg) {
				solids.eachNear(ways[leg - 1], ways[leg], kRadius, [&](const SolidEdge& edge) {
					const Near near = between(ways[leg - 1], ways[leg], edge);
					if (near.meters >= kRadius - 0.001) {
						return;
					}
					const double could = std::min({kRadius, between(ways.front(), ways.front(), edge).meters, between(ways.back(), ways.back(), edge).meters});
					double		 bend = std::numeric_limits<double>::infinity();
					for (std::size_t at = 1; at + 1 < ways.size(); ++at) {
						bend = std::min(bend, glm::length(ways[at] - near.onSolid));
					}
					char text[300];
					std::snprintf(
						text, sizeof text, "%u,%s,%.4f,%zu,%zu,%.5f,%.5f,%.4f,%.4f,%.4f,%.4f,%lld,%.5f\n", route.id,
						route.who == Traveller::Colonist ? "colonist" : "animal", answer.lengthMeters, ways.size() - 2, leg, near.meters, could, near.onWay.x,
						near.onWay.y, near.onSolid.x, near.onSolid.y, static_cast<long long>(edge.provenance), bend
					);
					file << text;
					++lines;
				});
			}
			return lines;
		}

	} // namespace

	void probeRoutes(
		const CountryMap& map, const Play& play, const std::string& variant, std::optional<std::uint32_t> focus, const std::filesystem::path& out,
		const std::string& name
	) {
		WaitClock	waits;
		InPlaceMesh mesh(
			{.map = map, .play = play, .waits = waits, .keeps = Kept::Newest},
			variant == "merged" ? SparseGround::Merged : variant == "sparse" ? SparseGround::Apart : SparseGround::None
		);
		Stage stage(play, true);
		mesh.prepare();
		std::ofstream file;
		if (!focus) {
			file.open(out / (name + "-clearance.csv"));
			file << "route,who,length,bends,leg,meters,could,way_x,way_y,solid_x,solid_y,provenance,nearest_bend\n";
		}
		std::array<std::size_t, 2> routed{};
		std::array<std::size_t, 2> near{};
		std::optional<Solids>	   solids;
		std::uint64_t			   solidsOf = 0;
		for (Tick tick = 0; tick < play.world.size(); ++tick) {
			Requests requests;
			stage.advance(tick, requests);
			mesh.beginStep(tick, requests);
			mesh.settle();
			const bool hasFocus = focus && std::ranges::find(requests.routes, *focus) != requests.routes.end();
			if (!focus || hasFocus) {
				for (const std::uint32_t route : requests.routes) {
					mesh.askRoute(play.routes[route]);
				}
			}
			mesh.endStep();
			mesh.settle();
			std::vector<RouteReply> answers;
			mesh.takeAnswers(answers);
			if (focus && !hasFocus) {
				continue;
			}
			for (const RouteReply& answer : answers) {
				if (answer.outcome != nav::RouteOutcome::Routed || (focus && answer.id != *focus)) {
					continue;
				}
				const RouteRequest& route = play.routes[answer.id];
				if (focus) {
					writeRoute(map, mesh, mesh.askedFor(), route, answer, out / (name + "-route.json"));
					std::printf("route %u of tick %u, %.4f m\n", answer.id, tick, answer.lengthMeters);
					return;
				}
				if (!solids || solidsOf != mesh.version()) {
					solids.emplace(map, mesh.askedFor());
					solidsOf = mesh.version();
				}
				const std::size_t who = route.who == Traveller::Colonist ? 0 : 1;
				++routed[who];
				near[who] += writeClearance(file, map, *solids, route, answer) > 0 ? 1 : 0;
			}
		}
		if (focus) {
			throw std::runtime_error("the route has no way");
		}
		std::printf(
			"%s: colonists %zu routed, %zu within the radius of something; animals %zu, %zu\n", name.c_str(), routed[0], near[0], routed[1], near[1]
		);
	}

} // namespace prototype
