// The round planet's ground (docs/technical/world-coordinates.md, section 13.4), to be walked over: a made-up planet looked at
// from above, north up, with the game's pan and zoom. Nothing lives on it.
//
// /api/control?action=walk goes to a place and says how it is looked at; /api/state?what=walk tells what is drawn.
// action=walktimes times the ground's shader against today's over views that are alike (scripts/walk-times.mjs).

#include "ChunkMaker.h"
#include "GameBootstrap.h"
#include "GroundSurvey.h"
#include "GroundTimes.h"
#include "SceneTypes.h"
#include "TodaysGround.h"
#include "WalkCamera.h"
#include "WalkPlanet.h"
#include "scenes/game/dev/DevJson.h"
#include "scenes/game/dev/DevParams.h"

#include <application/App.h>
#include <assets/AssetRegistry.h>
#include <assets/placement/CanopyCover.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/utils/Log.h>
#include <scene/Scene.h>
#include <sitka/input/InputTypes.h>
#include <theme/Keys.h>
#include <world/camera/WorldCamera.h>
#include <world/rendering/GroundTileBank.h>
#include <world/rendering/globe/GlobeGroundRenderer.h>
#include <worldgen/data/PhysicalConstants.h>

#include <GL/glew.h>
#include <glm/geometric.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

	using namespace world_sim::walk;
	using world_sim::DevParam;
	using worldgen::Biome;

	constexpr const char* kSceneName = "walk";

	std::optional<Biome> biomeNamed(const std::string& name) {
		for (int i = 0; i < static_cast<int>(Biome::Count); ++i) {
			if (name == worldgen::biomeToString(static_cast<Biome>(i))) {
				return static_cast<Biome>(i);
			}
		}
		return std::nullopt;
	}

	constexpr std::array kWalkParams = {
		DevParam::number("lat", -90.0, 90.0),
		DevParam::number("lon", -360.0, 360.0),
		DevParam::number("east", -1e6, 1e6), // metres from there
		DevParam::number("south", -1e6, 1e6),
		DevParam::number("zoom", 0.1, 25.0),
		DevParam::number("radius", 0.05, 10.0), // in Earth's
		DevParam::text("one"),					// go to where these two biomes meet, east along the latitude
		DevParam::text("other"),
		DevParam::number("river", 0.0, 60.0),	// lay one of this width here, or 0 for none anywhere
		DevParam::number("time", -1.0, 3600.0), // stop the water's clock, or start it again at -1
		DevParam::flag("today"),				// today's ground between the same biomes in place of the new
	};

	class WalkScene : public app::Scene {
	  public:
		void onEnter(app::App& app) override {
			registrations.push_back(app.devServer().control("walk", [this](const app::DevRequest& request) { return walk(request); }));
			registrations.push_back(app.devServer().stateProvider("walk", [this] { return describe(); }));
			registrations.push_back(app.devServer().control("walktimes", [this](const app::DevRequest&) { return startTimes(); }));
			registrations.push_back(app.devServer().stateProvider("walktimes", [this] { return describeTimes(); }));
		}

		void onExit() override {
			registrations.clear();
			run.reset();
			today.reset();
			renderer.reset();
			chunks.reset();
		}

		const char* name() const override { return kSceneName; }

		bool handleEvent(const sitka::InputEvent& event) override {
			if (event.type != sitka::InputEvent::Type::Scroll) {
				return false;
			}
			pendingScroll += event.scroll.y;
			return true;
		}

		void update(const app::FrameContext& frame) override {
			if (!renderer) {
				bakeAndStart();
				return;
			}
			if (run) {
				return;
			}
			const auto down = [&](sitka::Key one, sitka::Key other) {
				return theme::key(frame.input, one).down || theme::key(frame.input, other).down ? 1.0 : 0.0;
			};
			glm::dvec2 way{
				down(sitka::Key::D, sitka::Key::Right) - down(sitka::Key::A, sitka::Key::Left),
				down(sitka::Key::S, sitka::Key::Down) - down(sitka::Key::W, sitka::Key::Up)
			};
			way /= std::max(1.0, glm::length(way));
			camera.move(way, frame.dt, radiusMeters);
			for (; pendingScroll >= 1.0F; pendingScroll -= 1.0F) {
				camera.zoomIn();
			}
			for (; pendingScroll <= -1.0F; pendingScroll += 1.0F) {
				camera.zoomOut();
			}
			camera.update(frame.dt, radiusMeters);
		}

		void render(float /*alpha*/) override {
			glClearColor(0.1F, 0.0F, 0.1F, 1.0F);
			glClear(GL_COLOR_BUFFER_BIT);
			if (!renderer) {
				return;
			}
			if (run) {
				stepTimes();
				return;
			}
			if (today) {
				isComplete = today->prepare(viewport(), camera.zoom());
				today->draw(viewport(), camera.zoom());
				return;
			}
			prepareNew();
			drawNew();
		}

		std::string exportState() const override { return describe(); }

	  private:
		static glm::ivec2 viewport() {
			glm::ivec2 size{0};
			cedar::Primitives::getLogicalViewport(size.x, size.y);
			return size;
		}

		void bakeAndStart() {
			const world_sim::GroundBakeStep step = world_sim::stepGroundBake();
			if (!step.done) {
				return;
			}
			for (const std::string& error : step.errors) {
				LOG_ERROR(Game, "Walk: %s", error.c_str());
			}
			renderer = std::make_unique<worldview::globe::GlobeGroundRenderer>(world_sim::groundTiles());
			canopy = assets::canopyCoverFromDefinitions(assets::AssetRegistry::Get());
			setPlanet(makeWalkPlanet(radiusMeters));
			goTo(50.0, 0.0);
		}

		void setPlanet(WalkPlanet planet) { chunks = std::make_unique<ChunkMaker>(std::move(planet), canopy); }

		void goTo(double latitudeDegrees, double longitudeDegrees) {
			constexpr double kRadians = std::numbers::pi / 180.0;
			// A quarter turn's cosine isn't quite 0 in doubles, and at a pole any longitude is as good.
			const double latitude = latitudeDegrees * kRadians;
			const double ring = std::abs(latitudeDegrees) == 90.0 ? 0.0 : std::cos(latitude);
			const double longitude = longitudeDegrees * kRadians;
			camera.lookAt({ring * std::cos(longitude), ring * std::sin(longitude), std::sin(latitude)});
		}

		void goTo(const geometry::globe::Place& place) { camera.lookAt(glm::dvec3(geometry::globe::directionOf(place))); }

		// The chunks in view that are made, for the camera where it is.
		void prepareNew() {
			const worldview::globe::GroundCamera ground = camera.ground(radiusMeters, glm::dvec2(viewport()));
			const auto							 names = chunks->inView(ground);
			shown = chunks->pictures(names);
			// Those made last frame may not all have gone to the graphics card.
			isComplete =
				shown.size() == names.size() && std::ranges::all_of(shown, [&](const auto& chunk) { return renderer->has(*chunk); });
		}

		void drawNew() {
			int framebufferWidth = 0;
			int framebufferHeight = 0;
			cedar::Primitives::getViewport(framebufferWidth, framebufferHeight);
			const double running = std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt).count();
			const auto	 ground = camera.ground(radiusMeters, glm::dvec2(viewport()));
			isDrawn = renderer->render(
				{.camera = ground,
				 .chunks = shown,
				 .seed = 424242,
				 .seconds = stoppedSeconds.value_or(running),
				 .framebufferScale = static_cast<float>(framebufferWidth) / static_cast<float>(std::max(1, viewport().x))}
			);
		}

		static app::DevResponse refused(const std::string& why) {
			return {.status = 400, .body = "{\"error\":\"" + world_sim::jsonEscape(why) + "\"}"};
		}

		app::DevResponse walk(const app::DevRequest& request) {
			if (!renderer || run) {
				return {.status = 409, .body = R"({"error":"walk: the ground is still being baked, or timed"})"};
			}
			// The server's own parameter comes along.
			std::map<std::string, std::string> given = request.params;
			given.erase("action");
			if (const std::string refusal = world_sim::devParamRefusal("walk", kWalkParams, given); !refusal.empty()) {
				return refused(refusal);
			}
			const auto number = [&](const char* key) -> std::optional<double> {
				const auto found = given.find(key);
				return found == given.end() ? std::nullopt : std::optional(std::strtod(found->second.c_str(), nullptr));
			};
			if (given.contains("one") != given.contains("other")) {
				return refused("walk: one and other go together");
			}
			std::optional<BorderArgs> border;
			if (given.contains("one")) {
				const auto one = biomeNamed(given["one"]);
				const auto other = biomeNamed(given["other"]);
				if (!one || !other) {
					return refused("walk: one and other are biomes, as worldgen names them");
				}
				border = BorderArgs{.one = *one, .other = *other};
			}

			if (const auto radius = number("radius"); radius && *radius * worldgen::kEarthRadiusMeters != radiusMeters) {
				radiusMeters = *radius * worldgen::kEarthRadiusMeters;
				setPlanet(makeWalkPlanet(radiusMeters));
			}
			const glm::dvec2 at = latitudeLongitude();
			if (border) {
				border->latitudeDegrees = number("lat").value_or(at.x);
				border->longitudeDegrees = number("lon").value_or(at.y);
				const auto found = findBorder(chunks->planet(), *border);
				if (!found) {
					return refused("walk: no such border at this latitude");
				}
				goTo(*found);
			} else if (number("lat") || number("lon")) {
				goTo(number("lat").value_or(at.x), number("lon").value_or(at.y));
			}
			const glm::dvec2 step{number("east").value_or(0.0), number("south").value_or(0.0)};
			if (step != glm::dvec2(0.0)) {
				camera.lookAt(camera.ground(radiusMeters, glm::dvec2(1.0)).directionAt(step));
			}
			if (const auto zoom = number("zoom")) {
				camera.setZoom(static_cast<float>(*zoom));
			}
			if (const auto width = number("river")) {
				setPlanet(withRiver(*width));
			}
			if (const auto time = number("time")) {
				stoppedSeconds = *time < 0.0 ? std::nullopt : time;
			}
			if (given.contains("today")) {
				today.reset();
				if (world_sim::devFlag(given["today"])) {
					const BorderArgs kinds =
						border.value_or(BorderArgs{.one = Biome::TemperateGrassland, .other = Biome::TemperateGrassland});
					today = std::make_unique<TodaysGround>(
						world_sim::groundTiles(),
						canopy,
						TodaysGround::Args{.one = kinds.one, .other = kinds.other, .hasRiver = number("river").value_or(0.0) > 0.0}
					);
				}
			} else if (today && step != glm::dvec2(0.0)) {
				today->moveBy(step);
			}
			isComplete = false;
			return {.body = describe()};
		}

		// The planet with one river, past where the camera is, or none.
		WalkPlanet withRiver(double widthMeters) const {
			WalkPlanet planet = chunks->planet();
			planet.water.clear();
			planet.rivers.clear();
			if (widthMeters > 0.0) {
				layRiver(planet, {.middle = geometry::globe::placeToward(planet.planet(), camera.direction()), .widthMeters = widthMeters});
			}
			return planet;
		}

		glm::dvec2 latitudeLongitude() const {
			constexpr double  kDegrees = 180.0 / std::numbers::pi;
			const glm::dvec3& at = camera.direction();
			return {std::atan2(at.z, std::sqrt(at.x * at.x + at.y * at.y)) * kDegrees, std::atan2(at.y, at.x) * kDegrees};
		}

		// `failed` names chunks that couldn't be made, for which `complete` stays false.
		std::string describe() const {
			std::array<char, 512> text{};
			const glm::dvec2	  at = latitudeLongitude();
			std::snprintf(
				text.data(),
				text.size(),
				R"({"ready":%s,"complete":%s,"drawn":%s,"today":%s,"lat":%.9f,"lon":%.9f,"zoom":%.3f,"radiusMeters":%.0f,"todayBytes":%zu,"todayChunks":%zu,"chunks":[)",
				renderer ? "true" : "false",
				isComplete ? "true" : "false",
				isDrawn ? "true" : "false",
				today ? "true" : "false",
				at.x,
				at.y,
				static_cast<double>(camera.zoom()),
				radiusMeters,
				today ? today->bytesInView() : 0,
				today ? today->chunksInView() : 0
			);
			std::string out = text.data();
			if (renderer) {
				for (const auto& chunk : renderer->uploaded()) {
					std::snprintf(
						text.data(),
						text.size(),
						R"(%s{"band":%d,"number":%d,"bytes":%zu,"waterBytes":%zu})",
						out.back() == '[' ? "" : ",",
						chunk.name.band,
						chunk.name.number,
						chunk.bytes,
						chunk.waterBytes
					);
					out += text.data();
				}
			}
			out += "],\"failed\":[";
			if (chunks) {
				for (const auto& [name, why] : chunks->failures()) {
					out += out.back() == '[' ? "" : ",";
					out += R"({"band":)" + std::to_string(name.band) + R"(,"number":)" + std::to_string(name.number) + R"(,"why":")" +
						   world_sim::jsonEscape(why) + R"("})";
				}
			}
			return out + "]}";
		}

		// ---- Timing the ground's shader ----

		struct Kind {
			const char* name;
			Biome		biome;
			double		riverMeters;
			double GroundShares::* share; // what its views should have more and less of
		};
		static constexpr std::array<Kind, 3> kKinds = {{
			{.name = "dry", .biome = Biome::HotDesert, .riverMeters = 0.0, .share = &GroundShares::edge},
			{.name = "edges", .biome = Biome::AlpineTundra, .riverMeters = 0.0, .share = &GroundShares::edge},
			{.name = "river", .biome = Biome::SemiDesert, .riverMeters = 12.0, .share = &GroundShares::water},
		}};
		static constexpr std::size_t		 kSpots = 3;	 // at each zoom
		static constexpr double				 kCountry = 1.3; // the furthest view's size, for the country to find them in

		// How far apart two views' shares of edge, water, and shore may be for them to be alike.
		static constexpr double kTolerance = 0.02;

		struct Timed {
			const char*			  kind;
			float				  zoom;
			AlikeViews			  views;
			std::array<double, 2> milliseconds; // the new and today's
		};
		struct Spot {
			float	   zoom;
			AlikeViews views; // the new ground's and today's
		};
		struct TimedRun {
			std::size_t							 kind = 0;
			bool								 isPlaced = false;
			glm::dvec3							 start{1.0, 0.0, 0.0};
			std::vector<world::globe::ChunkName> country; // kept until all spots are timed
			std::vector<Spot>					 spots;	  // empty until the country is surveyed
			std::size_t							 spot = 0;
			GroundTimes							 times;
		};

		app::DevResponse startTimes() {
			if (!renderer || run) {
				return {.status = 409, .body = R"({"error":"walktimes: the ground is still being baked, or timed"})"};
			}
			timed.clear();
			timesError.clear();
			run = std::make_unique<TimedRun>();
			return {.body = R"({"status":"started"})"};
		}

		static glm::dvec2 viewMeters(float zoom) { return glm::dvec2(viewport()) / (WalkCamera::kPixelsPerMeter * zoom); }

		void stopTimes(const std::string& error = {}) {
			timesError = error;
			run.reset();
			today.reset();
			setPlanet(withRiver(0.0));
		}

		void stepTimes() {
			const Kind& kind = kKinds[run->kind];
			if (!run->isPlaced && !placeTimes(kind)) {
				return;
			}
			if (const auto failures = chunks->failures(); !failures.empty()) {
				stopTimes("a chunk can't be made: " + failures.begin()->second);
				return;
			}
			if (run->spots.empty()) {
				if (today->prepare(viewport(), world::kZoomLevels.front()) &&
					chunks->pictures(run->country).size() == run->country.size()) {
					planTimes(kind);
				}
				return;
			}

			const Spot& spot = run->spots[run->spot];
			camera.lookAt(run->start);
			camera.lookAt(camera.ground(radiusMeters, glm::dvec2(1.0)).directionAt(spot.views.oneAt));
			camera.setZoom(spot.zoom);
			today->lookAt(spot.views.otherAt);
			const bool isTodayReady = today->prepare(viewport(), spot.zoom);
			shown = chunks->pictures(run->country);
			const auto inView = chunks->inView(camera.ground(radiusMeters, glm::dvec2(viewport())));
			std::erase_if(shown, [&](const auto& chunk) { return std::ranges::find(inView, chunk->name) == inView.end(); });
			if (!std::ranges::all_of(shown, [&](const auto& chunk) { return renderer->has(*chunk); })) {
				drawNew(); // takes one to the graphics card
				return;
			}
			if (!isTodayReady || !run->times.step({[this] { drawNew(); }, [this, zoom = spot.zoom] { today->draw(viewport(), zoom); }})) {
				return;
			}
			timed.push_back({.kind = kind.name, .zoom = spot.zoom, .views = spot.views, .milliseconds = run->times.finish()});
			if (++run->spot < run->spots.size()) {
				return;
			}
			run->spots.clear();
			run->spot = 0;
			run->isPlaced = false;
			if (++run->kind == kKinds.size()) {
				stopTimes();
			}
		}

		// The planet and today's ground of a kind.
		bool placeTimes(const Kind& kind) {
			run->isPlaced = true;
			setPlanet(withRiver(0.0));
			const auto found = findBorder(chunks->planet(), {.latitudeDegrees = 50.0, .one = kind.biome, .other = kind.biome});
			if (!found) {
				stopTimes(std::string("there is no ") + worldgen::biomeToString(kind.biome) + " to time at this latitude");
				return false;
			}
			goTo(*found);
			setPlanet(withRiver(kind.riverMeters));
			today.reset(); // two can't have their sheets active at once
			today = std::make_unique<TodaysGround>(
				world_sim::groundTiles(),
				canopy,
				TodaysGround::Args{.one = kind.biome, .other = kind.biome, .hasRiver = kind.riverMeters > 0.0}
			);
			run->start = camera.direction();
			camera.setZoom(world::kZoomLevels.front());
			run->country = chunks->inView(camera.ground(radiusMeters, glm::dvec2(viewport()) * kCountry));
			return true;
		}

		// Where to look at every zoom, once the country is made.
		void planTimes(const Kind& kind) {
			using world::globe::ChunkName;
			std::map<ChunkName, std::shared_ptr<const worldview::globe::ChunkPicture>> pictures;
			for (const auto& chunk : chunks->pictures(run->country)) {
				pictures[chunk->name] = chunk;
			}
			const glm::dvec2   size = viewMeters(world::kZoomLevels.front()) * kCountry;
			const auto		   ground = camera.ground(radiusMeters, glm::dvec2(1.0));
			const WalkPlanet&  planet = chunks->planet();
			bool			   isWhole = true;
			const GroundSurvey one(size, [&](const glm::dvec2& meters) -> std::uint8_t {
				const glm::dvec3 way = ground.directionAt(meters);
				const auto		 found = pictures.find(planet.chunks->chunkAt(geometry::globe::placeToward(planet.planet(), way)));
				isWhole = isWhole && found != pictures.end();
				return found == pictures.end() ? 0 : kindOfGround(*found->second, way);
			});
			if (!isWhole) {
				stopTimes("the country to time in isn't all made");
				return;
			}
			const GroundSurvey other = today->survey(size);
			for (const float zoom : world::kZoomLevels) {
				for (const AlikeViews& views : alikeViews(one, other, viewMeters(zoom), kind.share, kSpots)) {
					run->spots.push_back({.zoom = zoom, .views = views});
				}
			}
		}

		std::string describeTimes() const {
			std::array<char, 400> text{};
			std::string			  out = std::string(R"({"running":)") + (run ? "true" : "false") + R"(,"error":")" +
							  world_sim::jsonEscape(timesError) + R"(","count":)" +
							  std::to_string(kKinds.size() * world::kZoomLevels.size() * kSpots) + R"(,"tolerance":)" +
							  world_sim::jsonNumber(kTolerance) + R"(,"times":[)";
			const auto	side = [](double milliseconds, const GroundShares& shares) {
				 std::array<char, 160> one{};
				 std::snprintf(
					 one.data(),
					 one.size(),
					 R"({"ms":%.4f,"edge":%.3f,"water":%.3f,"shore":%.3f})",
					 milliseconds,
					 shares.edge,
					 shares.water,
					 shares.shore
				 );
				 return std::string(one.data());
			};
			for (const Timed& entry : timed) {
				std::snprintf(
					text.data(),
					text.size(),
					R"(%s{"kind":"%s","zoom":%.2f,"alike":%s,"new":%s,"today":%s})",
					out.back() == '[' ? "" : ",",
					entry.kind,
					static_cast<double>(entry.zoom),
					entry.views.one.furthestFrom(entry.views.other) <= kTolerance ? "true" : "false",
					side(entry.milliseconds[0], entry.views.one).c_str(),
					side(entry.milliseconds[1], entry.views.other).c_str()
				);
				out += text.data();
			}
			return out + "]}";
		}

		std::vector<app::DevServer::Registration>						   registrations;
		double															   radiusMeters = worldgen::kEarthRadiusMeters;
		world::grove::CanopyCover										   canopy;
		std::unique_ptr<ChunkMaker>										   chunks;
		std::unique_ptr<worldview::globe::GlobeGroundRenderer>			   renderer; // once the ground's textures are baked
		std::unique_ptr<TodaysGround>									   today;	 // in place of the new, when asked for
		std::vector<std::shared_ptr<const worldview::globe::ChunkPicture>> shown;
		WalkCamera														   camera;
		float															   pendingScroll = 0.0F;
		std::chrono::steady_clock::time_point							   startedAt = std::chrono::steady_clock::now();
		std::optional<double>											   stoppedSeconds;
		bool															   isComplete = false; // every chunk in view is made
		bool															   isDrawn = false;

		std::unique_ptr<TimedRun> run;
		std::vector<Timed>		  timed;
		std::string				  timesError;
	};

} // namespace

namespace world_sim::scenes {
	extern const SceneInfo Walk = {kSceneName, []() { return std::make_unique<WalkScene>(); }};
} // namespace world_sim::scenes
