// Construction Registry Implementation
// Loads materials.xml, constraints.xml, and snapping.xml via pugixml.

#include "assets/ConstructionRegistry.h"

#include "assets/ConfigNumber.h"
#include "assets/ConfigValidator.h"

#include <cedar/utils/Log.h>

#include <pugixml.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace assets {

	// ---------------------------------------------------------------------------
	// Singleton
	// ---------------------------------------------------------------------------

	ConstructionRegistry& ConstructionRegistry::Get() {
		static ConstructionRegistry instance;
		return instance;
	}

	// ---------------------------------------------------------------------------
	// Helpers
	// ---------------------------------------------------------------------------

	int64_t ConstructionRegistry::toMm(float meters) {
		return static_cast<int64_t>(std::llround(static_cast<double>(meters) * 1000.0));
	}

	PatternColor ConstructionRegistry::parseColor(const std::string& hex) {
		// Accepts "#RRGGBBAA" (9 chars). Silently returns opaque black on bad input.
		PatternColor c;
		if (hex.size() != 9 || hex[0] != '#') {
			LOG_WARNING(Engine, "Construction: bad color format '%s' (expected #RRGGBBAA)", hex.c_str());
			return c;
		}

		auto parseHexByte = [](const char* s) -> uint8_t {
			char buf[3] = {s[0], s[1], '\0'};
			return static_cast<uint8_t>(std::strtoul(buf, nullptr, 16));
		};

		c.r = parseHexByte(hex.c_str() + 1);
		c.g = parseHexByte(hex.c_str() + 3);
		c.b = parseHexByte(hex.c_str() + 5);
		c.a = parseHexByte(hex.c_str() + 7);
		return c;
	}

	StyleColor ConstructionRegistry::parseStyleColor(const std::string& hex) {
		const PatternColor c = parseColor(hex);
		return StyleColor{c.r / 255.0F, c.g / 255.0F, c.b / 255.0F, c.a / 255.0F};
	}

	namespace {

		// An absent element keeps the fallback. A present element naming no listed
		// value keeps it too, but records an error for ConfigValidator to reject, so a
		// typo can't silently pick a mode.
		template <typename Enum>
		Enum parseEnum(
			pugi::xml_node				   parent,
			const char*					   tag,
			Enum						   fallback,
			std::vector<ConfigParseError>& errors,
			std::type_identity_t<std::initializer_list<std::pair<const char*, Enum>>> table
		) {
			const pugi::xml_node node = parent.child(tag);
			if (!node) {
				return fallback;
			}
			const std::string text = node.text().as_string();
			for (const auto& [name, value] : table) {
				if (text == name) {
					return value;
				}
			}
			std::string accepted;
			for (const auto& entry : table) {
				accepted += (accepted.empty() ? "" : ", ") + std::string(entry.first);
			}
			errors.push_back({std::string(tag) + " has unknown value '" + text + "'", "Set <" + std::string(tag) + "> to one of: " + accepted});
			return fallback;
		}

	} // namespace

	// ---------------------------------------------------------------------------
	// Load entry points
	// ---------------------------------------------------------------------------

	bool ConstructionRegistry::load(const std::string& folderPath) {
		namespace fs = std::filesystem;

		if (!fs::exists(folderPath)) {
			LOG_ERROR(Engine, "Construction config folder not found: %s", folderPath.c_str());
			return false;
		}

		bool ok = true;
		ok = loadMaterials((fs::path(folderPath) / "materials.xml").string()) && ok;
		ok = loadConstraints((fs::path(folderPath) / "constraints.xml").string()) && ok;
		ok = loadSnapping((fs::path(folderPath) / "snapping.xml").string()) && ok;
		// A rendering problem keeps the running style and is reported by validateConstruction.
		loadRendering((fs::path(folderPath) / "rendering.xml").string());
		return ok;
	}

	bool ConstructionRegistry::loadMaterials(const std::string& xmlPath) {
		pugi::xml_document	   doc;
		pugi::xml_parse_result result = doc.load_file(xmlPath.c_str());

		if (!result) {
			LOG_ERROR(Engine, "Failed to load construction materials XML: %s - %s", xmlPath.c_str(), result.description());
			return false;
		}

		pugi::xml_node root = doc.child("ConstructionMaterials");
		if (!root) {
			LOG_ERROR(Engine, "No ConstructionMaterials root element in: %s", xmlPath.c_str());
			return false;
		}

		// Foundation materials
		pugi::xml_node foundationNode = root.child("Foundation");
		if (!foundationNode) {
			LOG_ERROR(Engine, "No Foundation element in construction materials: %s", xmlPath.c_str());
			return false;
		}

		size_t loaded = 0;
		for (pugi::xml_node matNode : foundationNode.children("Material")) {
			MaterialDef mat;

			mat.name = matNode.attribute("name").as_string();
			if (mat.name.empty()) {
				LOG_WARNING(Engine, "Construction material missing name attribute, skipping");
				continue;
			}

			mat.costRatePerSquareMeter = matNode.child("costRatePerSquareMeter").text().as_float(0.0F);
			mat.workRatePerSquareMeter = matNode.child("workRatePerSquareMeter").text().as_float(0.0F);
			mat.hp = matNode.child("hp").text().as_float(0.0F);
			mat.flammability = matNode.child("flammability").text().as_float(0.0F);
			mat.beauty = matNode.child("beauty").text().as_float(0.0F);
			mat.speedModifier = matNode.child("speedModifier").text().as_float(1.0F);

			auto [it, inserted] = materials.emplace(mat.name, std::move(mat));
			if (!inserted) {
				LOG_WARNING(Engine, "Duplicate construction material '%s' ignored", it->first.c_str());
				continue;
			}
			++loaded;
		}

		// Wall materials — thickness presets merged into the same MaterialDef.
		// A wall material reuses the per-area cost/work/hp/flammability from its
		// MaterialDef (walls compute work from length×thickness×material), with each
		// preset's multipliers scaling the base rates. A Wall <Material> whose name
		// already appears in the Foundation map has its presets appended; a new name
		// creates a fresh entry with zeroed foundation fields.
		pugi::xml_node wallNode = root.child("Wall");
		if (wallNode) {
			for (pugi::xml_node matNode : wallNode.children("Material")) {
				std::string matName = matNode.attribute("name").as_string();
				if (matName.empty()) {
					LOG_WARNING(Engine, "Wall material missing name attribute, skipping");
					continue;
				}

				// Merge into existing foundation entry or create a new one.
				MaterialDef& mat = materials[matName];
				if (mat.name.empty()) {
					mat.name = matName;
					// Parse per-area rates in case this material has no Foundation block.
					mat.costRatePerSquareMeter = matNode.child("costRatePerSquareMeter").text().as_float(0.0F);
					mat.workRatePerSquareMeter = matNode.child("workRatePerSquareMeter").text().as_float(0.0F);
					mat.hp = matNode.child("hp").text().as_float(0.0F);
					mat.flammability = matNode.child("flammability").text().as_float(0.0F);
					mat.beauty = matNode.child("beauty").text().as_float(0.0F);
					mat.speedModifier = matNode.child("speedModifier").text().as_float(1.0F);
					++loaded;
				}

				// Parse <Preset> children.
				for (pugi::xml_node presetNode : matNode.children("Preset")) {
					ThicknessPreset preset;
					preset.name = presetNode.attribute("name").as_string();
					preset.material = matName;
					if (preset.name.empty()) {
						LOG_WARNING(Engine, "Wall preset for '%s' missing name attribute, skipping", matName.c_str());
						continue;
					}

					preset.thicknessMeters = presetNode.child("thicknessMeters").text().as_float(0.0F);
					preset.thicknessMm = toMm(preset.thicknessMeters);
					preset.halfThicknessMm = preset.thicknessMm / 2;
					preset.costMultiplier = presetNode.child("costMultiplier").text().as_float(1.0F);
					preset.workMultiplier = presetNode.child("workMultiplier").text().as_float(1.0F);
					preset.hpMultiplier = presetNode.child("hpMultiplier").text().as_float(1.0F);
					preset.insulation = presetNode.child("insulation").text().as_float(0.0F);

					mat.wallThicknesses.push_back(std::move(preset));
				}

				LOG_DEBUG(Engine, "Loaded %zu wall presets for material '%s'", mat.wallThicknesses.size(), matName.c_str());
			}
		}

		// Opening types — doors/windows carved into walls. Loaded from the same
		// materials.xml (parallel to <Foundation> and <Wall>) so loadFromFolder is
		// unchanged. Cost/work are constants per type, not area-derived. material is a
		// config name validated by ConfigValidator against the materials map above.
		pugi::xml_node openingNode = root.child("Opening");
		if (openingNode) {
			// Door and window thickness presets, kept in file order. ConfigValidator checks their names,
			// range, and order, and that defaultThickness names one.
			openingDefaultThickness = openingNode.attribute("defaultThickness").as_string();
			for (pugi::xml_node thicknessNode : openingNode.children("Thickness")) {
				OpeningThickness thickness;
				thickness.name = thicknessNode.attribute("name").as_string();
				if (thickness.name.empty()) {
					LOG_WARNING(Engine, "Opening thickness missing name attribute, skipping");
					continue;
				}
				thickness.thicknessMeters = thicknessNode.child("thicknessMeters").text().as_float(0.0F);
				thickness.thicknessMm = toMm(thickness.thicknessMeters);
				thickness.halfThicknessMm = thickness.thicknessMm / 2;
				openingThicknessList.push_back(std::move(thickness));
			}

			for (pugi::xml_node typeNode : openingNode.children("Type")) {
				OpeningTypeDef type;
				type.name = typeNode.attribute("name").as_string();
				if (type.name.empty()) {
					LOG_WARNING(Engine, "Opening type missing name attribute, skipping");
					continue;
				}

				type.material = typeNode.child("material").text().as_string();
				type.widthMeters = typeNode.child("widthMeters").text().as_float(0.0F);
				type.widthMm = toMm(type.widthMeters);
				type.pathable = typeNode.child("pathable").text().as_bool(false);
				type.transparentToSight = typeNode.child("transparentToSight").text().as_bool(false);
				type.costItems = typeNode.child("costItems").text().as_float(0.0F);
				type.workUnits = typeNode.child("workUnits").text().as_float(0.0F);
				type.statesSill = !typeNode.child("sillMeters").empty();
				type.statesHead = !typeNode.child("headMeters").empty();
				type.sillMeters = typeNode.child("sillMeters").text().as_float(0.0F);
				type.headMeters = typeNode.child("headMeters").text().as_float(0.0F);
				type.sillMm = toMm(type.sillMeters);
				type.headMm = toMm(type.headMeters);

				openingTypeList.push_back(std::move(type));
			}
			LOG_DEBUG(Engine, "Loaded %zu opening types", openingTypeList.size());
		}

		hasMaterials = (loaded > 0);
		// Each material's look, one block a structure kind. A problem keeps the patterns out and is reported by
		// validateConstruction.
		loadPatterns(xmlPath);
		LOG_INFO(Engine, "Loaded %zu construction materials from %s", loaded, xmlPath.c_str());
		return hasMaterials;
	}

	PatternsRead ConstructionRegistry::readPatterns(const std::string& xmlPath) {
		PatternsRead	   read;
		pugi::xml_document doc;
		if (const pugi::xml_parse_result result = doc.load_file(xmlPath.c_str()); !result) {
			read.problems.push_back({.message = std::string("materials.xml could not be read: ") + result.description(), .context = xmlPath});
			return read;
		}
		const pugi::xml_node root = doc.child("ConstructionMaterials");
		if (!root) {
			read.problems.push_back({.message = "materials.xml has no <ConstructionMaterials> root element", .context = xmlPath});
			return read;
		}

		const auto patternsOf = [&read](const std::string& name) -> MaterialPatterns& {
			for (MaterialPatterns& entry : read.materials) {
				if (entry.name == name) {
					return entry;
				}
			}
			read.materials.push_back({.name = name});
			return read.materials.back();
		};
		const auto wellFormedColor = [](const std::string& hex) {
			return hex.size() == 9 && hex[0] == '#' && hex.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos;
		};
		// One <pattern> block: `label` is how its keys are named, "Wood floor".
		const auto readPattern = [&](pugi::xml_node materialNode, const std::string& label, PatternDef& pattern) {
			const pugi::xml_node node = materialNode.child("pattern");
			const auto			 record = [&](const char* key, std::string value) { read.values.emplace_back(label + " " + key, std::move(value)); };
			const auto			 refuse = [&](const char* key, const std::string& expected, const std::string& got) {
				  read.problems.push_back({.message = label + " " + key + " must be " + expected + ", got '" + got + "'", .context = ""});
			};
			const auto color = [&](const char* key, const std::string& hex) {
				if (!wellFormedColor(hex)) {
					refuse(key, "a colour, #RRGGBBAA", hex);
					return PatternColor{};
				}
				return ConstructionRegistry::parseColor(hex);
			};
			const auto number = [&](const char* key) {
				const std::string			text = node.child(key).text().as_string();
				const std::optional<float> value = parseConfigNumber(text);
				record(key, text);
				if (!value.has_value()) {
					refuse(key, "a number", text);
					return 0.0F;
				}
				return *value;
			};

			pattern.emitter = node.child("emitter").text().as_string();
			record("emitter", pattern.emitter);

			// A seed is optional and 0 without one.
			if (const pugi::xml_node seedNode = node.child("seed")) {
				const std::string text = seedNode.text().as_string();
				const bool		  digits = !text.empty() && text.size() <= 10 && text.find_first_not_of("0123456789") == std::string::npos;
				const std::uint64_t value = digits ? std::strtoull(text.c_str(), nullptr, 10) : 0;
				if (!digits || value > std::numeric_limits<std::uint32_t>::max()) {
					refuse("seed", "a whole number from 0 to 4294967295", text);
				} else {
					pattern.seed = static_cast<std::uint32_t>(value);
				}
				record("seed", text);
			}

			std::string palette;
			for (const pugi::xml_node colorNode : node.child("palette").children("color")) {
				const std::string hex = colorNode.text().as_string();
				pattern.palette.push_back(color("palette", hex));
				palette += (palette.empty() ? "" : " ") + hex;
			}
			record("palette", palette);

			if (pattern.emitter == kFloorboardsEmitter) {
				FloorboardsLook	  boards;
				const std::string jointColor = node.child("jointColor").text().as_string();
				record("jointColor", jointColor);
				boards.jointColor = color("jointColor", jointColor);
				boards.boardWidthMeters = number("boardWidthMeters");
				boards.boardLengthMeters = number("boardLengthMeters");
				boards.jointWidthMeters = number("jointWidthMeters");
				boards.rowStaggerFraction = number("rowStaggerFraction");
				boards.rowJitterFraction = number("rowJitterFraction");
				boards.boardWidthMm = toMm(boards.boardWidthMeters);
				boards.boardLengthMm = toMm(boards.boardLengthMeters);
				pattern.floorboards = boards;
			}
		};

		for (const pugi::xml_node materialNode : root.child("Foundation").children("Material")) {
			const std::string name = materialNode.attribute("name").as_string();
			if (name.empty()) {
				continue; // loadMaterials skips it too
			}
			MaterialPatterns& entry = patternsOf(name);
			if (entry.hasFloor) {
				continue; // a duplicate, which loadMaterials ignores
			}
			entry.hasFloor = true;
			readPattern(materialNode, name + " floor", entry.floor);
		}
		for (const pugi::xml_node materialNode : root.child("Wall").children("Material")) {
			const std::string name = materialNode.attribute("name").as_string();
			if (name.empty()) {
				continue;
			}
			MaterialPatterns& entry = patternsOf(name);
			if (entry.hasWall) {
				continue;
			}
			entry.hasWall = true;
			readPattern(materialNode, name + " wall", entry.wall);
		}
		return read;
	}

	PatternsLoad ConstructionRegistry::loadPatterns(const std::string& xmlPath) {
		PatternsRead read = readPatterns(xmlPath);
		PatternsLoad load;
		load.problems = std::move(read.problems);
		for (const ValidationError& error : ConfigValidator::validatePatterns(read)) {
			load.problems.push_back({.message = error.message, .context = error.context});
		}
		patternErrors = load.problems;
		if (!load.applied()) {
			LOG_ERROR(Engine, "Construction material patterns in %s have %zu problem(s); the running patterns stay", xmlPath.c_str(), load.problems.size());
			return load;
		}
		const auto valueIn = [](const std::vector<std::pair<std::string, std::string>>& values, const std::string& key) -> const std::string* {
			for (const auto& [name, value] : values) {
				if (name == key) {
					return &value;
				}
			}
			return nullptr;
		};
		for (const auto& [key, value] : read.values) {
			const std::string* running = valueIn(patternValues, key);
			if (running == nullptr || *running != value) {
				load.changed.push_back(key);
			}
		}
		for (const auto& [key, value] : patternValues) {
			if (valueIn(read.values, key) == nullptr) {
				load.changed.push_back(key);
			}
		}
		// The patterns of the materials the game runs: a material the file has gained since is a new game's.
		for (MaterialPatterns& entry : read.materials) {
			const auto found = materials.find(entry.name);
			if (found != materials.end()) {
				found->second.floorPattern = std::move(entry.floor);
				found->second.wallPattern = std::move(entry.wall);
			}
		}
		// A key is "<material> floor <key>" or "<material> wall <key>": each kind moves its own readers' revision.
		const auto changedKind = [&load](std::string_view kind) {
			return std::any_of(load.changed.begin(), load.changed.end(), [kind](const std::string& key) {
				const std::size_t last = key.rfind(' ');
				const std::size_t before = last == std::string::npos || last == 0 ? std::string::npos : key.rfind(' ', last - 1);
				return before != std::string::npos && std::string_view(key).substr(before + 1, last - before - 1) == kind;
			});
		};
		if (changedKind("floor")) {
			++floorPatternRevisionNumber;
		}
		if (changedKind("wall")) {
			++renderingRevisionNumber;
		}
		patternValues = std::move(read.values);
		return load;
	}

	bool ConstructionRegistry::loadConstraints(const std::string& xmlPath) {
		pugi::xml_document	   doc;
		pugi::xml_parse_result result = doc.load_file(xmlPath.c_str());

		if (!result) {
			LOG_ERROR(Engine, "Failed to load construction constraints XML: %s - %s", xmlPath.c_str(), result.description());
			return false;
		}

		pugi::xml_node root = doc.child("ConstructionConstraints");
		if (!root) {
			LOG_ERROR(Engine, "No ConstructionConstraints root element in: %s", xmlPath.c_str());
			return false;
		}

		ConstraintConfig cfg;

		cfg.pathingClearanceMeters = root.child("pathingClearanceMeters").text().as_float(0.7F);
		cfg.pathingClearanceMm = toMm(cfg.pathingClearanceMeters);

		cfg.minCornerAngleDegrees = root.child("minCornerAngleDegrees").text().as_float(30.0F);

		cfg.minVertexSpacingMeters = root.child("minVertexSpacingMeters").text().as_float(0.5F);
		cfg.minVertexSpacingMm = toMm(cfg.minVertexSpacingMeters);

		cfg.segmentClearanceMeters = root.child("segmentClearanceMeters").text().as_float(1.0F);
		cfg.segmentClearanceMm = toMm(cfg.segmentClearanceMeters);

		cfg.minAreaSquareMeters = root.child("minAreaSquareMeters").text().as_float(4.0F);
		cfg.maxAreaSquareMeters = root.child("maxAreaSquareMeters").text().as_float(2500.0F);

		cfg.maxPoints = root.child("maxPoints").text().as_int(32);

		cfg.openingMarginMeters = root.child("openingMarginMeters").text().as_float(0.3F);
		cfg.openingMarginMm = toMm(cfg.openingMarginMeters);

		cfg.refundPercent = root.child("refundPercent").text().as_float(50.0F);

		cfg.builderCapBase = root.child("builderCapBase").text().as_int(1);
		cfg.builderCapPerSquareMeter = root.child("builderCapPerSquareMeter").text().as_float(0.1F);
		cfg.builderSpotMinSpacingMeters = root.child("builderSpotMinSpacingMeters").text().as_float(1.0F);

		// Wall constraints
		cfg.minSegmentLengthMeters = root.child("minSegmentLengthMeters").text().as_float(0.5F);
		cfg.minSegmentLengthMm = toMm(cfg.minSegmentLengthMeters);

		cfg.minWallJunctionAngleDegrees = root.child("minWallJunctionAngleDegrees").text().as_float(30.0F);

		cfg.minParallelClearanceMeters = root.child("minParallelClearanceMeters").text().as_float(0.8F);
		cfg.minParallelClearanceMm = toMm(cfg.minParallelClearanceMeters);

		cfg.wallHeightMeters = root.child("wallHeightMeters").text().as_float(2.5F);
		cfg.wallHeightMm = toMm(cfg.wallHeightMeters);

		cfg.foundationHeightMeters = root.child("foundationHeightMeters").text().as_float(0.15F);

		cfg.floorDirectionToleranceMeters = root.child("floorDirectionToleranceMeters").text().as_float(0.25F);
		cfg.floorDirectionToleranceMm = toMm(cfg.floorDirectionToleranceMeters);
		cfg.floorDirectionMinimumRunMeters = root.child("floorDirectionMinimumRunMeters").text().as_float(1.8F);
		cfg.floorDirectionMinimumRunMm = toMm(cfg.floorDirectionMinimumRunMeters);

		constraintConfig = cfg;
		hasConstraints = true;

		LOG_INFO(Engine, "Loaded construction constraints from %s", xmlPath.c_str());
		return true;
	}

	bool ConstructionRegistry::loadSnapping(const std::string& xmlPath) {
		pugi::xml_document	   doc;
		pugi::xml_parse_result result = doc.load_file(xmlPath.c_str());

		if (!result) {
			LOG_ERROR(Engine, "Failed to load construction snapping XML: %s - %s", xmlPath.c_str(), result.description());
			return false;
		}

		pugi::xml_node root = doc.child("ConstructionSnapping");
		if (!root) {
			LOG_ERROR(Engine, "No ConstructionSnapping root element in: %s", xmlPath.c_str());
			return false;
		}

		SnappingConfig cfg;
		snappingErrors.clear();

		cfg.angleIncrementDegrees = root.child("angleIncrementDegrees").text().as_float(15.0F);

		const auto number = [&root](const char* tag, float fallback) { return root.child(tag).text().as_float(fallback); };
		const auto count = [&root](const char* tag, int fallback) { return root.child(tag).text().as_int(fallback); };
		const auto flag = [&root](const char* tag, bool fallback) { return root.child(tag).text().as_bool(fallback); };

		cfg.vertexSnapRadiusPx = number("vertexSnapRadiusPx", cfg.vertexSnapRadiusPx);
		cfg.edgeSnapRadiusPx = number("edgeSnapRadiusPx", cfg.edgeSnapRadiusPx);
		cfg.itemAlignRangeMeters = number("itemAlignRangeMeters", cfg.itemAlignRangeMeters);
		cfg.originCloseRadiusPx = number("originCloseRadiusPx", cfg.originCloseRadiusPx);
		cfg.guideTolerancePx = number("guideTolerancePx", cfg.guideTolerancePx);
		cfg.guideCrossingRadiusPx = number("guideCrossingRadiusPx", cfg.guideCrossingRadiusPx);
		cfg.commonLengthCatchPx = number("commonLengthCatchPx", cfg.commonLengthCatchPx);
		cfg.guideRangeMeters = number("guideRangeMeters", cfg.guideRangeMeters);
		cfg.guideDirectionToleranceDegrees = number("guideDirectionToleranceDegrees", cfg.guideDirectionToleranceDegrees);
		cfg.nearbyGuideDirectionLimit = count("nearbyGuideDirectionLimit", cfg.nearbyGuideDirectionLimit);
		cfg.guideCornerLimit = count("guideCornerLimit", cfg.guideCornerLimit);

		cfg.tieAngleWindowToStep = flag("tieAngleWindowToStep", cfg.tieAngleWindowToStep);
		cfg.guideAngleWindowDegrees = number("guideAngleWindowDegrees", cfg.guideAngleWindowDegrees);
		cfg.tieCrossingAngleToStep = flag("tieCrossingAngleToStep", cfg.tieCrossingAngleToStep);
		cfg.guideCrossingMinAngleDegrees = number("guideCrossingMinAngleDegrees", cfg.guideCrossingMinAngleDegrees);

		cfg.priorityRule = parseEnum(root, "priorityRule", cfg.priorityRule, snappingErrors,
									 {{"sourceFirst", GuidePriorityRule::SourceFirst}, {"closest", GuidePriorityRule::Closest}});

		cfg.commonLengthSourceBuildings = flag("commonLengthSourceBuildings", cfg.commonLengthSourceBuildings);
		cfg.commonLengthSourceShape = flag("commonLengthSourceShape", cfg.commonLengthSourceShape);
		cfg.commonLengthRangeMeters = number("commonLengthRangeMeters", cfg.commonLengthRangeMeters);
		cfg.commonLengthAllBuildings = flag("commonLengthAllBuildings", cfg.commonLengthAllBuildings);
		cfg.commonLengthMergeMeters = number("commonLengthMergeMeters", cfg.commonLengthMergeMeters);
		cfg.commonLengthMaxCount = count("commonLengthMaxCount", cfg.commonLengthMaxCount);
		cfg.commonLengthMinimumMeters = number("commonLengthMinimumMeters", cfg.commonLengthMinimumMeters);
		cfg.commonLengthAfterRawCursor = flag("commonLengthAfterRawCursor", cfg.commonLengthAfterRawCursor);
		cfg.commonLengthBeatsCrossing = flag("commonLengthBeatsCrossing", cfg.commonLengthBeatsCrossing);
		cfg.commonLengthWallsReadInsetFoundation =
			flag("commonLengthWallsReadInsetFoundation", cfg.commonLengthWallsReadInsetFoundation);

		// A list with no band keeps the defaults.
		if (pugi::xml_node bands = root.child("lengthIncrementBands"); bands && bands.child("band")) {
			cfg.lengthIncrementBandCount = 0;
			for (pugi::xml_node band = bands.child("band"); band; band = band.next_sibling("band")) {
				if (cfg.lengthIncrementBandCount == kMaxLengthIncrementBands) {
					snappingErrors.push_back(
						{.message = "lengthIncrementBands lists more than " + std::to_string(kMaxLengthIncrementBands) + " bands",
						 .context = ""}
					);
					break;
				}
				cfg.lengthIncrementBands[cfg.lengthIncrementBandCount++] = {
					.incrementMeters = band.attribute("incrementMeters").as_float(0.0F),
					.fromPixelsPerMeter = band.attribute("fromPixelsPerMeter").as_float(0.0F),
				};
			}
		}
		cfg.lengthRoundingOnGuides =
			parseEnum(root, "lengthRoundingOnGuides", cfg.lengthRoundingOnGuides, snappingErrors,
					  {{"guideDistance", GuideRounding::GuideDistance}, {"segmentLength", GuideRounding::SegmentLength}});

		cfg.doubleClickSeconds = number("doubleClickSeconds", cfg.doubleClickSeconds);
		cfg.doubleClickDistancePx = number("doubleClickDistancePx", cfg.doubleClickDistancePx);

		if (pugi::xml_node d = root.child("DrawingSettingsDefaults")) {
			DrawingSettingsDefaults& defaults = cfg.drawingSettingsDefaults;
			const auto				 settingFlag = [&d](const char* tag, bool fallback) { return d.child(tag).text().as_bool(fallback); };
			defaults.angleSteps = settingFlag("angleSteps", defaults.angleSteps);
			defaults.guidesFromShape = settingFlag("guidesFromShape", defaults.guidesFromShape);
			defaults.alignToExistingBuildings = settingFlag("alignToExistingBuildings", defaults.alignToExistingBuildings);
			defaults.guidesFromWorldAxes = settingFlag("guidesFromWorldAxes", defaults.guidesFromWorldAxes);
			defaults.guideCrossings = settingFlag("guideCrossings", defaults.guideCrossings);
			defaults.commonLengths = settingFlag("commonLengths", defaults.commonLengths);
			defaults.guideDistances = settingFlag("guideDistances", defaults.guideDistances);
			defaults.angleReadout = settingFlag("angleReadout", defaults.angleReadout);
			defaults.roundLengths = settingFlag("roundLengths", defaults.roundLengths);
			defaults.showKeyGuide = settingFlag("showKeyGuide", defaults.showKeyGuide);
			defaults.foundationTool = parseEnum(
				d,
				"foundationTool",
				defaults.foundationTool,
				snappingErrors,
				{{"rectangle", FoundationTool::Rectangle}, {"freeform", FoundationTool::Freeform}}
			);
		}

		snappingConfig = cfg;
		hasSnapping = true;

		LOG_INFO(Engine, "Loaded construction snapping config from %s", xmlPath.c_str());
		return true;
	}

	RenderingRead ConstructionRegistry::readRendering(const std::string& xmlPath) {
		RenderingRead	 read;
		RenderingConfig& cfg = read.config; // built-in defaults; the file overlays whatever it provides

		pugi::xml_document	   doc;
		pugi::xml_parse_result result = doc.load_file(xmlPath.c_str());
		// A missing or unreadable file reads as the defaults, which are a complete valid style.
		pugi::xml_node root;
		if (!result) {
			LOG_WARNING(
				Engine, "Construction rendering XML not loaded (%s): %s - using built-in defaults", xmlPath.c_str(), result.description()
			);
		} else {
			root = doc.child("ConstructionRendering");
			if (!root) {
				read.problems.push_back({.message = "rendering.xml has no <ConstructionRendering> root element", .context = xmlPath});
				return read;
			}
		}

		// Each field is optional: a missing element keeps the struct's default. A present
		// but malformed colour is a problem, so a typo can't pass unseen.
		std::string section;
		const auto	record = [&](const char* tag, std::string value) { read.values.emplace_back(section + " " + tag, std::move(value)); };
		auto		color = [&](pugi::xml_node parent, const char* tag, StyleColor def) -> StyleColor {
			   const std::string hex = parent.child(tag).text().as_string();
			   StyleColor		 value = def;
			   if (!hex.empty()) {
				   const bool wellFormed =
					   hex.size() == 9 && hex[0] == '#' && hex.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos;
				   if (wellFormed) {
					   value = ConstructionRegistry::parseStyleColor(hex);
				   } else {
					   read.problems.push_back(
						   {.message = "<" + section + "> " + tag + " must be a colour, #RRGGBBAA, got '" + hex + "'",
							.context = "Set <" + std::string(tag) + "> to a colour like #80A6E6FF"}
					   );
				   }
			   }
			   record(tag, std::to_string(value.r) + " " + std::to_string(value.g) + " " + std::to_string(value.b) + " " + std::to_string(value.a));
			   return value;
		};
		auto number = [&](pugi::xml_node parent, const char* tag, float def) -> float {
			const pugi::xml_node node = parent.child(tag);
			const float			 value = node ? node.text().as_float(def) : def;
			record(tag, std::to_string(value));
			return value;
		};
		auto wholeNumber = [&](pugi::xml_node parent, const char* tag, int def) -> int {
			const int value = parent.child(tag).text().as_int(def);
			record(tag, std::to_string(value));
			return value;
		};
		auto token = [&](pugi::xml_node parent, const char* tag) { record(tag, parent.child(tag).text().as_string()); };

		section = "Foundation";
		{
			const pugi::xml_node f = root.child("Foundation");
			cfg.foundation.blueprintFill = color(f, "blueprintFill", cfg.foundation.blueprintFill);
			cfg.foundation.outlineColor = color(f, "outlineColor", cfg.foundation.outlineColor);
			cfg.foundation.progressAlphaMin = number(f, "progressAlphaMin", cfg.foundation.progressAlphaMin);
			cfg.foundation.progressAlphaMax = number(f, "progressAlphaMax", cfg.foundation.progressAlphaMax);
			cfg.foundation.outlineAlphaMin = number(f, "outlineAlphaMin", cfg.foundation.outlineAlphaMin);
			cfg.foundation.outlineAlphaMax = number(f, "outlineAlphaMax", cfg.foundation.outlineAlphaMax);
			cfg.foundation.outlineWidthBlueprint = number(f, "outlineWidthBlueprint", cfg.foundation.outlineWidthBlueprint);
		}
		section = "Wall";
		{
			const pugi::xml_node w = root.child("Wall");
			cfg.wall.blueprintFill = color(w, "blueprintFill", cfg.wall.blueprintFill);
			cfg.wall.fallbackColor = color(w, "fallbackColor", cfg.wall.fallbackColor);
			cfg.wall.outlineColor = color(w, "outlineColor", cfg.wall.outlineColor);
			cfg.wall.progressAlphaMin = number(w, "progressAlphaMin", cfg.wall.progressAlphaMin);
			cfg.wall.progressAlphaMax = number(w, "progressAlphaMax", cfg.wall.progressAlphaMax);
			cfg.wall.outlineAlphaMin = number(w, "outlineAlphaMin", cfg.wall.outlineAlphaMin);
			cfg.wall.outlineAlphaMax = number(w, "outlineAlphaMax", cfg.wall.outlineAlphaMax);
			cfg.wall.outlineWidthBlueprint = number(w, "outlineWidthBlueprint", cfg.wall.outlineWidthBlueprint);
			cfg.wall.outlineWidthBuilt = number(w, "outlineWidthBuilt", cfg.wall.outlineWidthBuilt);
		}
		section = "Opening";
		{
			const pugi::xml_node o = root.child("Opening");
			cfg.opening.doorFallbackColor = color(o, "doorFallbackColor", cfg.opening.doorFallbackColor);
			cfg.opening.glassColor = color(o, "glassColor", cfg.opening.glassColor);
			cfg.opening.fillAlpha = number(o, "fillAlpha", cfg.opening.fillAlpha);
			cfg.opening.outlineAlpha = number(o, "outlineAlpha", cfg.opening.outlineAlpha);
			cfg.opening.outlineDarken = number(o, "outlineDarken", cfg.opening.outlineDarken);
			cfg.opening.outlineWidthBuilt = number(o, "outlineWidthBuilt", cfg.opening.outlineWidthBuilt);
			cfg.opening.outlineWidthBlueprint = number(o, "outlineWidthBlueprint", cfg.opening.outlineWidthBlueprint);
			cfg.opening.jambWidth = number(o, "jambWidth", cfg.opening.jambWidth);
			cfg.opening.jambDarken = number(o, "jambDarken", cfg.opening.jambDarken);
			cfg.opening.jambAlpha = number(o, "jambAlpha", cfg.opening.jambAlpha);
			cfg.opening.glassInset = number(o, "glassInset", cfg.opening.glassInset);
			cfg.opening.mullionSpacingMeters = number(o, "mullionSpacingMeters", cfg.opening.mullionSpacingMeters);
			cfg.opening.mullionAlpha = number(o, "mullionAlpha", cfg.opening.mullionAlpha);
			cfg.opening.progressAlphaMin = number(o, "progressAlphaMin", cfg.opening.progressAlphaMin);
			cfg.opening.progressAlphaMax = number(o, "progressAlphaMax", cfg.opening.progressAlphaMax);
			cfg.opening.ghostAlpha = number(o, "ghostAlpha", cfg.opening.ghostAlpha);
		}
		section = "Preview";
		{
			const pugi::xml_node p = root.child("Preview");
			cfg.preview.guideColor = color(p, "guideColor", cfg.preview.guideColor);
			cfg.preview.originHaloColor = color(p, "originHaloColor", cfg.preview.originHaloColor);
			cfg.preview.snapVertexColor = color(p, "snapVertexColor", cfg.preview.snapVertexColor);
			cfg.preview.snapEdgeColor = color(p, "snapEdgeColor", cfg.preview.snapEdgeColor);
			cfg.preview.rawPointerColor = color(p, "rawPointerColor", cfg.preview.rawPointerColor);
			cfg.preview.drawingColor = color(p, "drawingColor", cfg.preview.drawingColor);
			cfg.preview.subtractColor = color(p, "subtractColor", cfg.preview.subtractColor);
			cfg.preview.fillPreviewAlpha = number(p, "fillPreviewAlpha", cfg.preview.fillPreviewAlpha);
			cfg.preview.removalFillAlpha = number(p, "removalFillAlpha", cfg.preview.removalFillAlpha);
			cfg.preview.bandPreviewAlpha = number(p, "bandPreviewAlpha", cfg.preview.bandPreviewAlpha);
			cfg.preview.lineWidth = number(p, "lineWidth", cfg.preview.lineWidth);
			cfg.preview.guideWidth = number(p, "guideWidth", cfg.preview.guideWidth);
			cfg.preview.vertexRadiusPx = number(p, "vertexRadiusPx", cfg.preview.vertexRadiusPx);
			cfg.preview.invalidVertexRadiusPx = number(p, "invalidVertexRadiusPx", cfg.preview.invalidVertexRadiusPx);

			cfg.preview.guideLineStyle = parseEnum(
				p, "guideLineStyle", cfg.preview.guideLineStyle, read.problems,
				{{"solid", GuideLineStyle::Solid}, {"dashed", GuideLineStyle::Dashed}, {"dotted", GuideLineStyle::Dotted}}
			);
			cfg.preview.guideDashPx = number(p, "guideDashPx", cfg.preview.guideDashPx);
			cfg.preview.guideGapPx = number(p, "guideGapPx", cfg.preview.guideGapPx);
			cfg.preview.guideOpacity = number(p, "guideOpacity", cfg.preview.guideOpacity);
			cfg.preview.markerOpacity = number(p, "markerOpacity", cfg.preview.markerOpacity);
			cfg.preview.guideColorMode = parseEnum(
				p, "guideColorMode", cfg.preview.guideColorMode, read.problems,
				{{"one", GuideColorMode::One}, {"bySource", GuideColorMode::BySource}}
			);
			token(p, "guideLineStyle");
			token(p, "guideColorMode");
			cfg.preview.guideColorShape = color(p, "guideColorShape", cfg.preview.guideColorShape);
			cfg.preview.guideColorNearby = color(p, "guideColorNearby", cfg.preview.guideColorNearby);
			cfg.preview.guideColorWorld = color(p, "guideColorWorld", cfg.preview.guideColorWorld);
			cfg.preview.guideColorLength = color(p, "guideColorLength", cfg.preview.guideColorLength);
			cfg.preview.guideDistanceDecimals = wholeNumber(p, "guideDistanceDecimals", cfg.preview.guideDistanceDecimals);
			cfg.preview.guideLabelPx = number(p, "guideLabelPx", cfg.preview.guideLabelPx);
			cfg.preview.angleReadoutDecimals = wholeNumber(p, "angleReadoutDecimals", cfg.preview.angleReadoutDecimals);
			cfg.preview.rightAngleMarkerPx = number(p, "rightAngleMarkerPx", cfg.preview.rightAngleMarkerPx);
			cfg.preview.guideCrossingDotPx = number(p, "guideCrossingDotPx", cfg.preview.guideCrossingDotPx);
			cfg.preview.cursorRadiusPx = number(p, "cursorRadiusPx", cfg.preview.cursorRadiusPx);
		}
		section = "ItemOverlays";
		{
			const pugi::xml_node overlay = root.child("ItemOverlays");
			ItemOverlayStyle& style = cfg.itemOverlays;
			style.useAreaColor = color(overlay, "useAreaColor", style.useAreaColor);
			style.clearanceColor = color(overlay, "clearanceColor", style.clearanceColor);
			style.footprintColor = color(overlay, "footprintColor", style.footprintColor);
			style.colliderColor = color(overlay, "colliderColor", style.colliderColor);
			style.stripColor = color(overlay, "stripColor", style.stripColor);
			style.anchorColor = color(overlay, "anchorColor", style.anchorColor);
			style.refusedTint = color(overlay, "refusedTint", style.refusedTint);
			style.labelBacking = color(overlay, "labelBacking", style.labelBacking);
			style.useAreaFillAlpha = number(overlay, "useAreaFillAlpha", style.useAreaFillAlpha);
			style.hatchAlpha = number(overlay, "hatchAlpha", style.hatchAlpha);
			style.footprintAlpha = number(overlay, "footprintAlpha", style.footprintAlpha);
			// The hatch's spacing divides and its gap is cast to a line count, so a value that isn't a positive finite
			// number keeps the default.
			const auto positive = [&](const char* tag, float fallback) {
				const float value = number(overlay, tag, fallback);
				if (!(std::isfinite(value) && value > 0.0F)) {
					LOG_WARNING(Engine, "Construction rendering: <%s> must be a positive number, keeping %g", tag, static_cast<double>(fallback));
					return fallback;
				}
				return value;
			};
			style.hatchSpacingMeters = positive("hatchSpacingMeters", style.hatchSpacingMeters);
			style.hatchMinGapPx = positive("hatchMinGapPx", style.hatchMinGapPx);
			style.edgeWidth = number(overlay, "edgeWidth", style.edgeWidth);
			style.hatchWidth = number(overlay, "hatchWidth", style.hatchWidth);
			style.footprintWidth = number(overlay, "footprintWidth", style.footprintWidth);
			style.colliderWidth = number(overlay, "colliderWidth", style.colliderWidth);
			style.dashPx = number(overlay, "dashPx", style.dashPx);
			style.gapPx = number(overlay, "gapPx", style.gapPx);
			style.labelPx = number(overlay, "labelPx", style.labelPx);
			style.refusalTextScale = number(overlay, "refusalTextScale", style.refusalTextScale);
			style.refusalOffsetXPx = number(overlay, "refusalOffsetXPx", style.refusalOffsetXPx);
			style.refusalOffsetYPx = number(overlay, "refusalOffsetYPx", style.refusalOffsetYPx);
		}
		return read;
	}

	RenderingLoad ConstructionRegistry::loadRendering(const std::string& xmlPath) {
		RenderingRead read = readRendering(xmlPath);
		RenderingLoad load;
		load.problems = std::move(read.problems);
		for (const ValidationError& error : ConfigValidator::validateRendering(read.config)) {
			load.problems.push_back({.message = error.message, .context = error.context});
		}
		renderingErrors = load.problems;
		if (!load.applied()) {
			LOG_ERROR(Engine, "Construction rendering %s has %zu problem(s); the running style stays", xmlPath.c_str(), load.problems.size());
			return load;
		}
		for (std::size_t index = 0; index < read.values.size(); ++index) {
			if (index >= renderingValues.size() || renderingValues[index] != read.values[index]) {
				load.changed.push_back(read.values[index].first);
			}
		}
		if (!load.changed.empty() || !hasRendering) {
			++renderingRevisionNumber;
		}
		renderingConfig = read.config;
		renderingValues = std::move(read.values);
		hasRendering = true;
		LOG_INFO(Engine, "Loaded construction rendering style from %s", xmlPath.c_str());
		return load;
	}

	// ---------------------------------------------------------------------------
	// Queries
	// ---------------------------------------------------------------------------

	void ConstructionRegistry::clear() {
		materials.clear();
		openingTypeList.clear();
		openingThicknessList.clear();
		openingDefaultThickness.clear();
		constraintConfig = ConstraintConfig{};
		snappingConfig = SnappingConfig{};
		renderingConfig = RenderingConfig{};
		renderingValues.clear();
		patternValues.clear();
		++renderingRevisionNumber;
		++floorPatternRevisionNumber;
		snappingErrors.clear();
		renderingErrors.clear();
		patternErrors.clear();
		hasMaterials = false;
		hasConstraints = false;
		hasSnapping = false;
		hasRendering = false;
	}

	const MaterialDef* ConstructionRegistry::getMaterial(const std::string& name) const {
		auto it = materials.find(name);
		if (it != materials.end()) {
			return &it->second;
		}
		return nullptr;
	}

	const std::unordered_map<std::string, MaterialDef>& ConstructionRegistry::getAllMaterials() const {
		return materials;
	}

	const MaterialDef* ConstructionRegistry::getWallMaterial(const std::string& name) const {
		auto it = materials.find(name);
		if (it != materials.end() && !it->second.wallThicknesses.empty()) {
			return &it->second;
		}
		return nullptr;
	}

	const ThicknessPreset* ConstructionRegistry::getThicknessPreset(const std::string& materialName, const std::string& presetName) const {
		const MaterialDef* mat = getMaterial(materialName);
		if (!mat) {
			return nullptr;
		}
		for (const auto& preset : mat->wallThicknesses) {
			if (preset.name == presetName) {
				return &preset;
			}
		}
		return nullptr;
	}

	const OpeningTypeDef* ConstructionRegistry::getOpeningType(const std::string& name) const {
		for (const auto& type : openingTypeList) {
			if (type.name == name) {
				return &type;
			}
		}
		return nullptr;
	}

	const std::vector<OpeningTypeDef>& ConstructionRegistry::openingTypes() const {
		return openingTypeList;
	}

	const std::vector<OpeningThickness>& ConstructionRegistry::openingThicknesses() const {
		return openingThicknessList;
	}

	const OpeningThickness* ConstructionRegistry::getOpeningThickness(const std::string& name) const {
		for (const auto& thickness : openingThicknessList) {
			if (thickness.name == name) {
				return &thickness;
			}
		}
		return nullptr;
	}

	const std::string& ConstructionRegistry::defaultOpeningThickness() const {
		return openingDefaultThickness;
	}

	const ConstraintConfig& ConstructionRegistry::constraints() const {
		return constraintConfig;
	}

	const SnappingConfig& ConstructionRegistry::snapping() const {
		return snappingConfig;
	}

	const RenderingConfig& ConstructionRegistry::rendering() const {
		return renderingConfig;
	}

	const std::vector<ConfigParseError>& ConstructionRegistry::snappingParseErrors() const {
		return snappingErrors;
	}

	const std::vector<ConfigParseError>& ConstructionRegistry::renderingProblems() const {
		return renderingErrors;
	}

	const std::vector<ConfigParseError>& ConstructionRegistry::patternProblems() const {
		return patternErrors;
	}

	bool ConstructionRegistry::materialsLoaded() const {
		return hasMaterials;
	}
	bool ConstructionRegistry::constraintsLoaded() const {
		return hasConstraints;
	}
	bool ConstructionRegistry::snappingLoaded() const {
		return hasSnapping;
	}
	bool ConstructionRegistry::renderingLoaded() const {
		return hasRendering;
	}

	float lengthIncrementAt(const SnappingConfig& snapping, float pixelsPerMeter) {
		float increment = snapping.lengthIncrementBandCount > 0 ? snapping.lengthIncrementBands[0].incrementMeters : 0.0F;
		for (std::size_t index = 0; index < snapping.lengthIncrementBandCount; ++index) {
			if (pixelsPerMeter >= snapping.lengthIncrementBands[index].fromPixelsPerMeter) {
				increment = snapping.lengthIncrementBands[index].incrementMeters;
			}
		}
		return increment;
	}

	SnappingConfig snappingAtScale(const SnappingConfig& snapping, float pixelsPerMeter) {
		SnappingConfig scaled = snapping;
		// A zero, negative, or NaN scale reads as the tuning scale, for the catches and the rounding alike.
		const float scale = pixelsPerMeter > 0.0F ? pixelsPerMeter : kSnapTuningPixelsPerMeter;
		const float metersPerPixel = 1.0F / scale;
		scaled.vertexSnapRadiusMeters = snapping.vertexSnapRadiusPx * metersPerPixel;
		scaled.edgeSnapRadiusMeters = snapping.edgeSnapRadiusPx * metersPerPixel;
		scaled.originCloseRadiusMeters = snapping.originCloseRadiusPx * metersPerPixel;
		scaled.guideToleranceMeters = snapping.guideTolerancePx * metersPerPixel;
		scaled.guideCrossingRadiusMeters = snapping.guideCrossingRadiusPx * metersPerPixel;
		scaled.commonLengthCatchMeters = snapping.commonLengthCatchPx * metersPerPixel;
		scaled.lengthIncrementMeters = lengthIncrementAt(snapping, scale);
		return scaled;
	}

} // namespace assets
