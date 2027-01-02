#include "PatchableMesh.h"
#include "PlaceSamples.test.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <future>
#include <map>
#include <numbers>
#include <optional>
#include <random>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

using namespace geometry;
using namespace geometry::globe;
using namespace geometry::globe::testing;

namespace {

	using nav::RingId;
	using Meters = glm::dvec2;

	// An outline by a name that stays the same whatever id a mesh gives it. The name is its provenance too.
	using Drawn = std::map<std::int64_t, NavOutline>;

	// One side of a fixed edge: the names of the blocked outlines the ground there is inside and what blocks it, or
	// nothing where there is no ground.
	struct Ground {
		bool					  any = false;
		std::vector<std::int64_t> inside;
		std::int64_t			  blocker = 0;

		auto operator<=>(const Ground&) const = default;
	};

	struct FixedEdge {
		Place											   from;
		Place											   to;
		std::vector<std::pair<std::int64_t, std::int32_t>> sources;
		Ground											   left;
		Ground											   right;

		auto operator<=>(const FixedEdge&) const = default;
	};

	Planet planetOf(const Place& place) {
		return Planet(std::max({std::abs(place.x), std::abs(place.y), std::abs(place.z)}));
	}

	Ground groundOf(const PatchableMesh& mesh, std::int32_t triangle) {
		if (triangle < 0) {
			return {};
		}
		Ground ground{true, {}, mesh.triangles()[static_cast<std::size_t>(triangle)].faceBlocker};
		for (const RingId ring : mesh.cover(triangle)) {
			if (ring != nav::kGroundToken) {
				ground.inside.push_back(mesh.outline(ring).provenanceId);
			}
		}
		std::ranges::sort(ground.inside);
		return ground;
	}

	// Everything about a mesh that must not depend on how it was built. Every place in it ends one of these edges, which
	// validate checks.
	std::vector<FixedEdge> fixedEdges(const PatchableMesh& mesh) {
		std::vector<FixedEdge> edges;
		for (std::int32_t triangle = 0; triangle < static_cast<std::int32_t>(mesh.triangles().size()); ++triangle) {
			if (!mesh.triangleLive(triangle)) {
				continue;
			}
			const nav::NavTriangle& at = mesh.triangles()[static_cast<std::size_t>(triangle)];
			for (std::size_t edge = 0; edge < 3; ++edge) {
				const auto sources = mesh.edgeSources(triangle, static_cast<int>(edge));
				if (sources.empty()) {
					continue;
				}
				const Place& from = mesh.vertices()[at.v[edge]];
				const Place& to = mesh.vertices()[at.v[(edge + 1) % 3]];
				if (to < from && at.neighbor[edge] >= 0) {
					continue; // told from the other side
				}
				FixedEdge found{from, to, {}, groundOf(mesh, triangle), groundOf(mesh, at.neighbor[edge])};
				for (const nav::EdgeSource& source : sources) {
					found.sources.emplace_back(mesh.outline(source.ring).provenanceId, source.edge);
				}
				std::ranges::sort(found.sources);
				if (to < from) {
					std::swap(found.from, found.to);
					std::swap(found.left, found.right);
				}
				edges.push_back(std::move(found));
			}
		}
		std::ranges::sort(edges);
		return edges;
	}

	PatchableMesh wholeMesh(const Planet& planet, const Drawn& drawn) {
		PatchableMesh mesh(planet);
		PatchEdits	  edits;
		for (const auto& [name, outline] : drawn) {
			edits.adds.push_back(outline);
		}
		mesh.applyPatch(edits);
		return mesh;
	}

	// The corners of every triangle there is, by id.
	std::map<std::int32_t, std::array<Place, 3>> liveTriangles(const PatchableMesh& mesh) {
		std::map<std::int32_t, std::array<Place, 3>> live;
		for (std::int32_t triangle = 0; triangle < static_cast<std::int32_t>(mesh.triangles().size()); ++triangle) {
			if (mesh.triangleLive(triangle)) {
				const auto& v = mesh.triangles()[static_cast<std::size_t>(triangle)].v;
				live.emplace(triangle, std::array{mesh.vertices()[v[0]], mesh.vertices()[v[1]], mesh.vertices()[v[2]]});
			}
		}
		return live;
	}

	// What a route search reads of a mesh, by id, so that two are alike only if they also gave out the same ids.
	struct Held {
		std::vector<nav::NavTriangle>		triangles; // the live ones
		std::vector<std::int32_t>			ids;
		std::vector<nav::ComponentLabel>	labels;
		std::vector<std::array<Place, 3>>	corners;

		bool operator==(const Held&) const = default;
	};

	Held heldBy(const PatchableMesh& mesh) {
		Held held;
		for (const auto& [triangle, corners] : liveTriangles(mesh)) {
			held.triangles.push_back(mesh.triangles()[static_cast<std::size_t>(triangle)]);
			held.ids.push_back(triangle);
			held.labels.push_back(mesh.components().label(triangle));
			held.corners.push_back(corners);
		}
		return held;
	}

	// Every triangle that went or came is wholly in one of the report's boxes, and any other it names has an edge in one.
	void expectInChangedGround(
		const PatchableMesh&								mesh,
		const PatchReport&									report,
		const std::map<std::int32_t, std::array<Place, 3>>& before
	) {
		const auto after = liveTriangles(mesh);
		const auto expectIn = [&](const std::array<Place, 3>& corners, std::ptrdiff_t least) {
			ASSERT_TRUE(std::ranges::any_of(report.changedGround, [&](const SpaceBox& changed) {
				return std::ranges::count_if(corners, [&](const Place& corner) {
						   return changed.meets(boxAt(mesh.globe(), directionOf(corner)));
					   }) >= least;
			}));
		};
		for (const auto& [from, to] : {std::pair(&before, &after), std::pair(&after, &before)}) {
			for (const auto& [triangle, corners] : *from) {
				if (const auto same = to->find(triangle); same == to->end() || same->second != corners) {
					ASSERT_NO_FATAL_FAILURE(expectIn(corners, 3));
				}
			}
			for (const nav::ChangedTriangle& change : report.changes) {
				if (const auto named = from->find(change.id); named != from->end()) {
					ASSERT_NO_FATAL_FAILURE(expectIn(named->second, 2));
				}
			}
		}
	}

	// A mesh patched along with what has been drawn on it so far.
	struct Patched {
		PatchableMesh				   mesh;
		Drawn						   drawn;
		std::map<std::int64_t, RingId> ids;

		explicit Patched(const Planet& planet)
			: mesh(planet) {}

		// All in one patch.
		void apply(
			const std::vector<NavOutline>&					  adds,
			const std::vector<std::int64_t>&				  removes,
			const std::map<std::int64_t, std::vector<Place>>& moves
		) {
			PatchEdits edits{.adds = adds};
			for (const std::int64_t name : removes) {
				edits.removes.push_back(ids.at(name));
				ids.erase(name);
				drawn.erase(name);
			}
			for (const auto& [name, corners] : moves) {
				edits.moves.push_back({ids.at(name), corners});
				drawn[name].ring = corners;
			}
			const auto		  before = liveTriangles(mesh);
			const PatchReport report = mesh.applyPatch(edits);
			expectInChangedGround(mesh, report, before);
			for (std::size_t at = 0; at < adds.size(); ++at) {
				ids[adds[at].provenanceId] = report.added[at];
				drawn[adds[at].provenanceId] = adds[at];
			}
		}

		void add(const std::vector<NavOutline>& outlines) { apply(outlines, {}, {}); }
		void remove(const std::vector<std::int64_t>& names) { apply({}, names, {}); }
		void move(std::int64_t name, const std::vector<Place>& corners) { apply({}, {}, {{name, corners}}); }
	};

	NavOutline ground(const std::vector<Place>& corners, std::int64_t name) {
		return {.ring = corners, .blocked = false, .provenanceId = name};
	}

	NavOutline blocked(const std::vector<Place>& corners, std::int64_t name) {
		return {.ring = corners, .blocked = true, .provenanceId = name};
	}

	std::vector<Place> placesOf(const Frame& frame, const std::vector<Meters>& corners) {
		std::vector<Place> places;
		for (const Meters& corner : corners) {
			places.push_back(frame.toPlace(corner));
		}
		return places;
	}

	// The points of a border about every `step`, wavering by up to `waver` off the straight line, the same ones from
	// whichever side they are asked for. The last end is left out.
	void addBorder(std::vector<Meters>& corners, Meters from, Meters to, double step, double waver) {
		const bool backwards = std::tie(to.x, to.y) < std::tie(from.x, from.y);
		if (backwards) {
			std::swap(from, to);
		}
		const int	 pieces = std::max(1, static_cast<int>(std::lround(glm::length(to - from) / step)));
		const Meters along = (to - from) / static_cast<double>(pieces);
		const Meters aside = Meters{-along.y, along.x} / std::max(glm::length(along), 1e-9);
		const auto	 at = [&](int piece) {
			  const Meters spot = from + along * static_cast<double>(piece);
			  return piece == 0 || piece == pieces ? spot : spot + aside * waver * std::sin(spot.x * 1.7 + spot.y * 2.3);
		};
		for (int piece = 0; piece < pieces; ++piece) {
			corners.push_back(at(backwards ? pieces - piece : piece));
		}
	}

	std::vector<Meters> bordered(const std::vector<Meters>& corners, double step, double waver) {
		std::vector<Meters> all;
		for (std::size_t at = 0; at < corners.size(); ++at) {
			addBorder(all, corners[at], corners[(at + 1) % corners.size()], step, waver);
		}
		return all;
	}

	// Three chunks round a corner, one over two: with the same places along their borders, or each run over its neighbours
	// by a ragged metre or two.
	std::vector<std::vector<Meters>> chunksRoundCorner(double size, bool overlapping) {
		const double over = overlapping ? 1.3 : 0.0;
		const double waver = overlapping ? 0.9 : 0.3;
		const auto	 box = [&](double left, double top, double right, double bottom, double turn) {
			  // Each side has the corner of its neighbours as one of its places.
			  std::vector<Meters> corners{{left - over, top - over}};
			  if (top == 0.0 || bottom == 0.0) {
				  corners = {
					  {left - over, top - over}, {right + over, top - over}, {right + over, bottom + over}, {left - over, bottom + over}
				  };
			  }
			  if (bottom == 0.0) {
				  corners.insert(corners.begin() + 3, Meters{size * 0.1, over});
			  }
			  std::vector<Meters> outline = bordered(corners, 1.0, waver);
			  for (Meters& corner : outline) {
				  if (overlapping) {
					  corner += 0.4 * Meters{std::sin(corner.y * 3.1 + turn), std::cos(corner.x * 2.7 + turn)};
				  }
			  }
			  return outline;
		};
		return {
			box(-size, -size, size, 0.0, 0.0),
			box(-size, 0.0, size * 0.1, size, 1.0),
			box(size * 0.1, 0.0, size, size, 2.0),
		};
	}

	// Wedges that meet at a pole, sharing the pole and the places along their sides, or lapping over each other there.
	std::vector<std::vector<Meters>> chunksRoundPole(double size, bool overlapping) {
		constexpr int					 kChunks = 5;
		std::vector<std::vector<Meters>> chunks;
		const auto						 toward = [&](double part) {
			  const double angle = part * 2.0 * std::numbers::pi / kChunks;
			  return Meters{std::cos(angle), std::sin(angle)};
		};
		for (int chunk = 0; chunk < kChunks; ++chunk) {
			const double		lap = overlapping ? 0.06 + 0.01 * chunk : 0.0;
			std::vector<Meters> corners{overlapping ? -toward(chunk + 0.5) * 1.5 : Meters{0.0}};
			for (int piece = 0; piece <= 3; ++piece) {
				corners.push_back(toward(chunk - lap + (1.0 + 2.0 * lap) * piece / 3.0) * size);
			}
			chunks.push_back(bordered(corners, 1.0, overlapping ? 0.7 : 0.3));
		}
		return chunks;
	}

	// Whether a spot is inside an outline as it was drawn, by flat maths that share nothing with the mesh, or nothing if it
	// is too near the outline for them to say.
	std::optional<bool> drawnHolds(const std::vector<Meters>& corners, const Meters& spot) {
		constexpr double kTooNearMeters = 0.004;
		bool			 inside = false;
		for (std::size_t at = 0; at < corners.size(); ++at) {
			const Meters& from = corners[at];
			const Meters& to = corners[(at + 1) % corners.size()];
			const Meters  along = to - from;
			const double  part = std::clamp(glm::dot(spot - from, along) / std::max(glm::dot(along, along), 1e-12), 0.0, 1.0);
			if (glm::length(from + along * part - spot) < kTooNearMeters) {
				return std::nullopt;
			}
			if ((from.y > spot.y) != (to.y > spot.y) && spot.x < from.x + along.x * (spot.y - from.y) / along.y) {
				inside = !inside;
			}
		}
		return inside;
	}

	// Every spot of ground is in one triangle, inside the outlines it was drawn inside, and blocked where one of them is
	// solid or an odd number of them are water's. Other spots are in none.
	void expectAsDrawn(const PatchableMesh& mesh, const Drawn& drawn, const Frame& frame, double size, std::mt19937_64& random, int spots) {
		std::vector<std::pair<const NavOutline*, std::vector<Meters>>> outlines;
		for (const auto& [name, outline] : drawn) {
			std::vector<Meters> corners;
			for (const Place& corner : outline.ring) {
				corners.push_back(frame.toMeters(corner));
			}
			outlines.emplace_back(&outline, std::move(corners));
		}
		if (outlines.empty()) {
			ASSERT_EQ(mesh.liveTriangleCount(), 0);
			return;
		}
		int asked = 0;
		for (int count = 0; count < spots; ++count) {
			Meters spot{between(random, -size, size), between(random, -size, size)};
			if (count % 2 == 0) {
				const std::vector<Meters>& corners = outlines[random() % outlines.size()].second;
				spot = corners[random() % corners.size()] + Meters{between(random, -0.1, 0.1), between(random, -0.1, 0.1)};
			}
			const Place place = frame.toPlace(spot);
			spot = frame.toMeters(place);
			Ground expected;
			bool   known = true;
			bool   solid = false;
			int	   waters = 0;
			for (const auto& [outline, corners] : outlines) {
				const std::optional<bool> inside = drawnHolds(corners, spot);
				known = known && inside.has_value();
				if (inside.value_or(false)) {
					expected.any = expected.any || !outline->blocked;
					if (outline->blocked) {
						expected.inside.push_back(outline->provenanceId);
						solid = solid || (!outline->coverOnly && !outline->holeCapable);
						waters += !outline->coverOnly && outline->holeCapable ? 1 : 0;
					}
				}
			}
			if (!known) {
				continue;
			}
			++asked;
			std::ranges::sort(expected.inside);
			std::vector<std::int32_t> holding;
			for (const std::int32_t triangle : mesh.trianglesNear(boxAt(planetOf(place), directionOf(place)))) {
				const auto& v = mesh.triangles()[static_cast<std::size_t>(triangle)].v;
				if (sideOf(mesh.vertices()[v[0]], mesh.vertices()[v[1]], place) == Side::Left &&
					sideOf(mesh.vertices()[v[1]], mesh.vertices()[v[2]], place) == Side::Left &&
					sideOf(mesh.vertices()[v[2]], mesh.vertices()[v[0]], place) == Side::Left) {
					holding.push_back(triangle);
				}
			}
			const std::int32_t located = mesh.locate(place);
			ASSERT_EQ(located >= 0, expected.any);
			ASSERT_LE(holding.size(), 1U) << "two triangles overlap";
			if (!holding.empty()) {
				ASSERT_EQ(located, holding.front());
			}
			if (expected.any) {
				const Ground found = groundOf(mesh, located);
				ASSERT_EQ(found.inside, expected.inside);
				ASSERT_EQ(found.blocker != nav::kNoBlocker, solid || waters % 2 == 1);
			}
		}
		ASSERT_GT(asked, spots / 3);
	}

	// Leaving every other blocked outline out gives the tags of a mesh that never had them.
	void expectTagsWithout(const PatchableMesh& mesh, Drawn drawn, const Frame& frame, double size, std::mt19937_64& random) {
		std::erase_if(drawn, [](const auto& entry) { return entry.second.blocked && entry.first % 2 == 0; });
		const PatchableMesh without = wholeMesh(mesh.globe(), drawn);
		const auto			isLeftOut = [&](RingId ring) {
			 return !drawn.contains(mesh.outline(ring).provenanceId);
		};
		for (int count = 0; count < 40; ++count) {
			const Meters	   spot{between(random, -size, size), between(random, -size, size)};
			const std::int32_t triangle = mesh.locate(frame.toPlace(spot));
			// Cutting moves a line by a millimetre or two.
			const bool nearALine = std::ranges::any_of(
				std::array{Meters{0.004, 0.0}, Meters{-0.004, 0.0}, Meters{0.0, 0.004}, Meters{0.0, -0.004}},
				[&](const Meters& aside) {
					const std::int32_t beside = mesh.locate(frame.toPlace(spot + aside));
					return (beside < 0) != (triangle < 0) || (beside >= 0 && mesh.cover(beside) != mesh.cover(triangle));
				}
			);
			if (triangle < 0 || nearALine) {
				continue;
			}
			const std::int32_t there = without.locate(frame.toPlace(spot));
			ASSERT_GE(there, 0);
			ASSERT_EQ(mesh.tagsWithout(triangle, isLeftOut).blocker, without.triangles()[static_cast<std::size_t>(there)].faceBlocker);
		}
	}

	// Trees, long thin walls, and ponds with an island, anywhere on the chunks and over their borders and edge.
	NavOutline obstacle(const Frame& frame, std::mt19937_64& random, double size, std::int64_t name) {
		const Meters		middle{between(random, -size, size), between(random, -size, size)};
		const double		turn = between(random, 0.0, 6.3);
		const std::uint64_t kind = random() % 4;
		std::vector<Meters> corners;
		if (kind == 0) {
			const Meters along = Meters{std::cos(turn), std::sin(turn)} * between(random, 1.0, size * 0.6);
			const Meters aside = Meters{-std::sin(turn), std::cos(turn)} * between(random, 0.002, 0.2);
			corners = {middle - along - aside, middle + along - aside, middle + along + aside, middle - along + aside};
		} else {
			const int	 count = 3 + static_cast<int>(random() % 7);
			const double radius = kind == 1 ? between(random, 1.0, size * 0.4) : between(random, 0.05, 1.5);
			for (int corner = 0; corner < count; ++corner) {
				const double angle = turn + corner * 2.0 * std::numbers::pi / count;
				corners.push_back(middle + Meters{std::cos(angle), std::sin(angle)} * radius * between(random, 0.5, 1.0));
			}
		}
		NavOutline outline = blocked(placesOf(frame, corners), kind == 1 ? -name : name);
		outline.holeCapable = kind == 1;
		outline.coverOnly = kind == 2 && random() % 3 == 0;
		return outline;
	}

	// Draws the chunks and obstacles on a mesh in a shuffled order, takes some off again, moves some, and compares it to one
	// built whole along the way and at the end.
	void expectSameHoweverBuilt(
		const Planet&							planet,
		const Place&							middle,
		const std::vector<std::vector<Meters>>& chunks,
		double									size,
		std::mt19937_64&						random
	) {
		const Frame				frame(planet, middle);
		std::vector<NavOutline> all;
		for (const std::vector<Meters>& chunk : chunks) {
			all.push_back(ground(placesOf(frame, chunk), 1000 + static_cast<std::int64_t>(all.size())));
		}
		for (std::int64_t name = 1; name <= 18; ++name) {
			all.push_back(obstacle(frame, random, size, name));
		}
		// One drawn twice, and one along a chunk's border, on its places.
		all.push_back(all.back());
		all.back().provenanceId = 19;
		const std::vector<Place>& border = all.front().ring;
		all.push_back(
			blocked({border.begin(), border.begin() + static_cast<std::ptrdiff_t>(std::max<std::size_t>(3, border.size() / 12))}, 20)
		);
		Patched	   patched(planet);
		const auto check = [&] {
			const auto before = liveTriangles(patched.mesh);
			ASSERT_NO_FATAL_FAILURE(expectInChangedGround(patched.mesh, patched.mesh.refreshWidths(), before));
			ASSERT_EQ(patched.mesh.validate(), "");
			const PatchableMesh whole = wholeMesh(planet, patched.drawn);
			ASSERT_EQ(whole.validate(), "");
			ASSERT_TRUE(fixedEdges(patched.mesh) == fixedEdges(whole));
			ASSERT_NO_FATAL_FAILURE(expectAsDrawn(patched.mesh, patched.drawn, frame, size * 1.3, random, 40));
			ASSERT_NO_FATAL_FAILURE(expectTagsWithout(patched.mesh, patched.drawn, frame, size, random));
		};

		std::vector<NavOutline> waiting = all;
		for (int step = 0; step < 32 || !waiting.empty(); ++step) {
			std::vector<NavOutline>					   adds;
			std::vector<std::int64_t>				   removes;
			std::map<std::int64_t, std::vector<Place>> moves;
			std::vector<NavOutline>					   off;
			for (std::uint64_t edit = 1 + random() % 3; edit > 0; --edit) {
				const std::uint64_t kind = random() % 5;
				if (!waiting.empty() && (kind < 3 || patched.drawn.empty())) {
					const auto next = waiting.begin() + static_cast<std::ptrdiff_t>(random() % waiting.size());
					adds.push_back(std::move(*next));
					waiting.erase(next);
				} else if (!patched.drawn.empty()) {
					const auto picked = std::next(patched.drawn.begin(), static_cast<std::ptrdiff_t>(random() % patched.drawn.size()));
					const auto [name, outline] = *picked;
					if (std::ranges::find(removes, name) != removes.end() || moves.contains(name)) {
						continue;
					}
					if (kind == 3 && outline.blocked) {
						moves[name] = obstacle(frame, random, size, 1).ring;
					} else {
						removes.push_back(name);
						off.push_back(outline);
					}
				}
			}
			patched.apply(adds, removes, moves);
			waiting.insert(waiting.end(), off.begin(), off.end());
			if (step % 4 == 0 || waiting.empty()) {
				ASSERT_NO_FATAL_FAILURE(check()) << "step " << step;
			}
		}
		EXPECT_EQ(patched.drawn.size(), all.size());
	}

	std::vector<Place> placesAt(const Planet& planet, const std::vector<Spot>& spots) {
		std::vector<Place> places;
		for (const Spot& spot : spots) {
			places.push_back(placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude));
		}
		return places;
	}

	const std::vector<Planet> kPlanets{
		Planet(kEarthRadiusMillimeters / 10),
		Planet(kEarthRadiusMillimeters),
		Planet(kLargestPlanetRadiusMillimeters)
	};

} // namespace

TEST(GlobePatchableMesh, ThreeChunksRoundACorner) {
	std::mt19937_64 random(11);
	for (const Planet& planet : kPlanets) {
		// The last two are a corner and an edge of the cube that places lie on.
		for (const Spot& spot :
			 {Spot{0.0, 10.0}, Spot{60.0, 40.0}, Spot{80.0, -100.0}, Spot{35.264389682754654, 45.0}, Spot{20.0, 135.0}}) {
			for (const bool overlapping : {false, true}) {
				ASSERT_NO_FATAL_FAILURE(expectSameHoweverBuilt(
					planet,
					placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude),
					chunksRoundCorner(12.0, overlapping),
					12.0,
					random
				)) << planet.radiusMillimeters()
				   << " mm, latitude " << spot.latitude << (overlapping ? ", overlapping" : ", touching");
			}
		}
	}
}

TEST(GlobePatchableMesh, ChunksRoundAPole) {
	std::mt19937_64 random(12);
	for (const Planet& planet : kPlanets) {
		for (const double latitude : {90.0, -90.0}) {
			for (const bool overlapping : {false, true}) {
				ASSERT_NO_FATAL_FAILURE(expectSameHoweverBuilt(
					planet, placeAtLatitudeLongitude(planet, latitude, 0.0), chunksRoundPole(12.0, overlapping), 12.0, random
				)) << planet.radiusMillimeters()
				   << " mm, latitude " << latitude << (overlapping ? ", overlapping" : ", touching");
			}
		}
	}
}

// Ground made of outlines with long spokes, all over each other as looks from nearly the same spot are, and walls through
// it. Every edge crosses many others, some of them within a millimetre or two of where others cross.
TEST(GlobePatchableMesh, OutlinesAllOverEachOther) {
	std::mt19937_64 random(21);
	const Planet	planet(kEarthRadiusMillimeters);
	for (const Spot& spot : {Spot{0.0, 10.0}, Spot{60.0, 40.0}, Spot{90.0, 0.0}, Spot{35.264389682754654, 45.0}, Spot{45.0, 0.0}}) {
		const Frame						 frame(planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude));
		std::vector<std::vector<Meters>> looks;
		for (int look = 0; look < 8; ++look) {
			const Meters eye{between(random, -2.0, 2.0), between(random, -2.0, 2.0)};
			for (int corner = 0; corner < 24; ++corner) {
				const double angle = corner * 2.0 * std::numbers::pi / 24;
				if (corner == 0) {
					looks.emplace_back();
				}
				looks.back().push_back(
					eye + Meters{std::cos(angle), std::sin(angle)} * (corner % 2 == 0 ? between(random, 6.0, 12.0) : 1.5)
				);
			}
		}
		ASSERT_NO_FATAL_FAILURE(expectSameHoweverBuilt(planet, frame.origin(), looks, 12.0, random)) << "latitude " << spot.latitude;
	}
}

// Triangles tens of kilometres long, with the ring of someone walking over them.
TEST(GlobePatchableMesh, WalkerOnBareIce) {
	std::mt19937_64 random(13);
	for (const Planet& planet : kPlanets) {
		for (const double latitude : {0.0, 60.0, 80.0, 90.0}) {
			const Frame				  frame(planet, placeAtLatitudeLongitude(planet, latitude, 30.0));
			const std::vector<Meters> ice{
				{-21'000.0, -17'000.0}, {3'000.0, -25'000.0}, {24'000.0, -9'000.0}, {19'000.0, 22'000.0}, {-15'000.0, 20'000.0}
			};
			const std::vector<Meters> more{{24'000.0, -9'000.0}, {19'000.0, 22'000.0}, {47'000.0, 15'000.0}};
			const auto				  ringAt = [&frame](const Meters& middle) {
				   std::vector<Meters> corners;
				   for (int corner = 0; corner < 8; ++corner) {
					   const double angle = corner * std::numbers::pi / 4.0;
					   corners.push_back(middle + Meters{std::cos(angle), std::sin(angle)} * 0.3);
				   }
				   return placesOf(frame, corners);
			};
			Patched patched(planet);
			patched.add({ground(placesOf(frame, ice), 1)});
			ASSERT_EQ(patched.mesh.liveTriangleCount(), 3);
			patched.add({blocked(ringAt({5.0, 5.0}), 2)});
			// About, over the edge of the ice, and on to the next.
			for (const Meters& middle :
				 {Meters{6.0, 5.4}, Meters{12'000.0, -9'000.0}, Meters{21'500.1, 6'500.0}, Meters{30'000.0, 6'500.0}, Meters{0.0, 0.0}}) {
				patched.move(2, ringAt(middle));
				if (patched.drawn.size() == 2) {
					patched.add({ground(placesOf(frame, more), 3)});
				}
				ASSERT_EQ(patched.mesh.validate(), "");
				ASSERT_TRUE(fixedEdges(patched.mesh) == fixedEdges(wholeMesh(planet, patched.drawn)));
				ASSERT_NO_FATAL_FAILURE(expectAsDrawn(patched.mesh, patched.drawn, frame, 45'000.0, random, 100));
			}
			patched.remove({2});
			patched.remove({3});
			ASSERT_EQ(patched.mesh.liveTriangleCount(), 3);
		}
	}
}

// Walls hundreds of metres long and millimetres apart, some that lean until they touch, across the border of two chunks.
TEST(GlobePatchableMesh, LongThinGaps) {
	std::mt19937_64 random(14);
	for (const Planet& planet : kPlanets) {
		for (const Spot& spot : {Spot{0.0, 10.0}, Spot{60.0, 40.0}, Spot{80.0, -100.0}, Spot{90.0, 0.0}, Spot{35.264389682754654, 45.0}}) {
			const Frame				frame(planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude));
			std::vector<NavOutline> all{
				ground(placesOf(frame, {{-600.0, -400.0}, {600.0, -400.0}, {600.0, 0.0}, {-600.0, 0.0}}), 1000),
				ground(placesOf(frame, {{-600.0, 0.0}, {600.0, 0.0}, {600.0, 400.0}, {-600.0, 400.0}}), 1001),
			};
			const double turn = between(random, 0.0, 6.3);
			const Meters along{std::cos(turn), std::sin(turn)};
			const Meters aside{-along.y, along.x};
			double		 near = 0.0;
			for (std::int64_t name = 1; name <= 14; ++name) {
				const double far = near + between(random, 0.003, 0.05);
				const double lean = name % 3 == 0 ? between(random, -0.05, 0.05) : 0.0;
				const double reach = between(random, 100.0, 380.0);
				all.push_back(blocked(
					placesOf(
						frame,
						{-along * reach + aside * near,
						 along * reach + aside * (near + lean),
						 along * reach + aside * (far + lean),
						 -along * reach + aside * far}
					),
					name
				));
				near = far + between(random, 0.0, 0.02);
			}
			std::ranges::shuffle(all, random);
			Patched patched(planet);
			for (const NavOutline& outline : all) {
				patched.add({outline});
				ASSERT_EQ(patched.mesh.validate(), "");
			}
			for (int round = 0; round < 12; ++round) {
				const NavOutline& outline = all[random() % all.size()];
				patched.remove({outline.provenanceId});
				ASSERT_EQ(patched.mesh.validate(), "");
				patched.add({outline});
				ASSERT_EQ(patched.mesh.validate(), "");
			}
			ASSERT_TRUE(fixedEdges(patched.mesh) == fixedEdges(wholeMesh(planet, patched.drawn)));
			ASSERT_NO_FATAL_FAILURE(expectAsDrawn(patched.mesh, patched.drawn, frame, 500.0, random, 400));
		}
	}
}

// One outline in place of another with the same corners, which has to be told from no change at all.
TEST(GlobePatchableMesh, OneOutlineForAnother) {
	const Planet			 planet(kEarthRadiusMillimeters);
	const Frame				 frame(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0));
	const std::vector<Place> corners = placesOf(frame, {{-1.0, -1.0}, {1.0, -1.0}, {0.0, 1.0}});
	Patched					 patched(planet);
	patched.add({ground(placesOf(frame, {{-9.0, -9.0}, {9.0, -9.0}, {9.0, 9.0}, {-9.0, 9.0}}), 1), blocked(corners, 2)});
	patched.apply({blocked(corners, 3)}, {2}, {});
	EXPECT_EQ(patched.mesh.validate(), "");
	EXPECT_TRUE(fixedEdges(patched.mesh) == fixedEdges(wholeMesh(planet, patched.drawn)));
}

// Two obstacles of one area over each other tag the ground with the lower name, whichever was drawn first or last.
TEST(GlobePatchableMesh, ObstaclesOfOneAreaTieByName) {
	const Planet			 planet(kEarthRadiusMillimeters);
	const Frame				 frame(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0));
	const std::vector<Place> corners = placesOf(frame, {{-1.0, -1.0}, {1.0, -1.0}, {1.0, 1.0}, {-1.0, 1.0}});
	const Place				 middle = frame.toPlace(Meters{0.0, 0.0});
	for (const auto& [first, second] : {std::pair<std::int64_t, std::int64_t>{11, 12}, {12, 11}}) {
		Patched	   patched(planet);
		const auto tag = [&] {
			return groundOf(patched.mesh, patched.mesh.locate(middle)).blocker;
		};
		patched.add({ground(placesOf(frame, {{-9.0, -9.0}, {9.0, -9.0}, {9.0, 9.0}, {-9.0, 9.0}}), 1), blocked(corners, first)});
		patched.add({blocked(corners, second)});
		EXPECT_EQ(tag(), 11);
		patched.remove({first});
		patched.add({blocked(corners, first)});
		EXPECT_EQ(tag(), 11);
	}
}

// A lake's shore, its island's, and that of a pond on the island are outlines of their own: how many a spot is inside says
// whether it is water. A stone is a stone on the island and in the water.
TEST(GlobePatchableMesh, WaterByTheShoresRoundASpot) {
	const Planet planet(kEarthRadiusMillimeters);
	const Frame	 frame(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0));
	const auto	 square = [&frame](double middle, double half) {
		  return placesOf(frame, {{middle - half, -half}, {middle + half, -half}, {middle + half, half}, {middle - half, half}});
	};
	const auto shore = [&square](double half) {
		NavOutline outline = blocked(square(0.0, half), -1);
		outline.holeCapable = true;
		return outline;
	};
	PatchableMesh mesh(planet);
	mesh.applyPatch(
		{.adds =
			 {ground(square(0.0, 6.0), 1), shore(5.0), shore(3.0), shore(1.0), blocked(square(2.0, 0.5), -2), blocked(square(4.0, 0.5), -2)}}
	);
	ASSERT_EQ(mesh.validate(), "");
	const auto blockerAt = [&](double east, double south) {
		return groundOf(mesh, mesh.locate(frame.toPlace(Meters{east, south}))).blocker;
	};
	EXPECT_EQ(blockerAt(-5.5, 0.1), nav::kNoBlocker) << "round the lake";
	EXPECT_EQ(blockerAt(-4.0, 0.1), -1) << "the lake";
	EXPECT_EQ(blockerAt(-2.0, 0.1), nav::kNoBlocker) << "the island";
	EXPECT_EQ(blockerAt(0.2, 0.1), -1) << "the pond";
	EXPECT_EQ(blockerAt(2.1, 0.1), -2) << "the stone on the island";
	EXPECT_EQ(blockerAt(4.1, 0.1), -2) << "the stone in the lake";
}

// Obstacles that meet each other and the ground's edge at single corners, and a hundred in rows, on a side of the cube where
// all of their corners are in line.
TEST(GlobePatchableMesh, ObstaclesThatMeetAtCorners) {
	std::mt19937_64 random(15);
	const Planet	planet(kEarthRadiusMillimeters);
	const auto		square = [](double west, double north, double size) {
		 return std::vector<Meters>{{west, north}, {west + size, north}, {west + size, north + size}, {west, north + size}};
	};
	const std::vector<Meters>		 field = square(-6.0, -6.0, 12.0);
	std::vector<std::vector<Meters>> touching{
		square(-3.0, -3.0, 1.0),
		square(-2.0, -2.0, 1.0),
		square(-1.0, -1.0, 1.0),
		square(-1.0, -3.0, 1.0),
		{{0.0, -6.0}, {2.0, -4.0}, {0.0, -2.0}, {-2.0, -4.0}},
		{{6.0, 6.0}, {4.0, 5.5}, {3.0, 3.0}, {5.5, 4.0}},
	};
	std::vector<std::vector<Meters>> rows;
	for (int row = 0; row < 10; ++row) {
		for (int column = 0; column < 10; ++column) {
			rows.push_back(square(column - 5.0, row - 5.0, 0.3));
		}
	}
	for (const Spot& spot : {Spot{0.0, 0.0}, Spot{60.0, 40.0}, Spot{90.0, 0.0}}) {
		const Frame frame(planet, placeAtLatitudeLongitude(planet, spot.latitude, spot.longitude));
		for (const std::vector<std::vector<Meters>>& layout : {touching, rows}) {
			std::vector<NavOutline> all{ground(placesOf(frame, field), 1000)};
			for (const std::vector<Meters>& corners : layout) {
				all.push_back(blocked(placesOf(frame, corners), -static_cast<std::int64_t>(all.size())));
			}
			std::ranges::shuffle(all, random);
			Patched patched(planet);
			for (const NavOutline& outline : all) {
				patched.add({outline});
			}
			ASSERT_EQ(patched.mesh.validate(), "") << "latitude " << spot.latitude;
			ASSERT_TRUE(fixedEdges(patched.mesh) == fixedEdges(wholeMesh(planet, patched.drawn))) << "latitude " << spot.latitude;
			ASSERT_NO_FATAL_FAILURE(expectAsDrawn(patched.mesh, patched.drawn, frame, 7.0, random, 400)) << "latitude " << spot.latitude;
		}
	}
}

// The middle square of nine goes, and the triangle between the obstacles that touch its sides goes with it, though every
// corner it has stays and no new edge comes near it.
TEST(GlobePatchableMesh, GroundGoesFromBetweenPlacesThatStay) {
	const Planet			planet(kEarthRadiusMillimeters);
	const Frame				frame(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0));
	std::vector<NavOutline> all{
		ground(placesOf(frame, {{-5.0, -5.0}, {0.0, -5.0}, {5.0, -5.0}, {5.0, 0.0}, {5.0, 5.0}, {-5.0, 5.0}, {-5.0, 0.0}}), 1),
		ground(placesOf(frame, {{-20.0, -20.0}, {20.0, -20.0}, {20.0, -5.0}, {5.0, -5.0}, {0.0, -5.0}, {-5.0, -5.0}, {-20.0, -5.0}}), 2),
		ground(placesOf(frame, {{-20.0, 5.0}, {-5.0, 5.0}, {5.0, 5.0}, {20.0, 5.0}, {20.0, 20.0}, {-20.0, 20.0}}), 3),
		ground(placesOf(frame, {{-20.0, -5.0}, {-5.0, -5.0}, {-5.0, 0.0}, {-5.0, 5.0}, {-20.0, 5.0}}), 4),
		ground(placesOf(frame, {{5.0, -5.0}, {20.0, -5.0}, {20.0, 5.0}, {5.0, 5.0}, {5.0, 0.0}}), 5),
		blocked(placesOf(frame, {{0.0, -5.0}, {-0.1, -6.0}, {0.1, -6.0}}), 6),
		blocked(placesOf(frame, {{-5.0, 0.0}, {-6.0, -0.1}, {-6.0, 0.1}}), 7),
		blocked(placesOf(frame, {{5.0, 0.0}, {6.0, -0.1}, {6.0, 0.1}}), 8),
	};
	Patched patched(planet);
	patched.add(all);
	const Place inside = frame.toPlace(Meters{0.0, -2.0});
	ASSERT_GE(patched.mesh.locate(inside), 0);
	const auto corners = patched.mesh.triangles()[static_cast<std::size_t>(patched.mesh.locate(inside))].v;
	for (const std::uint32_t corner : corners) {
		ASSERT_TRUE(std::ranges::find(all.front().ring, patched.mesh.vertices()[corner]) != all.front().ring.end());
	}
	patched.remove({1});
	EXPECT_EQ(patched.mesh.validate(), "");
	EXPECT_LT(patched.mesh.locate(inside), 0);
	EXPECT_TRUE(fixedEdges(patched.mesh) == fixedEdges(wholeMesh(planet, patched.drawn)));
}

// A triangle's middle falls exactly on the border two outlines share, where ground runs on. The two are asked about along
// lines to different axes, each on the other's side of the border, so each alone would say the middle is the other's.
TEST(GlobePatchableMesh, MiddleOnASharedBorder) {
	const std::int64_t radius = kEarthRadiusMillimeters;
	const Planet	   planet(radius);
	const auto		   at = [radius](std::int64_t x, std::int64_t z) {
		return Place{radius * 5 / 11 + x, radius, -radius / 11 * 10 + z};
	};
	PatchableMesh mesh(planet);
	mesh.applyPatch(
		{.adds = {ground({at(-3'000, 0), at(0, 10'000), at(0, -10'000)}, 1), ground({at(3'000, 0), at(0, -10'000), at(0, 10'000)}, 2)}}
	);
	EXPECT_EQ(mesh.liveTriangleCount(), 2);
	EXPECT_EQ(mesh.validate(), "");
}

// One patch may touch places all over the planet, and move an outline from one to another.
TEST(GlobePatchableMesh, EditsFarApart) {
	const Planet			 planet(kEarthRadiusMillimeters / 10);
	const std::vector<Frame> frames{
		Frame(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0)),
		Frame(planet, placeAtLatitudeLongitude(planet, -60.0, -140.0)),
		Frame(planet, placeAtLatitudeLongitude(planet, 90.0, 0.0)),
	};
	const std::vector<Meters> field{{-9.0, -9.0}, {9.0, -9.0}, {9.0, 9.0}, {-9.0, 9.0}};
	const std::vector<Meters> hut{{-1.0, -1.0}, {1.0, -1.0}, {1.0, 2.0}};
	Patched					  patched(planet);
	patched.add({ground(placesOf(frames[0], field), 1), ground(placesOf(frames[1], field), 2), blocked(placesOf(frames[0], hut), 3)});
	EXPECT_EQ(patched.mesh.liveTriangleCount(), 2 + 8);
	patched.apply({ground(placesOf(frames[2], field), 4)}, {2}, {{3, placesOf(frames[2], hut)}, {1, placesOf(frames[1], field)}});
	EXPECT_EQ(patched.mesh.validate(), "");
	EXPECT_EQ(patched.mesh.liveTriangleCount(), 2 + 8);
	EXPECT_LT(patched.mesh.locate(frames[0].origin()), 0);
	EXPECT_TRUE(fixedEdges(patched.mesh) == fixedEdges(wholeMesh(planet, patched.drawn)));
}

TEST(GlobePatchableMesh, OutlinesItCantHold) {
	const Planet planet(kEarthRadiusMillimeters);
	const auto	 at = [&planet](double latitude, double longitude) {
		  return placeAtLatitudeLongitude(planet, latitude, longitude);
	};
	PatchableMesh	  mesh(planet);
	const PatchReport report = mesh.applyPatch(
		{.adds = {ground({at(0, 0), at(0, 1)}, 1), ground({at(0, 0), at(0, 46), at(1, 1)}, 2), ground({at(0, 0), at(0, 1), at(1, 1)}, 3)}}
	);
	EXPECT_EQ(report.refused, 2);
	EXPECT_EQ(report.added, (std::vector<RingId>{nav::kNoRing, nav::kNoRing, 0}));
	EXPECT_EQ(mesh.applyPatch({.moves = {{0, {at(0, 0), at(0, 46), at(1, 1)}}}}).refused, 1);
	EXPECT_THROW(mesh.applyPatch({.removes = {0}, .moves = {{0, {at(0, 0), Place{1, 2, 3}, at(1, 1)}}}}), std::invalid_argument);
	EXPECT_EQ(mesh.liveTriangleCount(), 1);
	EXPECT_EQ(mesh.validate(), "");
}

// Strips that touch, half way round the planet in all. No one hole can take them.
TEST(GlobePatchableMesh, EditsTooWideForOneHole) {
	for (const Planet& planet : kPlanets) {
		PatchEdits edits;
		for (int strip = 0; strip < 60; ++strip) {
			const double west = strip * 3.0;
			edits.adds.push_back(ground(placesAt(planet, {{10.0, west}, {10.0, west + 5.0}, {12.0, west + 5.0}, {12.0, west}}), strip + 1));
		}
		PatchableMesh	  mesh(planet);
		const PatchReport added = mesh.applyPatch(edits);
		EXPECT_EQ(added.refused, 0);
		EXPECT_EQ(mesh.validate(), "");
		for (int strip = 0; strip < 60; ++strip) {
			EXPECT_GE(mesh.locate(placeAtLatitudeLongitude(planet, 11.0, strip * 3.0 + 1.0)), 0) << strip;
		}
		EXPECT_EQ(mesh.applyPatch({.removes = added.added}).refused, 0);
		EXPECT_EQ(mesh.liveTriangleCount(), 0);
		EXPECT_EQ(mesh.validate(), "");
	}
}

// An outline can be narrow enough by itself and the ground it lands on too wide, before a patch or half way through one.
// Either way nothing has changed.
TEST(GlobePatchableMesh, RefusedEditsLeaveTheMeshAsItWas) {
	for (const Planet& planet : kPlanets) {
		const auto hut = [&planet](double south, double west, double size) {
			return placesAt(planet, {{south, west}, {south, west + size}, {south + size, west + size}, {south + size, west}});
		};
		// Its north side is 42 degrees long. The first hut stands across the middle of that and cuts it in two.
		PatchableMesh			  mesh(planet);
		const std::vector<RingId> rings =
			mesh.applyPatch({.adds =
								 {ground(placesAt(planet, {{-1.0, 0.0}, {-1.0, 21.0}, {1.0, 21.0}, {1.0, -21.0}, {-1.0, -21.0}}), 1),
								  blocked(hut(0.6, 0.3, 0.9), 2)}}
			).added;
		ASSERT_TRUE(rings[0] >= 0 && rings[1] >= 0);
		ASSERT_EQ(mesh.validate(), "");
		const auto expectRefused = [&mesh](const PatchEdits& edits, const std::vector<RingId>& added, const std::vector<RingId>& kept) {
			const auto		  edges = fixedEdges(mesh);
			const auto		  triangles = liveTriangles(mesh);
			const PatchReport report = mesh.applyPatch(edits);
			EXPECT_EQ(report.refused, 1);
			EXPECT_EQ(report.added, added);
			EXPECT_EQ(report.kept, kept);
			EXPECT_TRUE(report.changes.empty());
			EXPECT_TRUE(fixedEdges(mesh) == edges);
			EXPECT_TRUE(liveTriangles(mesh) == triangles);
			EXPECT_EQ(mesh.validate(), "");
		};
		// 23 degrees either side of its first corner.
		const std::vector<Place> wide = placesAt(planet, {{0.0, 0.0}, {5.0, 23.0}, {10.0, 0.0}, {5.0, -23.0}});
		expectRefused({.adds = {ground(wide, 3)}}, {nav::kNoRing}, {});
		expectRefused({.moves = {{rings[0], wide}}}, {}, {rings[0]});
		// Once the hut has gone from the north side, one triangle runs the whole length of it.
		expectRefused({.moves = {{rings[1], hut(0.3, -15.0, 0.2)}}}, {}, {rings[1]});
		EXPECT_EQ(mesh.applyPatch({.removes = {rings[1]}}).refused, 0);
		expectRefused({.adds = {blocked(hut(0.3, -15.0, 0.2), 4)}}, {nav::kNoRing}, {});
		EXPECT_EQ(mesh.applyPatch({.removes = {nav::kNoRing}}).refused, 0);
	}
}

TEST(GlobePatchableMesh, OutlinesNamedTwiceOrGone) {
	const Planet planet(kEarthRadiusMillimeters);
	const Frame	 frame(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0));
	const auto	 square = [&frame](double at, double size) {
		  return placesOf(frame, {{at, at}, {at + size, at}, {at + size, at + size}, {at, at + size}});
	};
	const std::vector<Place> field = square(0.0, 20.0);
	const std::vector<Place> near = square(3.0, 2.0);
	const std::vector<Place> far = square(9.0, 2.0);
	const std::vector<Place> further = square(14.0, 2.0);
	struct Case {
		PatchEdits		   edits;
		std::vector<Place> left; // where the hut is afterwards, if it is
	};
	// The field is outline 0 and the hut 1.
	const std::vector<Case> cases{
		{{.removes = {1, 1}}, {}},
		{{.removes = {1}, .moves = {{1, far}}}, {}},
		{{.moves = {{1, far}, {1, further}}}, far},
		{{.moves = {{1, near}, {1, far}}}, near},
		{{.removes = {nav::kNoRing, nav::kGroundToken, 2, 1000}, .moves = {{nav::kNoRing, far}, {2, far}}}, near},
	};
	for (std::size_t at = 0; at < cases.size(); ++at) {
		Patched patched(planet);
		patched.add({ground(field, 1), blocked(near, 2)});
		const PatchReport report = patched.mesh.applyPatch(cases[at].edits);
		EXPECT_EQ(report.refused, 0) << at;
		if (cases[at].left.empty()) {
			patched.drawn.erase(2);
		} else {
			patched.drawn[2].ring = cases[at].left;
		}
		// No id is given out twice after it.
		patched.add({blocked(square(6.0, 1.0), 3), blocked(square(18.0, 1.0), 4)});
		EXPECT_NE(patched.ids[3], patched.ids[4]) << at;
		EXPECT_EQ(patched.mesh.validate(), "") << at;
		EXPECT_TRUE(fixedEdges(patched.mesh) == fixedEdges(wholeMesh(planet, patched.drawn))) << at;
	}
	// One that was removed before.
	Patched patched(planet);
	patched.add({ground(field, 1), blocked(near, 2)});
	const RingId hut = patched.ids[2];
	patched.remove({2});
	EXPECT_TRUE(patched.mesh.applyPatch({.removes = {hut}, .moves = {{hut, far}}}).changes.empty());
	patched.add({blocked(near, 3), blocked(far, 4)});
	EXPECT_NE(patched.ids[3], patched.ids[4]);
	EXPECT_EQ(patched.mesh.validate(), "");
}

// Finding which of many edits touch each other doesn't take comparing every two.
TEST(GlobePatchableMesh, ManyEditsApart) {
	constexpr int kAcross = 40;
	const Planet  planet(kEarthRadiusMillimeters);
	const Frame	  frame(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0));
	PatchEdits	  edits;
	for (int at = 0; at < kAcross * kAcross; ++at) {
		const Meters corner{at % kAcross * 3.0, at / kAcross * 3.0};
		edits.adds.push_back(ground(placesOf(frame, {corner, corner + Meters{1.0, 0.0}, corner + Meters{0.0, 1.0}}), at + 1));
	}
	PatchableMesh	  mesh(planet);
	const PatchReport report = mesh.applyPatch(edits);
	EXPECT_EQ(mesh.liveTriangleCount(), kAcross * kAcross);
	EXPECT_LT(report.boxesCompared, 20 * kAcross * kAcross);
	EXPECT_EQ(mesh.validate(), "");
}

// A copy shares its pages with the mesh it was made from, and neither ever shows a patch on the other: not while both are
// patched at once, nor while a third copy is read and let go of on another thread. `alone` is never copied, and all stay
// like it to the last id.
TEST(GlobePatchableMesh, CopiesPatchedApart) {
	constexpr double kSize = 12.0;
	const Planet	 planet(kEarthRadiusMillimeters);
	const Frame		 frame(planet, placeAtLatitudeLongitude(planet, 60.0, 40.0));
	std::mt19937_64	 random(1841);
	const PatchEdits chunk{
		.adds = {ground(placesOf(frame, {{-kSize, -kSize}, {kSize, -kSize}, {kSize, kSize}, {-kSize, kSize}}), 1000)}
	};
	PatchableMesh alone(planet);
	PatchableMesh mesh(planet);
	for (PatchableMesh* made : {&alone, &mesh}) {
		made->applyPatch(chunk);
		made->refreshWidths();
	}
	std::vector<RingId>		  ids;
	std::vector<nav::DoorId>  doors;
	std::vector<std::int64_t> groups;
	RingId					  lastGroup = nav::kNoRing;
	const auto				  take = [&random](auto& from) {
		   const auto at = from.begin() + static_cast<std::ptrdiff_t>(random() % from.size());
		   const auto taken = *at;
		   from.erase(at);
		   return taken;
	};
	for (std::int64_t step = 1; step <= 60; ++step) {
		PatchEdits edits{.adds = {obstacle(frame, random, kSize, 4 * step)}};
		if (ids.size() > 16) {
			edits.removes = {take(ids), take(ids)};
			const RingId moved = take(ids);
			edits.moves.push_back({moved, obstacle(frame, random, kSize, 1).ring});
			ids.push_back(moved);
		}
		const double west = between(random, -kSize, kSize - 3.0);
		const double south = between(random, -kSize, kSize - 1.0);
		const auto	 box = [&](double from, double to) {
			  return placesOf(frame, {{west + from, south}, {west + to, south}, {west + to, south + 0.2}, {west + from, south + 0.2}});
		};
		if (step % 3 == 0) { // a wall with a door in it
			edits.adds.push_back(blocked(box(0.0, 3.0), 4 * step + 1));
			edits.adds.push_back(blocked(box(1.0, 2.0), 4 * step + 1));
			edits.adds.back().openingId = 5000 + step;
			edits.doorAdds.push_back({5000 + step, frame.toPlace(Meters{west + 1.0, south}), frame.toPlace(Meters{west + 2.0, south}), 900});
			if (doors.size() > 4) {
				edits.doorRemoves.push_back(take(doors));
			}
		} else if (step % 3 == 1) { // where two walls meet, and every other time in the place of the last, by its tag
			const std::int64_t tag = nav::kBlockerGroupTagBase + step / 6;
			if (step % 6 == 4) {
				edits.removes.push_back(lastGroup);
			}
			edits.adds.push_back(blocked(box(0.0, 0.2), tag));
			edits.adds.back().blockerGroup = {4 * step + 2, 4 * step + 3};
			groups.push_back(tag);
		}

		const Held					 was = heldBy(mesh);
		PatchableMesh				 kept(step % 2 == 0 ? mesh : PatchableMesh(planet));
		PatchableMesh				 other(mesh);
		std::optional<PatchableMesh> passing(mesh);
		auto						 read = std::async(std::launch::async, [&passing] {
			Held held = heldBy(*passing);
			passing.reset();
			return held;
		});
		const auto	patch = [&edits](PatchableMesh& patched) {
			 PatchReport report = patched.applyPatch(edits);
			 patched.refreshWidths();
			 return report;
		};
		auto			  aside = std::async(std::launch::async, [&] { return patch(other); });
		const PatchReport report = patch(mesh);
		const PatchReport asideReport = aside.get();
		ASSERT_TRUE(read.get() == was) << "step " << step;
		if (step % 2 == 0) {
			ASSERT_TRUE(heldBy(kept) == was) << "step " << step;
		}
		const PatchReport aloneReport = patch(alone);
		const Held		  now = heldBy(alone);
		ASSERT_TRUE(heldBy(mesh) == now) << "step " << step;
		ASSERT_TRUE(heldBy(other) == now) << "step " << step;
		for (const PatchReport* each : {&report, &asideReport}) {
			ASSERT_EQ(each->added, aloneReport.added);
			ASSERT_EQ(each->doorsAdded, aloneReport.doorsAdded);
		}
		for (const std::int64_t tag : groups) {
			const std::vector<std::int64_t>* group = alone.blockerGroup(tag);
			for (const PatchableMesh* each : {&mesh, &other}) {
				const std::vector<std::int64_t>* found = each->blockerGroup(tag);
				ASSERT_EQ(found == nullptr, group == nullptr) << "step " << step;
				ASSERT_TRUE(found == nullptr || *found == *group) << "step " << step;
			}
		}
		if (step % 10 == 0) {
			for (const PatchableMesh* each : {&kept, &alone, &mesh, &other}) {
				ASSERT_EQ(each->validate(), "");
			}
		}
		std::ranges::copy_if(report.added, std::back_inserter(ids), [](RingId ring) { return ring != nav::kNoRing; });
		if (step % 3 == 1) {
			lastGroup = ids.back();
			ids.pop_back();
		}
		doors.insert(doors.end(), report.doorsAdded.begin(), report.doorsAdded.end());
		if (step % 3 == 0) {
			mesh = std::move(other); // and a copy goes on as the mesh
		}
	}
}
