// A parts def's <partsScript> (rotatable-placed-items.md, section 4.5): runs once at load on what the XML wrote,
// before validation, and may add parts, placements, and area shapes and change a part's footprint or heights.
// What it writes passes the same checks as the XML. Tables take the XML's fields as keys:
//   asset:addPart{ name = "leg", footprint = { rect = { minX = .., minY = .., maxX = .., maxY = .. } },
//                  height = { bottom = 0, top = 0.4 }, top = { color = "#9A6A3F" },
//                  sides = { color = "#9A6A3F", drawing = "x.svg", faces = { { side = "left right", drawing = "end.svg" } } } }
//   asset:place{ part = "leg", x = 0.2, y = 0.2, turnDegrees = 0 }
//   asset:addUseArea{ name = "front", shapes = { { rect = {..} }, { circle = {..} }, { around = { distanceMeters = .. } },
//                     { drawing = { file = .., minX = .., .. } } } }
//   asset:addClearance{ marginMeters = 0.2, shapes = {..} }
//   asset:setFootprint("leg", { round = { x = 0, y = 0, radius = 0.05, sides = 8 } })
//   asset:setHeight("leg", { bottom = 0, top = 0.5 })
// It never draws (drawings are files) and takes no parameters. math.random is seeded the same on every load.

#include "assets/PartsAsset.h"
#include "assets/lua/LuaTables.h"
#include "assets/lua/ScriptState.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace assets {

	namespace {

		using luatables::field;
		using luatables::onlyKeys;
		using luatables::plainTable;
		using luatables::tableField;
		using luatables::text;

		/// What a script has written, against a limit no item comes near: what it writes is C++ memory, so its own budget
		/// doesn't hold it.
		struct Written {
			static constexpr size_t kMost = 10'000;
			size_t					count = 0;

			void add() {
				if (++count > kMost) {
					throw std::runtime_error("the script wrote more than " + std::to_string(kMost) + " parts, placements, areas, shapes, and faces");
				}
			}
		};

		AuthoredFootprint footprintFrom(const sol::table& table) {
			onlyKeys(table, {"rect", "round"}, "a footprint");
			AuthoredFootprint footprint;
			if (const std::optional<sol::table> rect = tableField(table, "rect"); rect.has_value()) {
				onlyKeys(*rect, {"minX", "minY", "maxX", "maxY"}, "a footprint rect");
				footprint.shape = AuthoredFootprint::Shape::Rect;
				footprint.minX = field(*rect, "minX");
				footprint.minY = field(*rect, "minY");
				footprint.maxX = field(*rect, "maxX");
				footprint.maxY = field(*rect, "maxY");
				++footprint.shapeCount;
			}
			if (const std::optional<sol::table> round = tableField(table, "round"); round.has_value()) {
				onlyKeys(*round, {"x", "y", "radius", "sides"}, "a footprint round");
				footprint.shape = AuthoredFootprint::Shape::Round;
				footprint.x = field(*round, "x", 0.0F);
				footprint.y = field(*round, "y", 0.0F);
				footprint.radius = field(*round, "radius");
				footprint.sides = field(*round, "sides");
				++footprint.shapeCount;
			}
			return footprint;
		}

		void appendShapes(const sol::table& table, AuthoredArea& area, Written& written) {
			const std::optional<sol::table> shapes = tableField(table, "shapes");
			if (!shapes.has_value()) {
				return;
			}
			for (const auto& [index, entry] : *shapes) {
				written.add();
				const sol::table shape = plainTable(entry, "an area shape");
				onlyKeys(shape, {"around", "circle", "rect", "drawing"}, "an area shape");
				AuthoredAreaShape out;
				if (const std::optional<sol::table> around = tableField(shape, "around"); around.has_value()) {
					onlyKeys(*around, {"distanceMeters"}, "an around shape");
					out.kind = AuthoredAreaShape::Kind::Around;
					out.distanceMeters = field(*around, "distanceMeters");
				} else if (const std::optional<sol::table> circle = tableField(shape, "circle"); circle.has_value()) {
					onlyKeys(*circle, {"x", "y", "radius"}, "a circle shape");
					out.kind = AuthoredAreaShape::Kind::Circle;
					out.x = field(*circle, "x", 0.0F);
					out.y = field(*circle, "y", 0.0F);
					out.radius = field(*circle, "radius");
				} else {
					const std::optional<sol::table> rect = tableField(shape, "rect");
					const std::optional<sol::table> drawing = tableField(shape, "drawing");
					if (!rect.has_value() && !drawing.has_value()) {
						throw std::runtime_error("an area shape is one of around, circle, rect, or drawing");
					}
					const sol::table bounds = rect.has_value() ? *rect : *drawing;
					if (rect.has_value()) {
						onlyKeys(bounds, {"minX", "minY", "maxX", "maxY"}, "a rect shape");
					} else {
						onlyKeys(bounds, {"file", "minX", "minY", "maxX", "maxY"}, "a drawing shape");
					}
					out.kind = rect.has_value() ? AuthoredAreaShape::Kind::Rect : AuthoredAreaShape::Kind::Drawing;
					out.minX = field(bounds, "minX");
					out.minY = field(bounds, "minY");
					out.maxX = field(bounds, "maxX");
					out.maxY = field(bounds, "maxY");
					out.file = text(bounds, "file");
				}
				area.shapes.push_back(std::move(out));
			}
		}

		AuthoredPart& partNamed(PartsAuthored& authored, const std::string& name) {
			for (AuthoredPart& part : authored.parts) {
				if (part.name == name) {
					return part;
				}
			}
			throw std::runtime_error("no part named '" + name + "'");
		}

	} // namespace

	std::optional<std::string> runPartsScript(const std::filesystem::path& script, PartsAuthored& authored) {
		std::ifstream in(script, std::ios::binary);
		if (!in) {
			return "parts script " + script.string() + " does not exist";
		}
		const std::string source{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};

		ScriptState state;
		sol::state& lua = state.lua();
		// The script has no seed of its own: every load draws the same numbers.
		state.seedRandom(0);

		Written	   written;
		sol::table asset = lua.create_named_table("asset");
		asset.set_function("addPart", [&authored, &written](const sol::table&, const sol::table& table) {
			onlyKeys(table, {"name", "footprint", "height", "top", "sides", "outline"}, "addPart");
			written.add();
			AuthoredPart part;
			part.name = text(table, "name");
			part.outline = text(table, "outline");
			if (const std::optional<sol::table> footprint = tableField(table, "footprint"); footprint.has_value()) {
				part.footprint = footprintFrom(*footprint);
			}
			if (const std::optional<sol::table> height = tableField(table, "height"); height.has_value()) {
				onlyKeys(*height, {"bottom", "top"}, "a height");
				part.hasHeight = true;
				part.bottom = field(*height, "bottom");
				part.top = field(*height, "top");
			}
			if (const std::optional<sol::table> top = tableField(table, "top"); top.has_value()) {
				onlyKeys(*top, {"color", "drawing"}, "a top");
				part.topColor = text(*top, "color");
				part.topDrawing = text(*top, "drawing");
			}
			if (const std::optional<sol::table> sides = tableField(table, "sides"); sides.has_value()) {
				onlyKeys(*sides, {"color", "drawing", "faces"}, "sides");
				part.hasSides = true;
				part.sideColor = text(*sides, "color");
				part.sidesDrawing = text(*sides, "drawing");
				if (const std::optional<sol::table> faces = tableField(*sides, "faces"); faces.has_value()) {
					for (const auto& [index, entry] : *faces) {
						written.add();
						const sol::table face = plainTable(entry, "a face");
						onlyKeys(face, {"side", "drawing"}, "a face");
						std::istringstream names(text(face, "side"));
						AuthoredFace	   out{.sides = {}, .drawing = text(face, "drawing")};
						for (std::string name; names >> name;) {
							out.sides.push_back(name);
						}
						part.faces.push_back(std::move(out));
					}
				}
			}
			authored.parts.push_back(std::move(part));
		});
		asset.set_function("place", [&authored, &written](const sol::table&, const sol::table& table) {
			onlyKeys(table, {"part", "x", "y", "turnDegrees"}, "place");
			written.add();
			authored.placements.push_back(
				{.part = text(table, "part"), .x = field(table, "x", 0.0F), .y = field(table, "y", 0.0F), .turnDegrees = field(table, "turnDegrees", 0.0F)}
			);
		});
		asset.set_function("addUseArea", [&authored, &written](const sol::table&, const sol::table& table) {
			onlyKeys(table, {"name", "shapes"}, "addUseArea");
			written.add();
			AuthoredArea area;
			area.name = text(table, "name");
			appendShapes(table, area, written);
			if (!authored.useAreas.has_value()) {
				authored.useAreas.emplace();
			}
			authored.useAreas->push_back(std::move(area));
		});
		asset.set_function("addClearance", [&authored, &written](const sol::table&, const sol::table& table) {
			onlyKeys(table, {"marginMeters", "shapes"}, "addClearance");
			AuthoredArea& clearance = authored.clearance.has_value() ? *authored.clearance : authored.clearance.emplace();
			if (const float margin = field(table, "marginMeters", 0.0F); margin != 0.0F) {
				written.add();
				clearance.shapes.push_back({.kind = AuthoredAreaShape::Kind::Margin, .distanceMeters = margin});
			}
			appendShapes(table, clearance, written);
		});
		asset.set_function("setFootprint", [&authored](const sol::table&, const std::string& name, const sol::table& table) {
			partNamed(authored, name).footprint = footprintFrom(table);
		});
		asset.set_function("setHeight", [&authored](const sol::table&, const std::string& name, const sol::table& table) {
			onlyKeys(table, {"bottom", "top"}, "setHeight");
			AuthoredPart& part = partNamed(authored, name);
			part.hasHeight = true;
			part.bottom = field(table, "bottom");
			part.top = field(table, "top");
		});

		const ScriptState::Run run(state);
		return state.run(source, script.string());
	}

} // namespace assets
