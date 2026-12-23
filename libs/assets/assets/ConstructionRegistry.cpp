// Construction Registry Implementation
// Loads materials.xml, constraints.xml, snapping.xml, and rendering.xml, every value stated in the file.

#include "assets/ConstructionRegistry.h"

#include "assets/ConfigNumber.h"
#include "assets/ConfigValidator.h"
#include "assets/ConfigXml.h"

#include <cedar/utils/Log.h>

#include <pugixml.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <iterator>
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

	namespace {

		int64_t toMm(float meters) {
			return static_cast<int64_t>(std::llround(static_cast<double>(meters) * 1000.0));
		}

		/// Whether `text` is "#RRGGBBAA", what the parsers below take.
		bool isHexColor(const std::string& text) {
			return text.size() == 9 && text[0] == '#' && text.find_first_not_of("0123456789abcdefABCDEF", 1) == std::string::npos;
		}

		PatternColor parseColor(const std::string& hex) {
			const auto channel = [&hex](std::size_t at) { return static_cast<uint8_t>(std::strtoul(hex.substr(at, 2).c_str(), nullptr, 16)); };
			return {.r = channel(1), .g = channel(3), .b = channel(5), .a = channel(7)};
		}

		StyleColor parseStyleColor(const std::string& hex) {
			const PatternColor c = parseColor(hex);
			return StyleColor{c.r / 255.0F, c.g / 255.0F, c.b / 255.0F, c.a / 255.0F};
		}

		std::string fileNameOf(const std::string& xmlPath) {
			return std::filesystem::path(xmlPath).filename().string();
		}

		/// One element whose children are a config file's keys. Every key read must be given, and refuseTheRest reports
		/// what the file holds beside the keys that were read.
		class ConfigBlock {
		  public:
			ConfigBlock(ConfigReader& fileReader, std::string fileName, pugi::xml_node element, const char* elementName)
				: reader(fileReader),
				  source(std::move(fileName)),
				  node(element),
				  name(elementName) {}

			float number(const char* key) { return reader.childNumber(node, name, value(key)); }
			int	  wholeNumber(const char* key) { return reader.childInteger(node, name, value(key)); }

			bool flag(const char* key) {
				if (!node.child(value(key))) {
					refuse(key, "true or false");
				}
				return reader.childBoolean(node, name, key).value_or(false);
			}

			/// A name; empty when it was refused.
			std::string text(const char* key) {
				std::string found = ConfigReader::textOf(node.child(value(key)));
				if (found.empty()) {
					refuse(key, "a name");
				}
				return found;
			}

			/// "#RRGGBBAA"; empty when it was refused.
			std::string hexColor(const char* key) {
				std::string found = ConfigReader::textOf(node.child(value(key)));
				if (isHexColor(found)) {
					return found;
				}
				refuse(key, "a colour, #RRGGBBAA");
				return {};
			}

			template <typename Enum>
			Enum choice(const char* key, std::type_identity_t<std::initializer_list<std::pair<const char*, Enum>>> table) {
				const std::string found = ConfigReader::textOf(node.child(value(key)));
				std::string		  words;
				for (const auto& [word, meaning] : table) {
					if (found == word) {
						return meaning;
					}
					words += (words.empty() ? "" : ", ") + std::string(word);
				}
				refuse(key, "one of " + words);
				return table.begin()->second;
			}

			/// A nested element that may be left out: an empty node without it.
			pugi::xml_node optionalBlock(const char* key) {
				keys.push_back({key, Kind::Block});
				return node.child(key);
			}

			pugi::xml_node block(const char* key) {
				const pugi::xml_node found = optionalBlock(key);
				if (!found) {
					refuse(key, "given");
				}
				return found;
			}

			/// Nested elements there may be any number of.
			pugi::xml_object_range<pugi::xml_named_node_iterator> rows(const char* key) {
				keys.push_back({key, Kind::Rows});
				return node.children(key);
			}

			void refuse(const char* key, const std::string& expected) { reader.refuseChild(node, name, key, expected); }

			void refuseTheRest(std::vector<std::string>& problems, std::initializer_list<std::string_view> attributes = {}) const {
				const std::string label = ConfigReader::describe(node, name);
				onlyAttributes(node, attributes, label, source, problems);
				for (const pugi::xml_node child : node.children()) {
					if (child.type() != pugi::node_element) {
						continue;
					}
					const std::string_view childName = child.name();
					const auto			   key = std::ranges::find(keys, childName, &Key::name);
					if (key == keys.end()) {
						problems.push_back(source + ": " + label + ": unknown element <" + child.name() + ">");
						continue;
					}
					if (key->kind == Kind::Value) {
						const std::string childLabel = label + " <" + child.name() + ">";
						onlyAttributes(child, {}, childLabel, source, problems);
						onlyChildren(child, {}, childLabel, source, problems);
					}
					if (key->kind != Kind::Rows && child != node.child(child.name())) {
						problems.push_back(source + ": " + label + " <" + child.name() + "> is given twice");
					}
				}
			}

		  private:
			enum class Kind { Value, Block, Rows };
			struct Key {
				std::string_view name;
				Kind			 kind;
			};

			const char* value(const char* key) {
				keys.push_back({key, Kind::Value});
				return key;
			}

			ConfigReader&	 reader;
			std::string		 source;
			pugi::xml_node	 node;
			const char*		 name;
			std::vector<Key> keys;
		};

		/// A section of rendering.xml, each value read also recorded as "<section> <key>", for telling two reads apart.
		class StyleSection {
		  public:
			using Values = std::vector<std::pair<std::string, std::string>>;

			StyleSection(ConfigBlock sectionBlock, std::string sectionName, Values& recordedValues)
				: block(std::move(sectionBlock)),
				  name(std::move(sectionName)),
				  values(recordedValues) {}

			StyleColor color(const char* key) {
				const std::string hex = block.hexColor(key);
				record(key, hex);
				return hex.empty() ? StyleColor{} : parseStyleColor(hex);
			}

			float number(const char* key) {
				const float value = block.number(key);
				record(key, std::to_string(value));
				return value;
			}

			/// For a number the drawing divides by.
			float positiveNumber(const char* key) {
				const float value = number(key);
				if (value <= 0.0F) {
					block.refuse(key, "above 0");
				}
				return value;
			}

			int wholeNumber(const char* key) {
				const int value = block.wholeNumber(key);
				record(key, std::to_string(value));
				return value;
			}

			template <typename Enum>
			Enum choice(const char* key, std::type_identity_t<std::initializer_list<std::pair<const char*, Enum>>> table) {
				const Enum value = block.choice<Enum>(key, table);
				record(key, std::to_string(static_cast<int>(value)));
				return value;
			}

			void refuseTheRest(std::vector<std::string>& problems) const { block.refuseTheRest(problems); }

		  private:
			void record(const char* key, std::string value) { values.emplace_back(name + " " + key, std::move(value)); }

			ConfigBlock block;
			std::string name;
			Values&		values;
		};

		/// Joins the reader's problems, which come first, with the structural ones; logs and answers false when there are any.
		bool accepted(const std::string& xmlPath, ConfigReader& reader, std::vector<std::string>& problems) {
			std::vector<std::string> values = reader.takeProblems();
			problems.insert(problems.begin(), std::make_move_iterator(values.begin()), std::make_move_iterator(values.end()));
			if (!problems.empty()) {
				LOG_ERROR(Engine, "%s was refused, %zu problem(s), the first: %s", xmlPath.c_str(), problems.size(), problems.front().c_str());
			}
			return problems.empty();
		}

	} // namespace

	// ---------------------------------------------------------------------------
	// Load entry points
	// ---------------------------------------------------------------------------

	bool ConstructionRegistry::load(const std::string& folderPath) {
		const std::filesystem::path folder(folderPath);

		bool ok = loadMaterials((folder / "materials.xml").string());
		ok = loadConstraints((folder / "constraints.xml").string()) && ok;
		ok = loadSnapping((folder / "snapping.xml").string()) && ok;
		// A rendering problem keeps the running style and is reported by validateConstruction.
		loadRendering((folder / "rendering.xml").string());
		return ok;
	}

	bool ConstructionRegistry::loadMaterials(const std::string& xmlPath) {
		materials.clear();
		openingTypeList.clear();
		openingThicknessList.clear();
		openingDefaultThickness.clear();
		patternValues.clear();
		patternErrors.clear();
		materialProblems.clear();
		hasMaterials = false;

		const std::string	 source = fileNameOf(xmlPath);
		ConfigReader		 reader(source);
		pugi::xml_document	 document;
		const pugi::xml_node root = readRootElement(document, xmlPath, "ConstructionMaterials", source, materialProblems);
		if (!root) {
			return accepted(xmlPath, reader, materialProblems);
		}

		const auto blockOf = [&](const pugi::xml_node& node, const char* name) { return ConfigBlock(reader, source, node, name); };
		// A row's name attribute; empty when it was refused.
		const auto nameOf = [&](const pugi::xml_node& row, const char* section, const char* rowName) {
			std::string name = row.attribute("name").as_string();
			if (name.empty()) {
				reader.refuseAttribute(std::string("<") + section + "> <" + rowName + ">", row, "name", "a name");
			}
			return name;
		};
		const auto readRates = [](ConfigBlock& block, MaterialDef& material) {
			material.costRatePerSquareMeter = block.number("costRatePerSquareMeter");
			material.workRatePerSquareMeter = block.number("workRatePerSquareMeter");
			material.hp = block.number("hp");
			material.flammability = block.number("flammability");
			material.beauty = block.number("beauty");
			material.speedModifier = block.number("speedModifier");
		};
		const auto toMillimeters = [](float meters) { return std::isnan(meters) ? 0 : toMm(meters); }; // a NaN is already refused

		std::unordered_map<std::string, MaterialDef> readMaterials;
		std::vector<OpeningTypeDef>					 readTypes;
		std::vector<OpeningThickness>				 readThicknesses;
		std::string									 readDefaultThickness;

		ConfigBlock			 file = blockOf(root, "ConstructionMaterials");
		const pugi::xml_node foundationNode = file.block("Foundation");
		ConfigBlock			 foundation = blockOf(foundationNode, "Foundation");
		for (const pugi::xml_node materialNode : foundation.rows("Material")) {
			MaterialDef material;
			material.name = nameOf(materialNode, "Foundation", "Material");
			ConfigBlock block = blockOf(materialNode, "Material");
			readRates(block, material);
			block.optionalBlock("pattern"); // readPatterns'
			block.refuseTheRest(materialProblems, {"name"});
			if (!material.name.empty() && !readMaterials.emplace(material.name, material).second) {
				materialProblems.push_back(source + ": <Foundation> <Material name=\"" + material.name + "\"> is given twice");
			}
		}
		foundation.refuseTheRest(materialProblems);

		// A wall material's presets join the MaterialDef its floor made, whose rates they multiply. One with no floor
		// states the rates itself.
		if (const pugi::xml_node wallNode = file.optionalBlock("Wall")) {
			ConfigBlock				 wall = blockOf(wallNode, "Wall");
			std::vector<std::string> wallNames;
			for (const pugi::xml_node materialNode : wall.rows("Material")) {
				const std::string name = nameOf(materialNode, "Wall", "Material");
				if (!name.empty() && std::ranges::find(wallNames, name) != wallNames.end()) {
					materialProblems.push_back(source + ": <Wall> <Material name=\"" + name + "\"> is given twice");
					continue;
				}
				wallNames.push_back(name);
				ConfigBlock	 block = blockOf(materialNode, "Material");
				MaterialDef& material = readMaterials[name];
				if (material.name.empty()) {
					material.name = name;
					readRates(block, material);
				}
				for (const pugi::xml_node presetNode : block.rows("Preset")) {
					ThicknessPreset preset;
					preset.name = nameOf(presetNode, "Material", "Preset");
					preset.material = name;
					ConfigBlock presetBlock = blockOf(presetNode, "Preset");
					preset.thicknessMeters = presetBlock.number("thicknessMeters");
					preset.thicknessMm = toMillimeters(preset.thicknessMeters);
					preset.halfThicknessMm = preset.thicknessMm / 2;
					preset.costMultiplier = presetBlock.number("costMultiplier");
					preset.workMultiplier = presetBlock.number("workMultiplier");
					preset.hpMultiplier = presetBlock.number("hpMultiplier");
					preset.insulation = presetBlock.number("insulation");
					presetBlock.refuseTheRest(materialProblems, {"name"});
					material.wallThicknesses.push_back(std::move(preset));
				}
				block.optionalBlock("pattern"); // readPatterns'
				block.refuseTheRest(materialProblems, {"name"});
			}
			wall.refuseTheRest(materialProblems);
		}

		// Doors and windows, in file order. ConfigValidator checks the presets' names, range, and order, that
		// defaultThickness names one, and that a type's material is loaded.
		if (const pugi::xml_node openingNode = file.optionalBlock("Opening")) {
			ConfigBlock opening = blockOf(openingNode, "Opening");
			readDefaultThickness = openingNode.attribute("defaultThickness").as_string();
			for (const pugi::xml_node thicknessNode : opening.rows("Thickness")) {
				OpeningThickness thickness;
				thickness.name = nameOf(thicknessNode, "Opening", "Thickness");
				ConfigBlock block = blockOf(thicknessNode, "Thickness");
				thickness.thicknessMeters = block.number("thicknessMeters");
				thickness.thicknessMm = toMillimeters(thickness.thicknessMeters);
				thickness.halfThicknessMm = thickness.thicknessMm / 2;
				block.refuseTheRest(materialProblems, {"name"});
				readThicknesses.push_back(std::move(thickness));
			}
			for (const pugi::xml_node typeNode : opening.rows("Type")) {
				OpeningTypeDef type;
				type.name = nameOf(typeNode, "Opening", "Type");
				const bool named = std::ranges::find(readTypes, type.name, &OpeningTypeDef::name) != readTypes.end();
				if (named && !type.name.empty()) {
					materialProblems.push_back(source + ": <Opening> <Type name=\"" + type.name + "\"> is given twice");
				}
				ConfigBlock block = blockOf(typeNode, "Type");
				type.material = block.text("material");
				type.widthMeters = block.number("widthMeters");
				type.widthMm = toMillimeters(type.widthMeters);
				type.pathable = block.flag("pathable");
				type.transparentToSight = block.flag("transparentToSight");
				type.costItems = block.number("costItems");
				type.workUnits = block.number("workUnits");
				type.sillMeters = block.number("sillMeters");
				type.headMeters = block.number("headMeters");
				type.sillMm = toMillimeters(type.sillMeters);
				type.headMm = toMillimeters(type.headMeters);
				block.refuseTheRest(materialProblems, {"name"});
				readTypes.push_back(std::move(type));
			}
			opening.refuseTheRest(materialProblems, {"defaultThickness"});
		}
		file.refuseTheRest(materialProblems);
		if (foundationNode && !foundationNode.child("Material") && readMaterials.empty()) {
			materialProblems.push_back(source + ": <ConstructionMaterials> has no <Material>");
		}
		if (!accepted(xmlPath, reader, materialProblems)) {
			return false;
		}

		materials = std::move(readMaterials);
		openingTypeList = std::move(readTypes);
		openingThicknessList = std::move(readThicknesses);
		openingDefaultThickness = std::move(readDefaultThickness);
		hasMaterials = true;
		// Each material's look, one block a structure kind. A problem keeps the patterns out and is reported by
		// validateConstruction.
		loadPatterns(xmlPath);
		LOG_INFO(Engine, "Loaded %zu construction materials from %s", materials.size(), xmlPath.c_str());
		return true;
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
		// One <pattern> block: `label` is how its keys are named, "Wood floor".
		const auto readPattern = [&](pugi::xml_node materialNode, const std::string& label, PatternDef& pattern) {
			const pugi::xml_node node = materialNode.child("pattern");
			const auto			 record = [&](const char* key, std::string value) { read.values.emplace_back(label + " " + key, std::move(value)); };
			const auto			 refuse = [&](const char* key, const std::string& expected, const std::string& got) {
				  read.problems.push_back({.message = label + " " + key + " must be " + expected + ", got '" + got + "'", .context = ""});
			};
			const auto color = [&](const char* key, const std::string& hex) {
				if (!isHexColor(hex)) {
					refuse(key, "a colour, #RRGGBBAA", hex);
					return PatternColor{};
				}
				return parseColor(hex);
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

			std::vector<std::string> unknown;
			onlyAttributes(node, {}, "<pattern>", label, unknown);
			if (node.child("emitter").text().as_string() == std::string_view(kFloorboardsEmitter)) {
				onlyChildren(
					node,
					{"emitter",
					 "seed",
					 "palette",
					 "jointColor",
					 "boardWidthMeters",
					 "boardLengthMeters",
					 "jointWidthMeters",
					 "rowStaggerFraction",
					 "rowJitterFraction"},
					"<pattern>",
					label,
					unknown
				);
			} else {
				onlyChildren(node, {"emitter", "seed", "palette"}, "<pattern>", label, unknown);
			}
			onlyAttributes(node.child("palette"), {}, "<palette>", label, unknown);
			onlyChildren(node.child("palette"), {"color"}, "<palette>", label, unknown);
			for (std::string& problem : unknown) {
				read.problems.push_back({.message = std::move(problem), .context = ""});
			}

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
				continue; // loadMaterials refuses it
			}
			MaterialPatterns& entry = patternsOf(name);
			if (entry.hasFloor) {
				continue; // a duplicate, which loadMaterials refuses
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
		constraintConfig = ConstraintConfig{};
		constraintProblems.clear();
		hasConstraints = false;

		const std::string	 source = fileNameOf(xmlPath);
		ConfigReader		 reader(source);
		pugi::xml_document	 document;
		const pugi::xml_node root = readRootElement(document, xmlPath, "ConstructionConstraints", source, constraintProblems);
		if (!root) {
			return accepted(xmlPath, reader, constraintProblems);
		}

		ConfigBlock		 file(reader, source, root, "ConstructionConstraints");
		ConstraintConfig read;
		read.pathingClearanceMeters = file.number("pathingClearanceMeters");
		read.minCornerAngleDegrees = file.number("minCornerAngleDegrees");
		read.minVertexSpacingMeters = file.number("minVertexSpacingMeters");
		read.segmentClearanceMeters = file.number("segmentClearanceMeters");
		read.minAreaSquareMeters = file.number("minAreaSquareMeters");
		read.maxAreaSquareMeters = file.number("maxAreaSquareMeters");
		read.maxPoints = file.wholeNumber("maxPoints");
		read.openingMarginMeters = file.number("openingMarginMeters");
		read.refundPercent = file.number("refundPercent");
		read.builderCapBase = file.wholeNumber("builderCapBase");
		read.builderCapPerSquareMeter = file.number("builderCapPerSquareMeter");
		read.builderSpotMinSpacingMeters = file.number("builderSpotMinSpacingMeters");
		read.minSegmentLengthMeters = file.number("minSegmentLengthMeters");
		read.minWallJunctionAngleDegrees = file.number("minWallJunctionAngleDegrees");
		read.minParallelClearanceMeters = file.number("minParallelClearanceMeters");
		read.wallHeightMeters = file.number("wallHeightMeters");
		read.foundationHeightMeters = file.number("foundationHeightMeters");
		read.floorDirectionToleranceMeters = file.number("floorDirectionToleranceMeters");
		read.floorDirectionMinimumRunMeters = file.number("floorDirectionMinimumRunMeters");
		file.refuseTheRest(constraintProblems);
		if (!accepted(xmlPath, reader, constraintProblems)) {
			return false;
		}

		read.pathingClearanceMm = toMm(read.pathingClearanceMeters);
		read.minVertexSpacingMm = toMm(read.minVertexSpacingMeters);
		read.segmentClearanceMm = toMm(read.segmentClearanceMeters);
		read.openingMarginMm = toMm(read.openingMarginMeters);
		read.minSegmentLengthMm = toMm(read.minSegmentLengthMeters);
		read.minParallelClearanceMm = toMm(read.minParallelClearanceMeters);
		read.wallHeightMm = toMm(read.wallHeightMeters);
		read.floorDirectionToleranceMm = toMm(read.floorDirectionToleranceMeters);
		read.floorDirectionMinimumRunMm = toMm(read.floorDirectionMinimumRunMeters);

		constraintConfig = read;
		hasConstraints = true;
		LOG_INFO(Engine, "Loaded construction constraints from %s", xmlPath.c_str());
		return true;
	}

	bool ConstructionRegistry::loadSnapping(const std::string& xmlPath) {
		snappingConfig = SnappingConfig{};
		snappingProblems.clear();
		hasSnapping = false;

		const std::string	 source = fileNameOf(xmlPath);
		ConfigReader		 reader(source);
		pugi::xml_document	 document;
		const pugi::xml_node root = readRootElement(document, xmlPath, "ConstructionSnapping", source, snappingProblems);
		if (!root) {
			return accepted(xmlPath, reader, snappingProblems);
		}

		ConfigBlock	   file(reader, source, root, "ConstructionSnapping");
		SnappingConfig read;
		read.angleIncrementDegrees = file.number("angleIncrementDegrees");
		read.vertexSnapRadiusPx = file.number("vertexSnapRadiusPx");
		read.edgeSnapRadiusPx = file.number("edgeSnapRadiusPx");
		read.itemAlignRangeMeters = file.number("itemAlignRangeMeters");
		read.originCloseRadiusPx = file.number("originCloseRadiusPx");
		read.guideTolerancePx = file.number("guideTolerancePx");
		read.guideCrossingRadiusPx = file.number("guideCrossingRadiusPx");
		read.commonLengthCatchPx = file.number("commonLengthCatchPx");
		read.guideRangeMeters = file.number("guideRangeMeters");
		read.guideDirectionToleranceDegrees = file.number("guideDirectionToleranceDegrees");
		read.nearbyGuideDirectionLimit = file.wholeNumber("nearbyGuideDirectionLimit");
		read.guideCornerLimit = file.wholeNumber("guideCornerLimit");

		read.tieAngleWindowToStep = file.flag("tieAngleWindowToStep");
		read.guideAngleWindowDegrees = file.number("guideAngleWindowDegrees");
		read.tieCrossingAngleToStep = file.flag("tieCrossingAngleToStep");
		read.guideCrossingMinAngleDegrees = file.number("guideCrossingMinAngleDegrees");

		read.priorityRule = file.choice<GuidePriorityRule>(
			"priorityRule", {{"sourceFirst", GuidePriorityRule::SourceFirst}, {"closest", GuidePriorityRule::Closest}}
		);

		read.commonLengthSourceBuildings = file.flag("commonLengthSourceBuildings");
		read.commonLengthSourceShape = file.flag("commonLengthSourceShape");
		read.commonLengthRangeMeters = file.number("commonLengthRangeMeters");
		read.commonLengthAllBuildings = file.flag("commonLengthAllBuildings");
		read.commonLengthMergeMeters = file.number("commonLengthMergeMeters");
		read.commonLengthMaxCount = file.wholeNumber("commonLengthMaxCount");
		read.commonLengthMinimumMeters = file.number("commonLengthMinimumMeters");
		read.commonLengthAfterRawCursor = file.flag("commonLengthAfterRawCursor");
		read.commonLengthBeatsCrossing = file.flag("commonLengthBeatsCrossing");
		read.commonLengthWallsReadInsetFoundation = file.flag("commonLengthWallsReadInsetFoundation");

		read.lengthIncrementBands = {};
		read.lengthIncrementBandCount = 0;
		if (const pugi::xml_node bandsNode = file.block("lengthIncrementBands")) {
			ConfigBlock bands(reader, source, bandsNode, "lengthIncrementBands");
			std::size_t given = 0;
			for (const pugi::xml_node band : bands.rows("band")) {
				const std::string		  label = "<lengthIncrementBands> band " + std::to_string(++given);
				const LengthIncrementBand row{
					.incrementMeters = reader.labeledNumber(label, band, "incrementMeters"),
					.fromPixelsPerMeter = reader.labeledNumber(label, band, "fromPixelsPerMeter"),
				};
				onlyAttributes(band, {"incrementMeters", "fromPixelsPerMeter"}, label, source, snappingProblems);
				onlyChildren(band, {}, label, source, snappingProblems);
				if (given <= kMaxLengthIncrementBands) {
					read.lengthIncrementBands[read.lengthIncrementBandCount++] = row;
				}
			}
			if (given > kMaxLengthIncrementBands) {
				snappingProblems.push_back(
					source + ": <lengthIncrementBands> has " + std::to_string(given) + " <band> rows; it takes at most " +
					std::to_string(kMaxLengthIncrementBands)
				);
			}
			bands.refuseTheRest(snappingProblems);
		}
		read.lengthRoundingOnGuides = file.choice<GuideRounding>(
			"lengthRoundingOnGuides", {{"guideDistance", GuideRounding::GuideDistance}, {"segmentLength", GuideRounding::SegmentLength}}
		);

		read.doubleClickSeconds = file.number("doubleClickSeconds");
		read.doubleClickDistancePx = file.number("doubleClickDistancePx");

		if (const pugi::xml_node settingsNode = file.block("DrawingSettingsDefaults")) {
			ConfigBlock				 settings(reader, source, settingsNode, "DrawingSettingsDefaults");
			DrawingSettingsDefaults& defaults = read.drawingSettingsDefaults;
			defaults.angleSteps = settings.flag("angleSteps");
			defaults.guidesFromShape = settings.flag("guidesFromShape");
			defaults.alignToExistingBuildings = settings.flag("alignToExistingBuildings");
			defaults.guidesFromWorldAxes = settings.flag("guidesFromWorldAxes");
			defaults.guideCrossings = settings.flag("guideCrossings");
			defaults.commonLengths = settings.flag("commonLengths");
			defaults.guideDistances = settings.flag("guideDistances");
			defaults.angleReadout = settings.flag("angleReadout");
			defaults.roundLengths = settings.flag("roundLengths");
			defaults.showKeyGuide = settings.flag("showKeyGuide");
			defaults.foundationTool = settings.choice<FoundationTool>(
				"foundationTool", {{"rectangle", FoundationTool::Rectangle}, {"freeform", FoundationTool::Freeform}}
			);
			settings.refuseTheRest(snappingProblems);
		}
		file.refuseTheRest(snappingProblems);
		if (!accepted(xmlPath, reader, snappingProblems)) {
			return false;
		}

		snappingConfig = read;
		hasSnapping = true;
		LOG_INFO(Engine, "Loaded construction snapping config from %s", xmlPath.c_str());
		return true;
	}

	RenderingRead ConstructionRegistry::readRendering(const std::string& xmlPath) {
		RenderingRead			 read;
		RenderingConfig&		 config = read.config;
		const std::string		 source = fileNameOf(xmlPath);
		ConfigReader			 reader(source);
		std::vector<std::string> problems;
		pugi::xml_document		 document;
		const pugi::xml_node	 root = readRootElement(document, xmlPath, "ConstructionRendering", source, problems);
		ConfigBlock				 file(reader, source, root, "ConstructionRendering");

		const auto readSection = [&](const char* name, const auto& readKeys) {
			if (const pugi::xml_node node = file.block(name)) {
				StyleSection section(ConfigBlock(reader, source, node, name), name, read.values);
				readKeys(section);
				section.refuseTheRest(problems);
			}
		};

		if (root) {
			readSection("Blueprint", [&](StyleSection& section) {
				config.blueprint.lineColor = section.color("lineColor");
				config.blueprint.lineAlpha = section.number("lineAlpha");
				config.blueprint.lineWidth = section.number("lineWidth");
			});
			readSection("Foundation", [&](StyleSection& section) {
				config.foundation.blueprintFill = section.color("blueprintFill");
				config.foundation.progressAlphaMin = section.number("progressAlphaMin");
				config.foundation.progressAlphaMax = section.number("progressAlphaMax");
			});
			readSection("Wall", [&](StyleSection& section) {
				config.wall.fallbackColor = section.color("fallbackColor");
				config.wall.outlineWidthBuilt = section.number("outlineWidthBuilt");
			});
			readSection("Opening", [&](StyleSection& section) {
				OpeningStyle& style = config.opening;
				style.doorFallbackColor = section.color("doorFallbackColor");
				style.glassColor = section.color("glassColor");
				style.fillAlpha = section.number("fillAlpha");
				style.outlineAlpha = section.number("outlineAlpha");
				style.outlineDarken = section.number("outlineDarken");
				style.outlineWidthBuilt = section.number("outlineWidthBuilt");
				style.jambWidth = section.number("jambWidth");
				style.jambDarken = section.number("jambDarken");
				style.jambAlpha = section.number("jambAlpha");
				style.glassInset = section.number("glassInset");
				style.mullionSpacingMeters = section.number("mullionSpacingMeters");
				style.mullionAlpha = section.number("mullionAlpha");
				style.ghostAlpha = section.number("ghostAlpha");
			});
			readSection("RoomShade", [&](StyleSection& section) {
				config.roomShade.color = section.color("color");
				config.roomShade.fillAlpha = section.number("fillAlpha");
			});
			readSection("Preview", [&](StyleSection& section) {
				PreviewStyle& style = config.preview;
				style.guideColor = section.color("guideColor");
				style.originHaloColor = section.color("originHaloColor");
				style.snapVertexColor = section.color("snapVertexColor");
				style.snapEdgeColor = section.color("snapEdgeColor");
				style.rawPointerColor = section.color("rawPointerColor");
				style.drawingColor = section.color("drawingColor");
				style.subtractColor = section.color("subtractColor");
				style.fillPreviewAlpha = section.number("fillPreviewAlpha");
				style.removalFillAlpha = section.number("removalFillAlpha");
				style.bandPreviewAlpha = section.number("bandPreviewAlpha");
				style.lineWidth = section.number("lineWidth");
				style.guideWidth = section.number("guideWidth");
				style.vertexRadiusPx = section.number("vertexRadiusPx");
				style.invalidVertexRadiusPx = section.number("invalidVertexRadiusPx");
				style.guideLineStyle = section.choice<GuideLineStyle>(
					"guideLineStyle", {{"solid", GuideLineStyle::Solid}, {"dashed", GuideLineStyle::Dashed}, {"dotted", GuideLineStyle::Dotted}}
				);
				style.guideDashPx = section.number("guideDashPx");
				style.guideGapPx = section.number("guideGapPx");
				style.guideOpacity = section.number("guideOpacity");
				style.markerOpacity = section.number("markerOpacity");
				style.guideColorMode =
					section.choice<GuideColorMode>("guideColorMode", {{"one", GuideColorMode::One}, {"bySource", GuideColorMode::BySource}});
				style.guideColorShape = section.color("guideColorShape");
				style.guideColorNearby = section.color("guideColorNearby");
				style.guideColorWorld = section.color("guideColorWorld");
				style.guideColorLength = section.color("guideColorLength");
				style.guideDistanceDecimals = section.wholeNumber("guideDistanceDecimals");
				style.guideLabelPx = section.number("guideLabelPx");
				style.angleReadoutDecimals = section.wholeNumber("angleReadoutDecimals");
				style.rightAngleMarkerPx = section.number("rightAngleMarkerPx");
				style.guideCrossingDotPx = section.number("guideCrossingDotPx");
				style.cursorRadiusPx = section.number("cursorRadiusPx");
			});
			readSection("ItemOverlays", [&](StyleSection& section) {
				ItemOverlayStyle& style = config.itemOverlays;
				style.useAreaColor = section.color("useAreaColor");
				style.clearanceColor = section.color("clearanceColor");
				style.footprintColor = section.color("footprintColor");
				style.colliderColor = section.color("colliderColor");
				style.stripColor = section.color("stripColor");
				style.anchorColor = section.color("anchorColor");
				style.refusedTint = section.color("refusedTint");
				style.labelBacking = section.color("labelBacking");
				style.useAreaFillAlpha = section.number("useAreaFillAlpha");
				style.hatchAlpha = section.number("hatchAlpha");
				style.footprintAlpha = section.number("footprintAlpha");
				style.hatchSpacingMeters = section.positiveNumber("hatchSpacingMeters");
				style.hatchMinGapPx = section.positiveNumber("hatchMinGapPx");
				style.edgeWidth = section.number("edgeWidth");
				style.hatchWidth = section.number("hatchWidth");
				style.footprintWidth = section.number("footprintWidth");
				style.colliderWidth = section.number("colliderWidth");
				style.dashPx = section.number("dashPx");
				style.gapPx = section.number("gapPx");
				style.labelPx = section.number("labelPx");
				style.refusalTextScale = section.number("refusalTextScale");
				style.refusalOffsetXPx = section.number("refusalOffsetXPx");
				style.refusalOffsetYPx = section.number("refusalOffsetYPx");
			});
			file.refuseTheRest(problems);
		}

		for (std::string& problem : reader.takeProblems()) {
			read.problems.push_back({.message = std::move(problem), .context = ""});
		}
		for (std::string& problem : problems) {
			read.problems.push_back({.message = std::move(problem), .context = ""});
		}
		return read;
	}

	RenderingLoad ConstructionRegistry::loadRendering(const std::string& xmlPath) {
		RenderingRead read = readRendering(xmlPath);
		RenderingLoad load;
		load.problems = std::move(read.problems);
		// A value that could not be read has no range to be out of.
		if (load.problems.empty()) {
			for (const ValidationError& error : ConfigValidator::validateRendering(read.config)) {
				load.problems.push_back({.message = error.message, .context = error.context});
			}
		}
		renderingErrors = load.problems;
		if (!load.applied()) {
			LOG_ERROR(
				Engine, "%s was refused and the running style stays, %zu problem(s), the first: %s", xmlPath.c_str(), load.problems.size(),
				load.problems.front().message.c_str()
			);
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
		materialProblems.clear();
		constraintProblems.clear();
		snappingProblems.clear();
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

	std::vector<std::string> ConstructionRegistry::problems() const {
		std::vector<std::string> all = materialProblems;
		all.insert(all.end(), constraintProblems.begin(), constraintProblems.end());
		all.insert(all.end(), snappingProblems.begin(), snappingProblems.end());
		return all;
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
