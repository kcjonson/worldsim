#include "WalkThings.h"

#include <assets/AssetRegistry.h>
#include <cedar/graphics/Color.h>
#include <cedar/primitives/Primitives.h>
#include <globe/Frame.h>
#include <nav/NavInputBuilder.h>
#include <worldgen/data/Biome.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace world_sim::walk {

	using geometry::globe::Frame;
	using geometry::globe::Place;
	using worldview::globe::GroundCamera;

	namespace {

		constexpr double kFullTurn = 2.0 * std::numbers::pi;
		constexpr double kRockRadius = 1.0;
		constexpr double kTrunkRadius = 0.3;
		constexpr double kHutSite = 51'000.0; // metres from the pole

		constexpr glm::dvec2 kHutHalf{2.4, 1.6};
		constexpr double	 kHutHeight = 1.7; // up the screen

		constexpr std::array<const char*, 3> kTrees = {"Flora_TreePine", "Flora_TreeOak", "Flora_TreePine"};

		Place offPole(const WalkPlanet& planet, double sign, double meters, double longitudeDegrees) {
			const double colatitude = meters / planet.radiusMeters() * 360.0 / kFullTurn;
			return geometry::globe::placeAtLatitudeLongitude(planet.planet(), sign * (90.0 - colatitude), longitudeDegrees);
		}

		std::vector<glm::dvec2> cornersOf(Thing::Kind kind) {
			if (kind == Thing::Kind::Hut) {
				return {-kHutHalf, {kHutHalf.x, -kHutHalf.y}, kHutHalf, {-kHutHalf.x, kHutHalf.y}};
			}
			constexpr int			kSides = 10;
			std::vector<glm::dvec2> out;
			for (int i = 0; i < kSides; ++i) {
				const double turn = kFullTurn * i / kSides;
				out.push_back(glm::dvec2(std::cos(turn), std::sin(turn)) * (kind == Thing::Kind::Pole ? kRockRadius : kTrunkRadius));
			}
			return out;
		}

		class Laying {
		  public:
			explicit Laying(const WalkPlanet& planet)
				: planet(planet) {}

			void put(Thing::Kind kind, const Place& place) {
				if (!isDry(planet, place, kThingReachMeters) && kind != Thing::Kind::Pole) {
					return;
				}
				const Frame			 frame(planet.planet(), place);
				nav::globe::Obstacle solid{
					.key = {.place = place, .kind = static_cast<std::int64_t>(kind)},
					.outline = {.ring = {}, .blocked = true, .provenanceId = nav::kProvenancePlaced},
				};
				for (const glm::dvec2& corner : cornersOf(kind)) {
					solid.outline.ring.push_back(frame.toPlace(corner));
				}
				out.things.push_back({.kind = kind, .place = place, .obstacle = std::move(solid), .look = trees});
				trees += kind == Thing::Kind::Tree ? 1 : 0;
			}

			void putRound(const Place& middle, std::span<const glm::dvec2> spots) {
				const Frame frame(planet.planet(), middle);
				for (const glm::dvec2& spot : spots) {
					put(Thing::Kind::Tree, frame.toPlace(spot));
				}
			}

			WalkThings out;

		  private:
			const WalkPlanet& planet;
			int				  trees = 0;
		};

		// The first dry country east of longitude 0 at a latitude.
		std::optional<Place> dryAt(const WalkPlanet& planet, double latitudeDegrees) {
			constexpr double kCountryMeters = 400.0;
			for (int longitude = 0; longitude < 360; ++longitude) {
				const Place place = geometry::globe::placeAtLatitudeLongitude(planet.planet(), latitudeDegrees, longitude);
				if (isDry(planet, place, kCountryMeters)) {
					return place;
				}
			}
			return std::nullopt;
		}

		// Just inland of the first shore east of a place.
		std::optional<Place> shoreEastOf(const WalkPlanet& planet, const Place& from) {
			constexpr double kStepMeters = 20.0;
			constexpr double kInlandMeters = 60.0;
			constexpr double kFurthestMeters = 500'000.0;
			const glm::dvec3 start = glm::normalize(glm::dvec3(geometry::globe::directionOf(from)));
			const double	 ring = std::hypot(start.x, start.y);
			const double	 longitude = std::atan2(start.y, start.x);
			for (double east = 0.0; east < kFurthestMeters; east += kStepMeters) {
				const auto at = [&](double meters) {
					const double turned = longitude + meters / (planet.radiusMeters() * ring);
					return geometry::globe::placeToward(
						planet.planet(), glm::dvec3{ring * std::cos(turned), ring * std::sin(turned), start.z}
					);
				};
				if (!isDry(planet, at(east), 0.0)) {
					return at(east - kInlandMeters);
				}
			}
			return std::nullopt;
		}

		cedar::Color shade(float red, float green, float blue) {
			return {red, green, blue, 1.0F};
		}

		void fill(std::span<const cedar::Vec2> corners, const cedar::Color& color) {
			cedar::Primitives::drawPolygon({.vertices = corners, .style = {.fill = color}});
		}

		void drawRock(const glm::dvec2& at, double scale) {
			const auto draw = [&](std::span<const glm::dvec2> meters, const cedar::Color& color) {
				std::vector<cedar::Vec2> corners;
				for (const glm::dvec2& corner : meters) {
					corners.emplace_back(at + corner * scale);
				}
				fill(corners, color);
			};
			constexpr std::array<glm::dvec2, 9> kBody = {
				{{-1.0, 0.1},
				 {-0.92, -0.55},
				 {-0.5, -1.1},
				 {0.1, -1.25},
				 {0.65, -0.95},
				 {0.97, -0.4},
				 {1.0, 0.2},
				 {0.5, 0.65},
				 {-0.55, 0.62}}
			};
			constexpr std::array<glm::dvec2, 6> kTop = {
				{{-0.8, -0.5}, {-0.45, -0.98}, {0.1, -1.12}, {0.55, -0.85}, {0.2, -0.45}, {-0.35, -0.3}}
			};
			constexpr std::array<glm::dvec2, 5> kFoot = {{{-0.55, 0.62}, {-0.95, 0.12}, {-0.2, 0.22}, {0.98, 0.22}, {0.5, 0.65}}};
			draw(kBody, shade(0.47F, 0.47F, 0.48F));
			draw(kTop, shade(0.60F, 0.60F, 0.61F));
			draw(kFoot, shade(0.37F, 0.37F, 0.39F));
		}

		void drawHut(const Thing& hut, const GroundCamera& camera) {
			std::array<cedar::Vec2, 4> foot;
			for (std::size_t i = 0; i < foot.size(); ++i) {
				foot.at(i) = cedar::Vec2(onScreen(camera, hut.obstacle.outline.ring[i]));
			}
			const cedar::Vec2 up(0.0F, static_cast<float>(-kHutHeight * camera.pixelsPerMeter()));
			// Clockwise on the screen, so a wall that faces down it runs from right to left.
			for (std::size_t i = 0; i < foot.size(); ++i) {
				const cedar::Vec2 from = foot.at(i);
				const cedar::Vec2 to = foot.at((i + 1) % foot.size());
				if (from.x > to.x) {
					const float light = std::abs(from.x - to.x) / std::hypot(from.x - to.x, from.y - to.y);
					fill(
						std::array{from, to, to + up, from + up}, shade(0.34F + 0.16F * light, 0.24F + 0.11F * light, 0.15F + 0.08F * light)
					);
				}
			}
			fill(std::array{foot[0] + up, foot[1] + up, foot[2] + up, foot[3] + up}, shade(0.62F, 0.47F, 0.30F));
			const cedar::Vec2 ridge = 0.5F * (foot[0] + foot[3]) + up;
			const cedar::Vec2 end = 0.5F * (foot[1] + foot[2]) + up;
			fill(std::array{ridge, end, foot[2] + up, foot[3] + up}, shade(0.54F, 0.40F, 0.25F));
		}

	} // namespace

	bool isDry(const WalkPlanet& planet, const Place& place, double meters) {
		constexpr int kRound = 16;
		const Frame	  frame(planet.planet(), place);
		const auto	  isWet = [&](const glm::dvec2& at) {
			   const auto shares = planet.biomes->at(glm::normalize(glm::dvec3(geometry::globe::directionOf(frame.toPlace(at)))));
			   return shares.of(worldgen::Biome::Ocean) + shares.of(worldgen::Biome::Lake) > 0.4F;
		};
		for (int i = 0; i < kRound; ++i) {
			const double turn = kFullTurn * i / kRound;
			if (isWet(glm::dvec2(std::cos(turn), std::sin(turn)) * meters) ||
				isWet(glm::dvec2(std::cos(turn), std::sin(turn)) * meters * 0.5)) {
				return false;
			}
		}
		return !isWet(glm::dvec2(0.0));
	}

	WalkThings layThings(const WalkPlanet& planet) {
		constexpr std::array<glm::dvec2, 9> kGrove = {
			{{9.0, -5.0}, {13.0, 3.0}, {7.0, 8.0}, {-8.0, 7.0}, {-12.0, -2.0}, {-6.0, -9.0}, {3.0, -13.0}, {19.0, -9.0}, {-17.0, 12.0}}
		};
		// Metres from a pole, and degrees round it. None is on longitude 0 or 180, or in the way of a lap of 4, 100, or 1500 m.
		constexpr std::array<glm::dvec2, 15> kPoleTrees = {
			{{9.0, 40.0},
			 {12.0, 75.0},
			 {10.5, 118.0},
			 {15.0, 150.0},
			 {9.5, 215.0},
			 {14.0, 248.0},
			 {11.0, 290.0},
			 {17.0, 325.0},
			 {104.0, 20.0},
			 {105.0, 110.0},
			 {96.0, 200.0},
			 {104.0, 290.0},
			 {1505.0, 5.0},
			 {1495.0, 95.0},
			 {1505.0, 185.0}}
		};
		Laying laying(planet);
		for (const double sign : {1.0, -1.0}) {
			const Place pole = geometry::globe::placeAtLatitudeLongitude(planet.planet(), sign * 90.0, 0.0);
			laying.put(Thing::Kind::Pole, pole);
			for (const glm::dvec2& tree : kPoleTrees) {
				laying.put(Thing::Kind::Tree, offPole(planet, sign, tree.x, tree.y));
			}
		}
		laying.out.sites.push_back({.name = "north pole", .place = offPole(planet, 1.0, 1.0, 0.0)});
		const double hutLatitude = 90.0 - kHutSite / planet.radiusMeters() * 360.0 / kFullTurn;
		if (const auto place = dryAt(planet, hutLatitude)) {
			laying.put(Thing::Kind::Hut, *place);
			laying.putRound(*place, kGrove);
			laying.out.sites.push_back({.name = "hut, 51 km from the pole", .place = *place});
		}
		if (const auto place = dryAt(planet, 45.0)) {
			laying.putRound(*place, kGrove);
			laying.out.sites.push_back({.name = "45 degrees north", .place = *place});
			if (const auto shore = shoreEastOf(planet, *place)) {
				laying.putRound(*shore, kGrove);
				laying.out.sites.push_back({.name = "shore", .place = *shore});
			}
		}
		laying.out.sites.push_back({.name = "south pole", .place = offPole(planet, -1.0, 1.0, 0.0)});
		return std::move(laying.out);
	}

	glm::dvec2 onScreen(const GroundCamera& camera, const Place& place) {
		return camera.viewport() / 2.0 + camera.metersTo(glm::dvec3(geometry::globe::directionOf(place))) * camera.pixelsPerMeter();
	}

	void drawMesh(const cedar::TessellatedMesh& mesh, const glm::dvec2& at, double pixelsPerMeter) {
		std::vector<cedar::Vec2> corners;
		corners.reserve(mesh.vertices.size());
		for (const cedar::Vec2& corner : mesh.vertices) {
			corners.emplace_back(at + glm::dvec2(corner) * pixelsPerMeter);
		}
		cedar::Primitives::drawTriangles(
			{.vertices = corners.data(),
			 .indices = mesh.indices.data(),
			 .vertexCount = corners.size(),
			 .indexCount = mesh.indices.size(),
			 .color = cedar::Color::white(),
			 .colors = mesh.hasColors() ? mesh.colors.data() : nullptr}
		);
	}

	void drawThing(const Thing& thing, const GroundCamera& camera) {
		const glm::dvec2 at = onScreen(camera, thing.place);
		switch (thing.kind) {
			case Thing::Kind::Pole:
				drawRock(at, camera.pixelsPerMeter());
				break;
			case Thing::Kind::Tree: {
				const char* name = kTrees.at(static_cast<std::size_t>(thing.look) % kTrees.size());
				const auto	variant = static_cast<std::uint16_t>(thing.look % 2);
				if (const auto* mesh = assets::AssetRegistry::Get().getTemplate(name, {.variant = variant})) {
					drawMesh(*mesh, at, camera.pixelsPerMeter());
				}
				break;
			}
			case Thing::Kind::Hut:
				drawHut(thing, camera);
				break;
		}
	}

} // namespace world_sim::walk
