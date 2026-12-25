// The round planet (docs/technical/world-coordinates.md, step 8 of section 13.4), to be walked round: a planet the game's
// world generator made, looked at from above, north up, and two colonists by its north pole who only walk.
//
// Left click picks a colonist and right click sends him; a double click looks at him. The game's keys and wheel pan, zoom, and
// set the time's speed, and a drag pans. Tab looks at the next place there is something to see, L sends the picked one round
// the pole, B brings him to the middle of the view, and R makes the planet again at the other radius.
//
// /api/dev/go, send, door, speed, and trace do it all without a mouse, and /api/state?what=walk tells how it goes.
// /api/control?action=walktimes times the ground's shader against today's over views that are alike (scripts/walk-times.mjs).

#include "GameBootstrap.h"
#include "GroundSurvey.h"
#include "GroundTimes.h"
#include "SceneTypes.h"
#include "TodaysGround.h"
#include "WalkCamera.h"
#include "WalkGround.h"
#include "WalkPlanet.h"
#include "WalkThings.h"
#include "Walkers.h"
#include "scenes/game/dev/DevJson.h"
#include "scenes/game/dev/DevParams.h"

#include <application/App.h>
#include <assets/AssetRegistry.h>
#include <assets/placement/CanopyCover.h>
#include <cedar/primitives/Primitives.h>
#include <cedar/utils/Log.h>
#include <globe/Frame.h>
#include <scene/Scene.h>
#include <sitka/input/InputTypes.h>
#include <theme/Keys.h>
#include <world/camera/WorldCamera.h>
#include <world/rendering/GroundTileBank.h>
#include <world/rendering/globe/GlobeGroundRenderer.h>
#include <worldgen/data/PhysicalConstants.h>
#include <worldgen/pipeline/PlanetGenerator.h>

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
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

	using namespace world_sim::walk;
	using world_sim::DevParam;
	using worldgen::Biome;

	constexpr const char* kSceneName = "walk";

	constexpr std::array kRadii = {1.0, 0.1}; // in Earth's

	constexpr std::array kGoParams = {
		DevParam::number("lat", -90.0, 90.0),
		DevParam::number("lon", -360.0, 360.0),
		DevParam::number("east", -1e6, 1e6), // metres from there
		DevParam::number("south", -1e6, 1e6),
		DevParam::whole("to", 0.0, 1.0),   // a colonist
		DevParam::whole("site", 0.0, 9.0), // of those the state names
		DevParam::number("zoom", 0.1, 25.0),
		DevParam::number("radius", 0.05, 10.0), // in Earth's; makes the planet again
		DevParam::number("time", -1.0, 3600.0), // stop the water's clock, or start it again at -1
	};
	constexpr std::array kSendParams = {
		DevParam::whole("who", 0.0, 1.0),
		DevParam::number("lat", -90.0, 90.0),
		DevParam::number("lon", -360.0, 360.0),
		DevParam::number("east", -1e6, 1e6), // metres from there, or from where he is
		DevParam::number("south", -1e6, 1e6),
		DevParam::flag("bring"), // put him there at once
		DevParam::flag("lap"),	 // round the pole he is nearest, as far from it as he is
	};
	constexpr std::array kDoorParams = {DevParam::flag("open")};
	constexpr std::array kSpeedParams = {DevParam::number("value", 0.0, 10.0).required()};
	constexpr std::array kTraceParams = {DevParam::whole("frames", 1.0, 20'000.0).required()};

	class WalkScene : public app::Scene {
	  public:
		void onEnter(app::App& app) override {
			const auto route = [&](const char* verb, std::span<const DevParam> params, auto run) {
				registrations.push_back(app.devServer().route(verb, [this, verb, params, run](const app::DevRequest& request) {
					if (!walkers || this->run) {
						return app::DevResponse{
							.status = 409, .body = R"({"error":"walk: the planet is still being made, or its ground timed"})"
						};
					}
					if (const std::string refusal = world_sim::devParamRefusal(verb, params, request.params); !refusal.empty()) {
						return refused(refusal);
					}
					return run(Given{request.params});
				}));
			};
			route("go", kGoParams, [this](const Given& given) { return go(given); });
			route("send", kSendParams, [this](const Given& given) { return send(given); });
			route("door", kDoorParams, [this](const Given& given) {
				if (!things.house) {
					return refused("door: there is no house");
				}
				things.house->isOpen = given.isOn("open");
				walkers->setHouse(*things.house);
				return app::DevResponse{.body = describe()};
			});
			route("speed", kSpeedParams, [this](const Given& given) {
				setSpeed(*given.number("value"));
				return app::DevResponse{.body = describe()};
			});
			route("trace", kTraceParams, [this](const Given& given) {
				trace.clear();
				framesToTrace = static_cast<std::size_t>(*given.number("frames"));
				return app::DevResponse{.body = R"({"status":"started"})"};
			});
			registrations.push_back(app.devServer().stateProvider("walk", [this] { return describe(); }));
			registrations.push_back(app.devServer().stateProvider("walktrace", [this] { return describeTrace(); }));
			registrations.push_back(app.devServer().control("walktimes", [this](const app::DevRequest&) { return startTimes(); }));
			registrations.push_back(app.devServer().stateProvider("walktimes", [this] { return describeTimes(); }));
		}

		void onExit() override {
			registrations.clear();
			run.reset();
			today.reset();
			walkers.reset();
			ground.reset();
			generator.reset();
			renderer.reset();
		}

		const char* name() const override { return kSceneName; }

		bool handleEvent(const sitka::InputEvent& event) override {
			using Type = sitka::InputEvent::Type;
			switch (event.type) {
				case Type::Scroll:
					pendingScroll += event.scroll.y;
					return true;
				case Type::PointerDown:
					press(event);
					return true;
				case Type::PointerMove:
					if (drag) {
						drag->isMoving = drag->isMoving || glm::distance(event.position, drag->from) > kDragPixels;
						if (drag->isMoving) {
							pendingDrag += event.position - drag->last;
							drag->last = event.position;
						}
					}
					return drag.has_value();
				case Type::PointerUp:
					if (drag && event.mouseButton == drag->button) {
						if (!drag->isMoving && drag->button == sitka::MouseButton::Left && walkers) {
							click(event);
						}
						drag.reset();
					}
					return true;
				default:
					return false;
			}
		}

		void update(const app::FrameContext& frame) override {
			if (!renderer) {
				bakeAndStart();
				return;
			}
			if (generator) {
				takePlanet();
				return;
			}
			if (run) {
				return;
			}
			pan(frame);
			readKeys(frame.input);
			if (generator) {
				return;
			}
			ground->pictures().look(camera.ground(radiusMeters, glm::dvec2(viewport())), viewSpeed);
			walkers->walk(frame.dt * speed);
			ground->update();
			walkers->growMesh();
			frameSeconds = frame.dt;
		}

		void render(float /*alpha*/) override {
			glClearColor(0.1F, 0.0F, 0.1F, 1.0F);
			glClear(GL_COLOR_BUFFER_BIT);
			if (generator) {
				const int percent = static_cast<int>(generator->progress().totalFraction * 100.0F);
				drawLine("Making the planet, " + std::to_string(percent) + "%");
			}
			if (generator || !renderer) {
				return;
			}
			if (run) {
				stepTimes();
				return;
			}
			drawWalk();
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
			makePlanet(kRadii.front());
		}

		void makePlanet(double earthRadii) {
			walkers.reset();
			ground.reset();
			trace.clear();
			framesToTrace = 0;
			generator = std::make_unique<worldgen::PlanetGenerator>();
			generator->start(walkPlanetParams(earthRadii));
			radiusMeters = earthRadii * worldgen::kEarthRadiusMeters;
		}

		void takePlanet() {
			using State = worldgen::GenerationProgress::State;
			const State state = generator->progress().state;
			if (state == State::Failed) {
				LOG_ERROR(Game, "Walk: the planet can't be made: %s", generator->failureReason().c_str());
			}
			if (state != State::Complete) {
				return;
			}
			setPlanet(walkPlanetOf(generator->takeResult()));
			generator.reset();
			settle();
		}

		void setPlanet(WalkPlanet planet) {
			walkers.reset();
			ground = std::make_unique<WalkGround>(std::move(planet), canopy);
			radiusMeters = ground->planet().radiusMeters();
		}

		// Two colonists, on either side of the pole.
		void settle() {
			constexpr double	  kFromPoleMeters = 6.0;
			constexpr std::size_t kZoomIndex = 4; // shows both, with the view at the pole's stop
			things = layThings(ground->planet());
			walkers = std::make_unique<Walkers>(*ground, things.things);
			if (things.house) {
				walkers->setHouse(*things.house);
			}
			const double latitude = 90.0 - kFromPoleMeters / radiusMeters * 180.0 / std::numbers::pi;
			walkers->add("Ada", geometry::globe::placeAtLatitudeLongitude(ground->planet().planet(), latitude, 0.0));
			walkers->add("Bram", geometry::globe::placeAtLatitudeLongitude(ground->planet().planet(), latitude, 180.0));
			picked = 0;
			site = 0;
			setSpeed(1.0);
			camera.setZoom(world::kZoomLevels[kZoomIndex]);
			goTo(walkers->all().front().at.place);
		}

		void goTo(double latitudeDegrees, double longitudeDegrees) {
			constexpr double kRadians = std::numbers::pi / 180.0;
			// A quarter turn's cosine isn't quite 0 in doubles, and at a pole any longitude is as good.
			const double latitude = latitudeDegrees * kRadians;
			const double ring = std::abs(latitudeDegrees) == 90.0 ? 0.0 : std::cos(latitude);
			const double longitude = longitudeDegrees * kRadians;
			camera.lookAt({ring * std::cos(longitude), ring * std::sin(longitude), std::sin(latitude)});
		}

		void goTo(const geometry::globe::Place& place) { camera.lookAt(glm::dvec3(geometry::globe::directionOf(place))); }

		// ---- The mouse and the keys ----

		struct Drag {
			sitka::MouseButton button = sitka::MouseButton::Left;
			glm::vec2		   from{0.0F};
			glm::vec2		   last{0.0F};
			bool			   isMoving = false;
		};
		static constexpr float	kDragPixels = 4.0F;
		static constexpr double kDoubleClickSeconds = 0.4;

		geometry::globe::Place placeUnder(const glm::vec2& pointer) const {
			const auto		 view = camera.ground(radiusMeters, glm::dvec2(viewport()));
			const glm::dvec2 meters = (glm::dvec2(pointer) - view.viewport() / 2.0) / view.pixelsPerMeter();
			return geometry::globe::placeToward(ground->planet().planet(), view.directionAt(meters));
		}

		void press(const sitka::InputEvent& event) {
			if (event.mouseButton == sitka::MouseButton::Right) {
				if (walkers && !run) {
					walkers->send(picked, placeUnder(event.position));
				}
			} else if (!drag) {
				drag = Drag{.button = event.mouseButton, .from = event.position, .last = event.position};
			}
		}

		void click(const sitka::InputEvent& event) {
			constexpr double kFeetPixels = 12.0;
			constexpr double kBodyMeters = 0.9;
			const auto		 view = camera.ground(radiusMeters, glm::dvec2(viewport()));
			double			 nearest = std::max(kFeetPixels, kBodyMeters * view.pixelsPerMeter());
			bool			 isAny = false;
			for (std::size_t i = 0; i < walkers->all().size(); ++i) {
				glm::dvec2 middle = onScreen(view, walkers->all()[i].at.place);
				middle.y -= 0.5 * kBodyMeters * view.pixelsPerMeter();
				if (const double away = glm::distance(middle, glm::dvec2(event.position)); away < nearest) {
					nearest = away;
					picked = i;
					isAny = true;
				}
			}
			if (isAny && event.time - lastClick < kDoubleClickSeconds) {
				goTo(walkers->all()[picked].at.place);
			}
			lastClick = isAny ? event.time : -1.0;
		}

		void pan(const app::FrameContext& frame) {
			const auto down = [&](sitka::Key one, sitka::Key other) {
				return theme::key(frame.input, one).down || theme::key(frame.input, other).down ? 1.0 : 0.0;
			};
			glm::dvec2 way{
				down(sitka::Key::D, sitka::Key::Right) - down(sitka::Key::A, sitka::Key::Left),
				down(sitka::Key::S, sitka::Key::Down) - down(sitka::Key::W, sitka::Key::Up)
			};
			way /= std::max(1.0, glm::length(way));
			for (; pendingScroll >= 1.0F; pendingScroll -= 1.0F) {
				camera.zoomIn();
			}
			for (; pendingScroll <= -1.0F; pendingScroll += 1.0F) {
				camera.zoomOut();
			}
			const glm::dvec2 dragged = -glm::dvec2(pendingDrag) / (WalkCamera::kPixelsPerMeter * camera.zoom());
			pendingDrag = {};
			camera.shift(dragged, radiusMeters);
			camera.move(camera.speedFor(way) * frame.dt, radiusMeters);
			camera.update(frame.dt, radiusMeters);
			camera.keepOffPoles(radiusMeters, viewport().y);

			// A hand's speed changes every frame, and the ground ahead is looked for again whenever it does.
			constexpr double kSteadySeconds = 0.25;
			dragSpeed += (dragged / std::max(frame.dt, 1e-3) - dragSpeed) * std::min(1.0, frame.dt / kSteadySeconds);
			dragSpeed = glm::length(dragSpeed) < 1.0 ? glm::dvec2(0.0) : dragSpeed;
			viewSpeed = camera.speedFor(way) + dragSpeed;
		}

		void readKeys(const sitka::InputSnapshot& input) {
			const auto isPressed = [&](sitka::Key key) {
				return theme::key(input, key).pressed();
			};
			if (isPressed(sitka::Key::Num1)) {
				setSpeed(1.0);
			}
			if (isPressed(sitka::Key::Num2)) {
				setSpeed(3.0);
			}
			if (isPressed(sitka::Key::Num3)) {
				setSpeed(10.0);
			}
			if (isPressed(sitka::Key::Space)) {
				speed = speed > 0.0 ? 0.0 : speedBefore;
			}
			if (isPressed(sitka::Key::Home)) {
				camera.setZoom(world::kZoomLevels[world::kDefaultZoomIndex]);
			}
			if (isPressed(sitka::Key::Tab)) {
				site = (site + 1) % things.sites.size();
				goTo(things.sites[site].place);
			}
			if (isPressed(sitka::Key::L)) {
				walkers->sendRoundPole(picked);
			}
			if (isPressed(sitka::Key::B)) {
				walkers->bring(picked, geometry::globe::placeToward(ground->planet().planet(), camera.direction()));
			}
			if (isPressed(sitka::Key::R)) {
				makePlanet(radiusMeters > 0.5 * worldgen::kEarthRadiusMeters ? kRadii[1] : kRadii[0]);
			}
		}

		void setSpeed(double value) {
			speed = value;
			speedBefore = value > 0.0 ? value : speedBefore;
		}

		// ---- Drawing ----

		static void drawLine(const std::string& text) {
			constexpr float kMargin = 10.0F;
			constexpr float kHeight = 26.0F;
			const auto		bottom = static_cast<float>(viewport().y);
			cedar::Primitives::drawRect(
				{.bounds = {0.0F, bottom - kHeight, static_cast<float>(viewport().x), kHeight},
				 .style = {.fill = {0.05F, 0.06F, 0.08F, 0.8F}}}
			);
			cedar::Primitives::drawText({
				.text = text,
				.position = {kMargin, bottom - kHeight},
				.scale = 0.875F,
				.vAlign = cedar::VerticalAlign::Middle,
				.boxHeight = kHeight,
			});
		}

		void drawWalk() {
			const auto view = camera.ground(radiusMeters, glm::dvec2(viewport()));
			shown = ground->pictures().all();
			// Those made last frame may not all have gone to the graphics card.
			const auto inView = ground->pictures().inView(view);
			const auto pictures = ground->pictures().of(inView);
			missing = inView.size() -
					  static_cast<std::size_t>(std::ranges::count_if(pictures, [&](const auto& chunk) { return renderer->has(*chunk); }));
			missingFrames += missing > 0 ? 1 : 0;
			drawNew();

			// Whoever is further down the screen stands in front.
			struct Standing {
				double		 y = 0.0;
				const Thing* thing = nullptr;
				std::size_t	 who = 0;
			};
			constexpr double	  kTallestMeters = 12.0;
			std::vector<Standing> standing;
			const double		  margin = kTallestMeters * view.pixelsPerMeter();
			const auto			  add = [&](const geometry::globe::Place& place, const Thing* thing, std::size_t who) {
				   // The far side of the planet is under the near one.
				   if (glm::dot(glm::dvec3(geometry::globe::directionOf(place)), camera.direction()) <= 0.0) {
					   return;
				   }
				   const glm::dvec2 at = onScreen(view, place);
				   if (at.x > -margin && at.y > -margin && at.x < view.viewport().x + margin && at.y < view.viewport().y + margin) {
					   standing.push_back({.y = at.y, .thing = thing, .who = who});
				   }
			};
			for (const Thing& thing : things.things) {
				add(thing.place, &thing, 0);
			}
			for (std::size_t i = 0; i < walkers->all().size(); ++i) {
				add(walkers->all()[i].at.place, nullptr, i);
			}
			std::ranges::stable_sort(standing, {}, &Standing::y);

			if (things.house) {
				drawHouse(*things.house, ground->planet().planet(), view);
			}
			constexpr double kRingMeters = 0.5;
			constexpr double kRingPixels = 7.0;
			cedar::Primitives::drawCircle({
				.center = cedar::Vec2(onScreen(view, walkers->all()[picked].at.place)),
				.radius = static_cast<float>(std::max(kRingPixels, kRingMeters * view.pixelsPerMeter())),
				.style = {
					.fill = {1.0F, 1.0F, 1.0F, 0.0F}, .border = cedar::BorderStyle{.color = {1.0F, 0.85F, 0.3F, 1.0F}, .width = 1.5F}
				},
			});
			for (const Standing& one : standing) {
				if (one.thing != nullptr) {
					drawThing(*one.thing, view);
				} else {
					walkers->draw(view, one.who);
				}
			}
			drawLine(reading());
			noteTrace(view);
		}

		std::string reading() const {
			const Walker&		  walker = walkers->all()[picked];
			const glm::dvec2	  at = latitudeLongitude(walker.at.place);
			std::array<char, 320> text{};
			std::snprintf(
				text.data(),
				text.size(),
				"%s   walked %.2f m   true %.2f m   latitude %.6f   longitude %.4f   time %.0fx   radius %.1f Earth%s%s",
				walker.name.c_str(),
				walker.walkedMeters,
				walkers->trueMeters(walker),
				at.x,
				at.y,
				speed,
				radiusMeters / worldgen::kEarthRadiusMeters,
				walker.stopped.empty() ? "" : "   ",
				walker.stopped.c_str()
			);
			return text.data();
		}

		void drawNew() {
			int framebufferWidth = 0;
			int framebufferHeight = 0;
			cedar::Primitives::getViewport(framebufferWidth, framebufferHeight);
			const double running = std::chrono::duration<double>(std::chrono::steady_clock::now() - startedAt).count();
			const auto	 view = camera.ground(radiusMeters, glm::dvec2(viewport()));
			isDrawn = renderer->render(
				{.camera = view,
				 .chunks = shown,
				 .seed = 424242,
				 .seconds = stoppedSeconds.value_or(running),
				 .framebufferScale = static_cast<float>(framebufferWidth) / static_cast<float>(std::max(1, viewport().x))}
			);
		}

		static app::DevResponse refused(const std::string& why) {
			return {.status = 400, .body = "{\"error\":\"" + world_sim::jsonEscape(why) + "\"}"};
		}

		struct Given {
			const std::map<std::string, std::string>& params;

			bool				  has(const char* key) const { return params.contains(key); }
			std::optional<double> number(const char* key) const {
				const auto found = params.find(key);
				return found == params.end() ? std::nullopt : std::optional(std::strtod(found->second.c_str(), nullptr));
			}
			bool isOn(const char* key) const { return has(key) && world_sim::devFlag(params.at(key)); }

			// The place named by lat, lon, east, and south, or `from` for what isn't given.
			geometry::globe::Place place(const geometry::globe::Planet& planet, const geometry::globe::Place& from) const {
				const glm::dvec2 at = latitudeLongitude(from);
				const auto		 named =
					  has("lat") || has("lon")
							  ? geometry::globe::placeAtLatitudeLongitude(planet, number("lat").value_or(at.x), number("lon").value_or(at.y))
							  : from;
				const glm::dvec2 step{number("east").value_or(0.0), number("south").value_or(0.0)};
				return step == glm::dvec2(0.0) ? named : geometry::globe::Frame(planet, named).toPlace(step);
			}
		};

		app::DevResponse go(const Given& given) {
			if (const auto radius = given.number("radius")) {
				makePlanet(*radius);
				return {.body = R"({"status":"making the planet"})"};
			}
			const auto& planet = ground->planet().planet();
			auto		from = geometry::globe::placeToward(planet, camera.direction());
			if (const auto who = given.number("to")) {
				from = walkers->all().at(static_cast<std::size_t>(*who)).at.place;
			} else if (const auto which = given.number("site")) {
				if (*which >= static_cast<double>(things.sites.size())) {
					return refused("go: there is no such site");
				}
				from = things.sites[static_cast<std::size_t>(*which)].place;
			}
			goTo(given.place(planet, from));
			if (const auto zoom = given.number("zoom")) {
				camera.setZoom(static_cast<float>(*zoom));
			}
			camera.keepOffPoles(radiusMeters, viewport().y);
			if (const auto time = given.number("time")) {
				stoppedSeconds = *time < 0.0 ? std::nullopt : time;
			}
			missing = 1; // until the next frame has looked
			return {.body = describe()};
		}

		app::DevResponse send(const Given& given) {
			if (const auto who = given.number("who")) {
				picked = static_cast<std::size_t>(*who);
			}
			const auto place = given.place(ground->planet().planet(), walkers->all()[picked].at.place);
			if (given.isOn("bring")) {
				walkers->bring(picked, place);
			}
			if (given.isOn("lap")) {
				walkers->sendRoundPole(picked);
			} else if (!given.isOn("bring")) {
				walkers->send(picked, place);
			}
			return {.body = describe()};
		}

		// The planet with one river, past where the camera is, or none.
		WalkPlanet withRiver(double widthMeters) const {
			WalkPlanet planet = ground->planet();
			planet.water.clear();
			planet.rivers.clear();
			if (widthMeters > 0.0) {
				layRiver(planet, {.middle = geometry::globe::placeToward(planet.planet(), camera.direction()), .widthMeters = widthMeters});
			}
			return planet;
		}

		static glm::dvec2 latitudeLongitude(const geometry::globe::Place& place) {
			constexpr double kDegrees = 180.0 / std::numbers::pi;
			const glm::dvec3 at(geometry::globe::directionOf(place));
			return {std::atan2(at.z, std::hypot(at.x, at.y)) * kDegrees, std::atan2(at.y, at.x) * kDegrees};
		}

		std::string describe() const {
			if (!walkers) {
				return R"({"ready":false})";
			}
			std::array<char, 700> text{};
			const glm::dvec2	  at = latitudeLongitude(geometry::globe::placeToward(ground->planet().planet(), camera.direction()));
			const auto&			  loader = ground->keeper().loader();
			const auto			  failures = ground->failures();
			std::snprintf(
				text.data(),
				text.size(),
				R"({"ready":true,"complete":%s,"drawn":%s,"radiusMeters":%.0f,"speed":%.1f,"lat":%.9f,"lon":%.9f,"zoom":%.3f,"picked":%zu,)"
				R"("chunks":{"held":%zu,"made":%zu,"madeEver":%lld,"failed":%zu,"unmadeInView":%zu},"framesWithGroundMissing":%zu,)"
				R"("meshTriangles":%d,"colonists":[)",
				missing == 0 ? "true" : "false",
				isDrawn ? "true" : "false",
				radiusMeters,
				speed,
				at.x,
				at.y,
				static_cast<double>(camera.zoom()),
				picked,
				loader.heldCount(),
				loader.madeCount(),
				static_cast<long long>(loader.totalMade()),
				failures.size(),
				missing,
				missingFrames,
				walkers->meshTriangles()
			);
			std::string out = text.data();
			for (const Walker& walker : walkers->all()) {
				const glm::dvec2 stands = latitudeLongitude(walker.at.place);
				std::snprintf(
					text.data(),
					text.size(),
					R"(%s{"name":"%s","lat":%.9f,"lon":%.9f,"goalsLeft":%zu,"walkedMeters":%.4f,"trueMeters":%.4f,"walkedSeconds":%.3f,)"
					R"("waitedSeconds":%.4f,"nearestPoleMeters":%.3f,"furthestPoleMeters":%.3f,"stopped":"%s"})",
					out.back() == '[' ? "" : ",",
					walker.name.c_str(),
					stands.x,
					stands.y,
					walker.goals.size(),
					walker.walkedMeters,
					walkers->trueMeters(walker),
					walker.walkedSeconds,
					walker.waitedSeconds,
					walker.nearestPoleMeters,
					walker.furthestPoleMeters,
					walker.stopped.c_str()
				);
				out += text.data();
			}
			out += "],\"sites\":[";
			for (const Site& one : things.sites) {
				const glm::dvec2 lies = latitudeLongitude(one.place);
				std::snprintf(
					text.data(),
					text.size(),
					R"(%s{"name":"%s","lat":%.6f,"lon":%.6f})",
					out.back() == '[' ? "" : ",",
					one.name,
					lies.x,
					lies.y
				);
				out += text.data();
			}
			out += "],\"failures\":[";
			for (const auto& [name, why] : failures) {
				out += out.back() == '[' ? "" : ",";
				out += R"({"band":)" + std::to_string(name.band) + R"(,"number":)" + std::to_string(name.number) + R"(,"why":")" +
					   world_sim::jsonEscape(why) + R"("})";
			}
			return out + "]}";
		}

		// ---- Where everything was on the screen, frame by frame ----

		void noteTrace(const worldview::globe::GroundCamera& view) {
			if (framesToTrace == 0) {
				return;
			}
			--framesToTrace;
			std::array<char, 400> text{};
			const glm::dvec2	  at = latitudeLongitude(geometry::globe::placeToward(ground->planet().planet(), camera.direction()));
			std::snprintf(
				text.data(),
				text.size(),
				R"({"seconds":%.6f,"lat":%.9f,"lon":%.9f,"missing":%zu,"spots":[)",
				frameSeconds,
				at.x,
				at.y,
				missing
			);
			std::string out = text.data();
			const auto	add = [&](const geometry::globe::Place& place) {
				 const glm::dvec2 spot = onScreen(view, place);
				 std::snprintf(text.data(), text.size(), "%s[%.3f,%.3f]", out.back() == '[' ? "" : ",", spot.x, spot.y);
				 out += text.data();
			};
			for (const Walker& walker : walkers->all()) {
				add(walker.at.place);
			}
			constexpr std::size_t kThings = 9; // the rock at the north pole and the trees round it
			for (std::size_t i = 0; i < std::min(kThings, things.things.size()); ++i) {
				add(things.things[i].place);
			}
			trace.push_back(out + "]}");
		}

		std::string describeTrace() const {
			std::string out = std::string(R"({"running":)") + (framesToTrace > 0 ? "true" : "false") + R"(,"frames":[)";
			for (const std::string& frame : trace) {
				out += (out.back() == '[' ? "" : ",") + frame;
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
			if (!walkers || run) {
				return {.status = 409, .body = R"({"error":"walktimes: the planet is still being made, or its ground timed"})"};
			}
			timed.clear();
			timesError.clear();
			run = std::make_unique<TimedRun>();
			walkers.reset();
			setPlanet(makeWalkPlanet(radiusMeters));
			return {.body = R"({"status":"started"})"};
		}

		static glm::dvec2 viewMeters(float zoom) { return glm::dvec2(viewport()) / (WalkCamera::kPixelsPerMeter * zoom); }

		void stopTimes(const std::string& error = {}) {
			timesError = error;
			run.reset();
			today.reset();
			makePlanet(radiusMeters / worldgen::kEarthRadiusMeters);
		}

		void stepTimes() {
			const Kind& kind = kKinds[run->kind];
			if (!run->isPlaced && !placeTimes(kind)) {
				return;
			}
			ground->update();
			if (const auto failures = ground->failures(); !failures.empty()) {
				stopTimes("a chunk can't be made: " + failures.begin()->second);
				return;
			}
			if (run->spots.empty()) {
				if (today->prepare(viewport(), world::kZoomLevels.front()) &&
					ground->pictures().of(run->country).size() == run->country.size()) {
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
			shown = ground->pictures().of(run->country);
			const auto inView = ground->pictures().inView(camera.ground(radiusMeters, glm::dvec2(viewport())));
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
			const auto found = findBorder(ground->planet(), {.latitudeDegrees = 50.0, .one = kind.biome, .other = kind.biome});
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
			const auto country = camera.ground(radiusMeters, glm::dvec2(viewport()) * kCountry);
			ground->pictures().look(country, glm::dvec2(0.0));
			run->country = ground->pictures().inView(country);
			return true;
		}

		// Where to look at every zoom, once the country is made.
		void planTimes(const Kind& kind) {
			using world::globe::ChunkName;
			std::map<ChunkName, std::shared_ptr<const worldview::globe::ChunkPicture>> pictures;
			for (const auto& chunk : ground->pictures().of(run->country)) {
				pictures[chunk->name] = chunk;
			}
			const glm::dvec2   size = viewMeters(world::kZoomLevels.front()) * kCountry;
			const auto		   view = camera.ground(radiusMeters, glm::dvec2(1.0));
			const WalkPlanet&  planet = ground->planet();
			bool			   isWhole = true;
			const GroundSurvey one(size, [&](const glm::dvec2& meters) -> std::uint8_t {
				const glm::dvec3 way = view.directionAt(meters);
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
			const auto side = [](double milliseconds, const GroundShares& shares) {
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

		std::vector<app::DevServer::Registration> registrations;

		double												   radiusMeters = worldgen::kEarthRadiusMeters;
		world::grove::CanopyCover							   canopy;
		std::unique_ptr<worldview::globe::GlobeGroundRenderer> renderer;  // once the ground's textures are baked
		std::unique_ptr<worldgen::PlanetGenerator>			   generator; // while a planet is being made
		std::unique_ptr<WalkGround>							   ground;
		WalkThings											   things;
		std::unique_ptr<Walkers>							   walkers; // before the ground they hold goes
		std::size_t											   picked = 0;
		std::size_t											   site = 0;
		double												   speed = 1.0;
		double												   speedBefore = 1.0; // to go on at after a pause

		WalkCamera			camera;
		glm::dvec2			viewSpeed{0.0}; // metres a second
		glm::dvec2			dragSpeed{0.0};
		float				pendingScroll = 0.0F;
		glm::vec2			pendingDrag{0.0F};
		std::optional<Drag> drag;
		double				lastClick = -1.0; // on a colonist

		std::vector<worldview::globe::GroundPictures::Picture>	  shown;
		std::chrono::steady_clock::time_point startedAt = std::chrono::steady_clock::now();
		std::optional<double>				  stoppedSeconds;
		std::size_t							  missing = 1; // chunks in view that weren't drawn
		std::size_t							  missingFrames = 0;
		bool								  isDrawn = false;

		double					 frameSeconds = 0.0;
		std::vector<std::string> trace;
		std::size_t				 framesToTrace = 0;

		std::unique_ptr<TodaysGround> today;
		std::unique_ptr<TimedRun>	  run;
		std::vector<Timed>			  timed;
		std::string					  timesError;
	};

} // namespace

namespace world_sim::scenes {
	extern const SceneInfo Walk = {kSceneName, []() { return std::make_unique<WalkScene>(); }};
} // namespace world_sim::scenes
