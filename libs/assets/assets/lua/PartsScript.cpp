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
#include "assets/lua/LuaEngine.h"

#define SOL_ALL_SAFETIES_ON 1
#include <sol/sol.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <initializer_list>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace assets {

	namespace {

		/// Refuses a key the table's XML element has no field for, naming it: a typo must not pass silently.
		void onlyKeys(const sol::table& table, std::initializer_list<std::string_view> allowed, const char* what) {
			for (const auto& [key, value] : table) {
				const std::string name = key.is<std::string>() ? key.as<std::string>() : "(not a name)";
				if (std::find(allowed.begin(), allowed.end(), name) == allowed.end()) {
					throw std::runtime_error(std::string("unknown key '") + name + "' in " + what);
				}
			}
		}

		/// A key's number as a float. Infinity and NaN pass, for validation to name with their part; a finite number past
		/// a float's range is refused here, since narrowing it is undefined.
		float field(const sol::table& table, const char* key, std::optional<float> fallback = std::nullopt) {
			const sol::object value = table[key];
			if (value.get_type() == sol::type::lua_nil) {
				if (!fallback.has_value()) {
					throw std::runtime_error(std::string("missing number '") + key + "'");
				}
				return *fallback;
			}
			if (value.get_type() != sol::type::number) {
				throw std::runtime_error(std::string("'") + key + "' is a " + sol::type_name(value.lua_state(), value.get_type()) + ", not a number");
			}
			const double number = value.as<double>();
			if (std::isfinite(number) && std::abs(number) > static_cast<double>(std::numeric_limits<float>::max())) {
				throw std::runtime_error(std::string("'") + key + "' is past the largest number a float holds");
			}
			return static_cast<float>(number);
		}

		std::string text(const sol::table& table, const char* key) {
			const sol::optional<std::string> value = table[key];
			return value.value_or("");
		}

		AuthoredFootprint footprintFrom(const sol::table& table) {
			onlyKeys(table, {"rect", "round"}, "a footprint");
			AuthoredFootprint footprint;
			if (const sol::optional<sol::table> rect = table["rect"]; rect.has_value()) {
				onlyKeys(*rect, {"minX", "minY", "maxX", "maxY"}, "a footprint rect");
				footprint.shape = AuthoredFootprint::Shape::Rect;
				footprint.minX = field(*rect, "minX");
				footprint.minY = field(*rect, "minY");
				footprint.maxX = field(*rect, "maxX");
				footprint.maxY = field(*rect, "maxY");
				++footprint.shapeCount;
			}
			if (const sol::optional<sol::table> round = table["round"]; round.has_value()) {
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

		void appendShapes(const sol::table& table, AuthoredArea& area) {
			const sol::optional<sol::table> shapes = table["shapes"];
			if (!shapes.has_value()) {
				return;
			}
			for (const auto& [index, entry] : *shapes) {
				const sol::table shape = entry.as<sol::table>();
				onlyKeys(shape, {"around", "circle", "rect", "drawing"}, "an area shape");
				AuthoredAreaShape out;
				if (const sol::optional<sol::table> around = shape["around"]; around.has_value()) {
					onlyKeys(*around, {"distanceMeters"}, "an around shape");
					out.kind = AuthoredAreaShape::Kind::Around;
					out.distanceMeters = field(*around, "distanceMeters");
				} else if (const sol::optional<sol::table> circle = shape["circle"]; circle.has_value()) {
					onlyKeys(*circle, {"x", "y", "radius"}, "a circle shape");
					out.kind = AuthoredAreaShape::Kind::Circle;
					out.x = field(*circle, "x", 0.0F);
					out.y = field(*circle, "y", 0.0F);
					out.radius = field(*circle, "radius");
				} else {
					const sol::optional<sol::table> rect = shape["rect"];
					const sol::optional<sol::table> drawing = shape["drawing"];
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

	std::string runPartsScript(const std::filesystem::path& script, PartsAuthored& authored) {
		std::ifstream in(script, std::ios::binary);
		if (!in) {
			return "parts script " + script.string() + " does not exist";
		}
		const std::string source{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};

		sol::state lua;
		lua.open_libraries(sol::lib::base, sol::lib::math, sol::lib::string, sol::lib::table);
		LuaEngine::sandbox(lua);
		// The script has no seed of its own: every load draws the same numbers.
		LuaEngine::seedRandom(lua, 0);

		sol::table asset = lua.create_named_table("asset");
		asset.set_function("addPart", [&authored](const sol::table&, const sol::table& table) {
			onlyKeys(table, {"name", "footprint", "height", "top", "sides", "outline"}, "addPart");
			AuthoredPart part;
			part.name = text(table, "name");
			part.outline = text(table, "outline");
			if (const sol::optional<sol::table> footprint = table["footprint"]; footprint.has_value()) {
				part.footprint = footprintFrom(*footprint);
			}
			if (const sol::optional<sol::table> height = table["height"]; height.has_value()) {
				onlyKeys(*height, {"bottom", "top"}, "a height");
				part.hasHeight = true;
				part.bottom = field(*height, "bottom");
				part.top = field(*height, "top");
			}
			if (const sol::optional<sol::table> top = table["top"]; top.has_value()) {
				onlyKeys(*top, {"color", "drawing"}, "a top");
				part.topColor = text(*top, "color");
				part.topDrawing = text(*top, "drawing");
			}
			if (const sol::optional<sol::table> sides = table["sides"]; sides.has_value()) {
				onlyKeys(*sides, {"color", "drawing", "faces"}, "sides");
				part.hasSides = true;
				part.sideColor = text(*sides, "color");
				part.sidesDrawing = text(*sides, "drawing");
				if (const sol::optional<sol::table> faces = (*sides)["faces"]; faces.has_value()) {
					for (const auto& [index, entry] : *faces) {
						const sol::table face = entry.as<sol::table>();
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
		asset.set_function("place", [&authored](const sol::table&, const sol::table& table) {
			onlyKeys(table, {"part", "x", "y", "turnDegrees"}, "place");
			authored.placements.push_back(
				{.part = text(table, "part"), .x = field(table, "x", 0.0F), .y = field(table, "y", 0.0F), .turnDegrees = field(table, "turnDegrees", 0.0F)}
			);
		});
		asset.set_function("addUseArea", [&authored](const sol::table&, const sol::table& table) {
			onlyKeys(table, {"name", "shapes"}, "addUseArea");
			AuthoredArea area;
			area.name = text(table, "name");
			appendShapes(table, area);
			if (!authored.useAreas.has_value()) {
				authored.useAreas.emplace();
			}
			authored.useAreas->push_back(std::move(area));
		});
		asset.set_function("addClearance", [&authored](const sol::table&, const sol::table& table) {
			onlyKeys(table, {"marginMeters", "shapes"}, "addClearance");
			AuthoredArea& clearance = authored.clearance.has_value() ? *authored.clearance : authored.clearance.emplace();
			if (const float margin = field(table, "marginMeters", 0.0F); margin != 0.0F) {
				clearance.shapes.push_back({.kind = AuthoredAreaShape::Kind::Margin, .distanceMeters = margin});
			}
			appendShapes(table, clearance);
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

		const sol::protected_function_result result = lua.safe_script(source, sol::script_pass_on_error, script.string());
		if (!result.valid()) {
			const sol::error failure = result;
			return failure.what();
		}
		return {};
	}

} // namespace assets
