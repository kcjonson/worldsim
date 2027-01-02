// Construction Registry Implementation
// Loads materials.xml, constraints.xml, snapping.xml, and rendering.xml, every value stated in the file.

#include "assets/ConstructionRegistry.h"

#include "assets/ConfigNumber.h"
#include "assets/ConfigValidator.h"
#include "assets/ConfigXml.h"

#include <cedar/utils/Log.h>

#include <pugixml.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <initializer_list>
#include <iterator>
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

		/// 0 for a NaN, a value ConfigReader has refused.
		int64_t toMm(float meters) {
			return std::isnan(meters) ? 0 : static_cast<int64_t>(std::llround(static_cast<double>(meters) * 1000.0));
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
				  blockLabel(ConfigReader::describe(element, elementName)) {}

			/// The block of `element`, inside this one, whose problems name both.
			ConfigBlock nested(pugi::xml_node element, const char* elementName) const {
				ConfigBlock inner(reader, source, element, elementName);
				inner.blockLabel = blockLabel + " " + inner.blockLabel;
				return inner;
			}

			/// How a problem names this block, `<Wall> <Material name="Wood">`.
			const std::string& label() const { return blockLabel; }

			/// The block's own name attribute; empty when it was refused.
			std::string name() {
				std::string given = node.attribute("name").as_string();
				if (given.empty()) {
					reader.refuseAttribute(blockLabel, node, "name", "a name");
				}
				return given;
			}

			float number(const char* key) { return reader.labeledChildNumber(blockLabel, node, value(key)); }
			int	  wholeNumber(const char* key) { return reader.labeledChildInteger(blockLabel, node, value(key)); }

			/// A seed that may be left out, and is 0 then.
			std::uint32_t optionalSeed(const char* key) {
				const pugi::xml_node found = node.child(value(key));
				if (!found) {
					return 0;
				}
				const std::optional<std::uint32_t> seed = parseConfigInteger<std::uint32_t>(ConfigReader::textOf(found));
				if (!seed.has_value()) {
					refuse(key, "a whole number from 0 to 4294967295");
				}
				return seed.value_or(0);
			}

			bool flag(const char* key) {
				if (!node.child(value(key))) {
					refuse(key, "true or false");
				}
				return reader.labeledChildBoolean(blockLabel, node, key).value_or(false);
			}

			/// A name; empty when it was refused.
			std::string text(const char* key) {
				std::string found = ConfigReader::textOf(node.child(value(key)));
				if (found.empty()) {
					refuse(key, "a name");
				}
				return found;
			}

			/// The one character a key types; a space when it was refused.
			char character(const char* key) {
				const std::string found = ConfigReader::textOf(node.child(value(key)));
				if (found.size() == 1 && found.front() > ' ' && found.front() <= '~') {
					return found.front();
				}
				refuse(key, "one character");
				return ' ';
			}

			/// Text that may be left out: empty without it.
			std::string optionalText(const char* key) { return ConfigReader::textOf(node.child(value(key))); }

			/// "#RRGGBBAA"; empty when it was refused.
			std::string hexColor(const char* key) {
				std::string found = ConfigReader::textOf(node.child(value(key)));
				if (isHexColor(found)) {
					return found;
				}
				refuse(key, kColorForm);
				return {};
			}

			/// Every `key` element's "#RRGGBBAA", in order, of any number of them.
			std::vector<std::string> hexColors(const char* key) {
				keys.push_back({key, Kind::Values});
				std::vector<std::string> colors;
				for (const pugi::xml_node element : node.children(key)) {
					colors.push_back(ConfigReader::textOf(element));
					if (!isHexColor(colors.back())) {
						reader.refuseElement(blockLabel, key, element, kColorForm);
					}
				}
				return colors;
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

			void refuse(const char* key, const std::string& expected) {
				reader.refuseElement(blockLabel, key, node.child(key), expected);
			}

			void refuseTheRest(std::vector<std::string>& problems, std::initializer_list<std::string_view> attributes = {}) const {
				onlyAttributes(node, attributes, blockLabel, source, problems);
				for (const pugi::xml_node child : node.children()) {
					if (child.type() != pugi::node_element) {
						continue;
					}
					const std::string_view childName = child.name();
					const auto			   key = std::ranges::find(keys, childName, &Key::name);
					if (key == keys.end()) {
						problems.push_back(source + ": " + blockLabel + ": unknown element <" + child.name() + ">");
						continue;
					}
					if (key->kind == Kind::Value || key->kind == Kind::Values) {
						const std::string childLabel = blockLabel + " <" + child.name() + ">";
						onlyAttributes(child, {}, childLabel, source, problems);
						onlyChildren(child, {}, childLabel, source, problems);
					}
					if ((key->kind == Kind::Value || key->kind == Kind::Block) && child != node.child(child.name())) {
						problems.push_back(source + ": " + blockLabel + " <" + child.name() + "> is given twice");
					}
				}
			}

		  private:
			/// Values and Rows may be given any number of times; what is in a Block or a Row is its own reader's.
			enum class Kind { Value, Values, Block, Rows };
			static constexpr const char* kColorForm = "a colour, #RRGGBBAA";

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
			std::string		 blockLabel;
			std::vector<Key> keys;
		};

		/// A block of look values, a section of rendering.xml or a material's pattern, each value read also recorded as
		/// "<name> <key>", for telling two reads apart.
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

			PatternColor patternColor(const char* key) {
				const std::string hex = block.hexColor(key);
				record(key, hex);
				return hex.empty() ? PatternColor{} : parseColor(hex);
			}

			/// The colours of the nested `<palette>`, in order.
			std::vector<PatternColor> palette(std::vector<std::string>& problems) {
				std::vector<PatternColor> colors;
				const pugi::xml_node	  node = block.block("palette");
				if (!node) {
					return colors;
				}
				ConfigBlock paletteBlock = block.nested(node, "palette");
				std::string all;
				for (const std::string& hex : paletteBlock.hexColors("color")) {
					colors.push_back(isHexColor(hex) ? parseColor(hex) : PatternColor{});
					all += (all.empty() ? "" : " ") + hex;
				}
				paletteBlock.refuseTheRest(problems);
				record("palette", all);
				return colors;
			}

			std::string optionalText(const char* key) {
				std::string text = block.optionalText(key);
				record(key, text);
				return text;
			}

			std::uint32_t optionalSeed(const char* key) {
				const std::uint32_t seed = block.optionalSeed(key);
				record(key, std::to_string(seed));
				return seed;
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

			void refuse(const char* key, const std::string& expected) { block.refuse(key, expected); }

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

		/// The reader's problems, then the structural ones, as a look's read reports them.
		std::vector<ConfigParseError> lookProblems(ConfigReader& reader, std::vector<std::string>& problems) {
			std::vector<ConfigParseError> all;
			for (std::string& problem : reader.takeProblems()) {
				all.push_back({.message = std::move(problem), .context = ""});
			}
			for (std::string& problem : problems) {
				all.push_back({.message = std::move(problem), .context = ""});
			}
			return all;
		}

		PatternDef readPattern(StyleSection& block, std::vector<std::string>& problems) {
			PatternDef pattern;
			pattern.emitter = block.optionalText("emitter");
			pattern.seed = block.optionalSeed("seed");
			pattern.palette = block.palette(problems);
			if (pattern.emitter == kFloorboardsEmitter) {
				FloorboardsLook boards;
				boards.jointColor = block.patternColor("jointColor");
				boards.boardWidthMeters = block.number("boardWidthMeters");
				boards.boardLengthMeters = block.number("boardLengthMeters");
				boards.jointWidthMeters = block.number("jointWidthMeters");
				boards.rowStaggerFraction = block.number("rowStaggerFraction");
				boards.rowJitterFraction = block.number("rowJitterFraction");
				boards.boardWidthMm = toMm(boards.boardWidthMeters);
				boards.boardLengthMm = toMm(boards.boardLengthMeters);
				pattern.floorboards = boards;
			} else if (!pattern.emitter.empty()) {
				block.refuse("emitter", std::string("empty or ") + kFloorboardsEmitter);
				return pattern; // the emitter says which other keys the block takes
			}
			block.refuseTheRest(problems);
			return pattern;
		}

		/// readPatterns, then the range checks. A value that could not be read has no range to be out of.
		PatternsRead checkedPatterns(const std::string& xmlPath) {
			PatternsRead read = ConstructionRegistry::readPatterns(xmlPath);
			if (read.problems.empty()) {
				for (const ValidationError& error : ConfigValidator::validatePatterns(read)) {
					read.problems.push_back({.message = error.message, .context = error.context});
				}
			}
			return read;
		}

		/// What a floor material states, and a wall material with no floor of its name.
		constexpr std::array<std::pair<const char*, float MaterialDef::*>, 6> kMaterialRates{{
			{"costRatePerSquareMeter", &MaterialDef::costRatePerSquareMeter},
			{"workRatePerSquareMeter", &MaterialDef::workRatePerSquareMeter},
			{"hp", &MaterialDef::hp},
			{"flammability", &MaterialDef::flammability},
			{"beauty", &MaterialDef::beauty},
			{"speedModifier", &MaterialDef::speedModifier},
		}};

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
		const auto readRates = [](ConfigBlock& block, MaterialDef& material) {
			for (const auto& [key, rate] : kMaterialRates) {
				material.*rate = block.number(key);
			}
		};

		std::unordered_map<std::string, MaterialDef> readMaterials;
		std::vector<OpeningTypeDef>					 readTypes;
		std::vector<OpeningThickness>				 readThicknesses;
		std::string									 readDefaultThickness;

		ConfigBlock			 file = blockOf(root, "ConstructionMaterials");
		const pugi::xml_node foundationNode = file.block("Foundation");
		ConfigBlock			 foundation = blockOf(foundationNode, "Foundation");
		bool				 unnamedFloor = false;
		for (const pugi::xml_node materialNode : foundation.rows("Material")) {
			ConfigBlock block = foundation.nested(materialNode, "Material");
			MaterialDef material;
			material.name = block.name();
			readRates(block, material);
			block.rows("pattern"); // readPatterns', which refuses a second one
			block.refuseTheRest(materialProblems, {"name"});
			if (material.name.empty()) {
				unnamedFloor = true;
			} else if (!readMaterials.emplace(material.name, material).second) {
				materialProblems.push_back(source + ": " + block.label() + " is given twice");
			}
		}
		foundation.refuseTheRest(materialProblems);

		// A wall material's presets join the MaterialDef its floor made, whose rates they multiply. One with no floor
		// states the rates itself.
		if (const pugi::xml_node wallNode = file.optionalBlock("Wall")) {
			ConfigBlock				 wall = blockOf(wallNode, "Wall");
			std::vector<std::string> wallNames;
			for (const pugi::xml_node materialNode : wall.rows("Material")) {
				ConfigBlock		  block = wall.nested(materialNode, "Material");
				const std::string name = block.name();
				if (!name.empty() && std::ranges::find(wallNames, name) != wallNames.end()) {
					materialProblems.push_back(source + ": " + block.label() + " is given twice");
					continue;
				}
				wallNames.push_back(name);
				MaterialDef	 unnamed;
				MaterialDef& material = name.empty() ? unnamed : readMaterials[name];
				if (material.name.empty()) {
					material.name = name;
					// With no rates at all the row was meant for a floor's: its name, or an unnamed floor's, is what is wrong.
					const bool statesRates =
						std::ranges::any_of(kMaterialRates, [&](const auto& rate) { return !materialNode.child(rate.first).empty(); });
					if (statesRates) {
						readRates(block, material);
					} else if (!name.empty() && !unnamedFloor) {
						materialProblems.push_back(
							source + ": " + block.label() + " has no <Foundation> material of that name and states no rates of its own"
						);
					}
				}
				for (const pugi::xml_node presetNode : block.rows("Preset")) {
					ConfigBlock		presetBlock = block.nested(presetNode, "Preset");
					ThicknessPreset preset;
					preset.name = presetBlock.name();
					preset.material = name;
					preset.thicknessMeters = presetBlock.number("thicknessMeters");
					preset.thicknessMm = toMm(preset.thicknessMeters);
					preset.halfThicknessMm = preset.thicknessMm / 2;
					preset.costMultiplier = presetBlock.number("costMultiplier");
					preset.workMultiplier = presetBlock.number("workMultiplier");
					preset.hpMultiplier = presetBlock.number("hpMultiplier");
					preset.insulation = presetBlock.number("insulation");
					presetBlock.refuseTheRest(materialProblems, {"name"});
					material.wallThicknesses.push_back(std::move(preset));
				}
				block.rows("pattern"); // readPatterns', which refuses a second one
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
				ConfigBlock		 block = opening.nested(thicknessNode, "Thickness");
				thickness.name = block.name();
				thickness.thicknessMeters = block.number("thicknessMeters");
				thickness.thicknessMm = toMm(thickness.thicknessMeters);
				thickness.halfThicknessMm = thickness.thicknessMm / 2;
				block.refuseTheRest(materialProblems, {"name"});
				readThicknesses.push_back(std::move(thickness));
			}
			for (const pugi::xml_node typeNode : opening.rows("Type")) {
				OpeningTypeDef type;
				ConfigBlock	   block = opening.nested(typeNode, "Type");
				type.name = block.name();
				const bool named = std::ranges::find(readTypes, type.name, &OpeningTypeDef::name) != readTypes.end();
				if (named && !type.name.empty()) {
					materialProblems.push_back(source + ": " + block.label() + " is given twice");
				}
				type.material = block.text("material");
				type.widthMeters = block.number("widthMeters");
				type.widthMm = toMm(type.widthMeters);
				type.pathable = block.flag("pathable");
				type.transparentToSight = block.flag("transparentToSight");
				type.costItems = block.number("costItems");
				type.workUnits = block.number("workUnits");
				type.sillMeters = block.number("sillMeters");
				type.headMeters = block.number("headMeters");
				type.sillMm = toMm(type.sillMeters);
				type.headMm = toMm(type.headMeters);
				block.refuseTheRest(materialProblems, {"name"});
				readTypes.push_back(std::move(type));
			}
			opening.refuseTheRest(materialProblems, {"defaultThickness"});
		}
		file.refuseTheRest(materialProblems);
		if (foundationNode && !foundationNode.child("Material") && !root.child("Wall").child("Material")) {
			materialProblems.push_back(source + ": <ConstructionMaterials> has no <Material>");
		}
		if (!accepted(xmlPath, reader, materialProblems)) {
			// The patterns load nothing either, but what is wrong with them is known now, not at the next launch.
			patternErrors = checkedPatterns(xmlPath).problems;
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
		PatternsRead			 read;
		const std::string		 source = fileNameOf(xmlPath);
		ConfigReader			 reader(source);
		std::vector<std::string> problems;
		pugi::xml_document		 document;
		const pugi::xml_node	 root = readRootElement(document, xmlPath, "ConstructionMaterials", source, problems);

		const auto patternsOf = [&read](const std::string& name) -> MaterialPatterns& {
			for (MaterialPatterns& entry : read.materials) {
				if (entry.name == name) {
					return entry;
				}
			}
			read.materials.push_back({.name = name});
			return read.materials.back();
		};
		// `kind` is how the values are recorded, "floor" in "Wood floor palette".
		const auto readKind = [&](
								  const char* sectionName, const char* kind, bool MaterialPatterns::*given, PatternDef MaterialPatterns::*pattern
							  ) {
			const pugi::xml_node sectionNode = root.child(sectionName);
			const ConfigBlock	 section(reader, source, sectionNode, sectionName);
			for (const pugi::xml_node materialNode : sectionNode.children("Material")) {
				const std::string name = materialNode.attribute("name").as_string();
				if (name.empty()) {
					continue; // loadMaterials refuses it
				}
				MaterialPatterns& entry = patternsOf(name);
				if (entry.*given) {
					continue; // a duplicate, which loadMaterials refuses
				}
				entry.*given = true;
				ConfigBlock material = section.nested(materialNode, "Material");
				if (const pugi::xml_node node = material.block("pattern")) {
					if (node.next_sibling("pattern")) {
						problems.push_back(source + ": " + material.label() + " <pattern> is given twice");
					}
					StyleSection block(material.nested(node, "pattern"), name + " " + kind, read.values);
					entry.*pattern = readPattern(block, problems);
				}
			}
		};
		readKind("Foundation", "floor", &MaterialPatterns::hasFloor, &MaterialPatterns::floor);
		readKind("Wall", "wall", &MaterialPatterns::hasWall, &MaterialPatterns::wall);
		read.problems = lookProblems(reader, problems);
		return read;
	}

	PatternsLoad ConstructionRegistry::loadPatterns(const std::string& xmlPath) {
		PatternsRead read = checkedPatterns(xmlPath);
		PatternsLoad load;
		load.problems = std::move(read.problems);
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
		read.openAheadMeters = file.number("openAheadMeters");
		read.holdOpenSeconds = file.number("holdOpenSeconds");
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

		if (const pugi::xml_node brushNode = file.block("Brush")) {
			ConfigBlock brush(reader, source, brushNode, "Brush");
			read.brush.minimumWidthMeters = brush.number("minimumWidthMeters");
			read.brush.maximumWidthMeters = brush.number("maximumWidthMeters");
			read.brush.stepFraction = brush.number("stepFraction");
			read.brush.widthRoundingMeters = brush.number("widthRoundingMeters");
			read.brush.smallerKey = brush.character("smallerKey");
			read.brush.largerKey = brush.character("largerKey");
			read.brush.previousOutlineSeconds = brush.number("previousOutlineSeconds");
			brush.refuseTheRest(snappingProblems);
		}

		if (const pugi::xml_node settingsNode = file.block("DrawingSettingsDefaults")) {
			ConfigBlock				 settings(reader, source, settingsNode, "DrawingSettingsDefaults");
			DrawingSettingsDefaults& defaults = read.drawingSettingsDefaults;
			defaults.angleSteps = settings.flag("angleSteps");
			defaults.guidesFromShape = settings.flag("guidesFromShape");
			defaults.alignToExistingBuildings = settings.flag("alignToExistingBuildings");
			defaults.guidesFromNorthAndSouth = settings.flag("guidesFromNorthAndSouth");
			defaults.guideCrossings = settings.flag("guideCrossings");
			defaults.commonLengths = settings.flag("commonLengths");
			defaults.guideDistances = settings.flag("guideDistances");
			defaults.angleReadout = settings.flag("angleReadout");
			defaults.roundLengths = settings.flag("roundLengths");
			defaults.showKeyGuide = settings.flag("showKeyGuide");
			defaults.foundationMode = settings.choice<DrawingMode>(
				"foundationMode", {{"rectangle", DrawingMode::Rectangle}, {"freeform", DrawingMode::Freeform}}
			);
			defaults.fieldMode = settings.choice<DrawingMode>(
				"fieldMode", {{"rectangle", DrawingMode::Rectangle}, {"paint", DrawingMode::Paint}, {"freeform", DrawingMode::Freeform}}
			);
			defaults.brushShape = settings.choice<geometry::BrushShape>(
				"brushShape", {{"circle", geometry::BrushShape::Circle}, {"square", geometry::BrushShape::Square}}
			);
			defaults.brushWidthMeters = settings.number("brushWidthMeters");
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
			readSection("Field", [&](StyleSection& section) {
				FieldStyle& style = config.field;
				style.lineColor = section.color("lineColor");
				style.lineAlpha = section.number("lineAlpha");
				style.lineWidth = section.number("lineWidth");
				style.fillAlpha = section.number("fillAlpha");
				style.rowLineAlpha = section.number("rowLineAlpha");
				style.rowLineWidth = section.number("rowLineWidth");
				style.rowLineMinGapPx = section.positiveNumber("rowLineMinGapPx");
				style.rowHandleLengthPx = section.positiveNumber("rowHandleLengthPx");
				style.rowHandleRadiusPx = section.positiveNumber("rowHandleRadiusPx");
			});
			readSection("TilledGround", [&](StyleSection& section) {
				config.tilledGround.soilColor = section.color("soilColor");
				config.tilledGround.furrowStrength = section.number("furrowStrength");
				config.tilledGround.sownFurrowStrength = section.number("sownFurrowStrength");
				config.tilledGround.stubbleColor = section.color("stubbleColor");
				config.tilledGround.stubbleStrength = section.number("stubbleStrength");
				config.tilledGround.stubbleStrawsPerSquareMeter = section.number("stubbleStrawsPerSquareMeter");
				config.tilledGround.stubbleRowMeters = section.number("stubbleRowMeters");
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
				style.guideColorNorthAndSouth = section.color("guideColorNorthAndSouth");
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

		read.problems = lookProblems(reader, problems);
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

	float steppedBrushWidth(const BrushConfig& brush, float widthMeters, bool larger) {
		const float width = widthMeters / brush.widthRoundingMeters;
		const float step = std::max(std::round(width * brush.stepFraction), 1.0F);
		const float stepped = std::round(larger ? width + step : width - step) * brush.widthRoundingMeters;
		return std::clamp(stepped, brush.minimumWidthMeters, brush.maximumWidthMeters);
	}

} // namespace assets
