#include "assets/figure/FigureLoader.h"

#include "assets/AssetDefinition.h"
#include "assets/CheckedSvg.h"
#include "assets/ConfigNumber.h"
#include "assets/ConfigXml.h"
#include "assets/DetailLevels.h"
#include "assets/PartsAsset.h"
#include "assets/figure/FigureBody.h"
#include "assets/figure/FigureGarments.h"
#include "assets/figure/GarmentCut.h"
#include "assets/figure/GarmentSlots.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string_view>

namespace assets {

	namespace {

		/// One file's problems, reported against the def that names it.
		struct Problems {
			ValidationReport&  report;
			const std::string& defName;
			std::string		   field;
			std::string		   file;
			size_t			   count = 0;

			void add(const std::string& message) {
				report.add(Severity::Error, defName, field, message, file);
				++count;
			}

			void warn(const std::string& message) { report.add(Severity::Warning, defName, field, message, file); }
		};

		/// How a problem names an element: `<limb name="leg">`, or `<root>` for one with no name.
		std::string describe(pugi::xml_node node) {
			const std::string name = node.attribute("name").as_string();
			return std::string("<") + node.name() + (name.empty() ? "" : " name=\"" + name + "\"") + ">";
		}

		void checkAttributes(pugi::xml_node node, std::initializer_list<std::string_view> allowed, Problems& problems) {
			for (const pugi::xml_attribute attribute : node.attributes()) {
				if (std::ranges::find(allowed, std::string_view(attribute.name())) == allowed.end()) {
					problems.add(describe(node) + " has an unknown attribute '" + attribute.name() + "'");
				}
			}
		}

		void checkChildren(pugi::xml_node node, std::initializer_list<std::string_view> allowed, Problems& problems) {
			for (const pugi::xml_node child : node.children()) {
				if (child.type() == pugi::node_element && std::ranges::find(allowed, std::string_view(child.name())) == allowed.end()) {
					problems.add(describe(node) + " has an unknown element <" + child.name() + ">");
				}
			}
		}

		/// An attribute as a number; `fallback` when it is not written, and a problem when it is required (no fallback)
		/// or is not a number.
		float number(pugi::xml_node node, const char* attribute, std::optional<float> fallback, Problems& problems) {
			const pugi::xml_attribute written = node.attribute(attribute);
			if (!written) {
				if (!fallback.has_value()) {
					problems.add(describe(node) + " needs a '" + attribute + "'");
				}
				return fallback.value_or(0.0F);
			}
			const std::optional<float> value = parseConfigNumber(written.value());
			if (!value.has_value()) {
				problems.add(describe(node) + ": '" + attribute + "' is not a number (" + written.value() + ")");
			}
			return value.value_or(fallback.value_or(0.0F));
		}

		/// A node's level-of-detail tag (FigureDef.h): pixels a metre, 0 or more, and 0 when not written.
		float lodTag(pugi::xml_node node, const char* attribute, Problems& problems) {
			const float value = number(node, attribute, 0.0F, problems);
			if (value < 0.0F) {
				problems.add(describe(node) + ": '" + attribute + "' is a number of pixels a metre, 0 or more");
			}
			return std::max(value, 0.0F);
		}

		/// A required attribute's text.
		std::string text(pugi::xml_node node, const char* attribute, Problems& problems) {
			const std::string written = node.attribute(attribute).as_string();
			if (written.empty()) {
				problems.add(describe(node) + " needs a '" + attribute + "'");
			}
			return written;
		}

		bool flag(pugi::xml_node node, const char* attribute, Problems& problems) {
			const pugi::xml_attribute written = node.attribute(attribute);
			const std::string_view	  value = written.value();
			if (written && value != "true" && value != "false") {
				problems.add(describe(node) + ": '" + attribute + "' is true or false (" + std::string(value) + ")");
			}
			return value == "true";
		}

		cedar::Color color(pugi::xml_node node, const char* attribute, Problems& problems) {
			const std::string				  written = text(node, attribute, problems);
			const std::optional<cedar::Color> parsed = parseRgbHexColor(written);
			if (!written.empty() && !parsed.has_value()) {
				problems.add(describe(node) + ": '" + attribute + "' is not #RRGGBB (" + written + ")");
			}
			return parsed.value_or(cedar::Color{});
		}

		/// The numbers in an attribute, separated by spaces or commas; a problem unless there are exactly `count`.
		std::vector<float> numbers(pugi::xml_node node, const char* attribute, size_t count, Problems& problems) {
			std::string written = node.attribute(attribute).as_string();
			std::ranges::replace(written, ',', ' ');
			std::vector<float> values;
			bool			   clean = true;
			for (const std::string& item : splitNames(written.c_str())) {
				const std::optional<float> value = parseConfigNumber(item);
				clean = clean && value.has_value();
				values.push_back(value.value_or(0.0F));
			}
			if (!clean || values.size() != count) {
				problems.add(describe(node) + ": '" + attribute + "' is " + std::to_string(count) + " numbers (" + written + ")");
				values.assign(count, 0.0F);
			}
			return values;
		}

		bool isName(std::string_view written) {
			return !written.empty() && std::isalpha(static_cast<unsigned char>(written.front())) != 0 &&
				   std::ranges::all_of(written, [](char character) { return std::isalnum(static_cast<unsigned char>(character)) != 0; });
		}

		/// A body term as written (FigureDef.h); nothing for text that is none of its forms.
		std::optional<BodyTerm> parseBodyTerm(std::string_view written) {
			std::string compact(written);
			std::erase_if(compact, [](char character) { return std::isspace(static_cast<unsigned char>(character)) != 0; });
			BodyTerm term;
			if (const std::optional<float> constant = parseConfigNumber(compact); constant.has_value()) {
				term.constant = *constant;
				return term;
			}
			if (compact.starts_with("mix(") && compact.ends_with(")")) {
				const std::string inside = compact.substr(4, compact.size() - 5);
				const size_t	  first = inside.find(',');
				const size_t	  second = inside.find(',', first == std::string::npos ? first : first + 1);
				if (second == std::string::npos) {
					return std::nullopt;
				}
				term.name = inside.substr(0, first);
				term.mixWith = inside.substr(first + 1, second - first - 1);
				const std::optional<float> share = parseConfigNumber(inside.substr(second + 1));
				if (!isName(term.name) || !isName(term.mixWith) || !share.has_value()) {
					return std::nullopt;
				}
				term.mixShare = *share;
				return term;
			}
			const size_t nameEnd = compact.find_first_of("*+-");
			term.name = compact.substr(0, nameEnd);
			if (!isName(term.name)) {
				return std::nullopt;
			}
			std::string_view rest = nameEnd == std::string::npos ? std::string_view() : std::string_view(compact).substr(nameEnd);
			if (rest.starts_with('*')) {
				const size_t			   factorEnd = rest.find_first_of("+-", 1);
				const std::optional<float> factor = parseConfigNumber(rest.substr(1, factorEnd == std::string_view::npos ? factorEnd : factorEnd - 1));
				if (!factor.has_value()) {
					return std::nullopt;
				}
				term.factor = *factor;
				rest = factorEnd == std::string_view::npos ? std::string_view() : rest.substr(factorEnd);
			}
			if (!rest.empty()) {
				const std::optional<float> offset = parseConfigNumber(rest.substr(1));
				if (!offset.has_value() || offset < 0.0F) {
					return std::nullopt;
				}
				term.offset = rest.front() == '-' ? -*offset : *offset;
			}
			return term;
		}

		BodyTerm bodyTerm(pugi::xml_node node, const char* attribute, Problems& problems) {
			const std::string			  written = node.attribute(attribute).as_string();
			const std::optional<BodyTerm> term = parseBodyTerm(written);
			if (!term.has_value()) {
				problems.add(
					describe(node) + ": '" + attribute + "' is a number, a name, name*factor, name+constant, name-constant, name*factor+constant, or mix(a,b,share) (" +
					written + ")"
				);
			}
			return term.value_or(BodyTerm{});
		}

		std::optional<BodyScale> bodyScale(pugi::xml_node node, const char* attribute, Problems& problems) {
			const pugi::xml_attribute written = node.attribute(attribute);
			const std::string_view	  value = written.value();
			if (!written) {
				return std::nullopt;
			}
			if (value == "limb") {
				return BodyScale::Limb;
			}
			if (value == "trunk") {
				return BodyScale::Trunk;
			}
			problems.add(describe(node) + ": '" + attribute + "' is limb or trunk (" + std::string(value) + ")");
			return std::nullopt;
		}

		/// `<stem>`, `<stem>Girth`, `<stem>Muscle`, `<stem>Chest`, and `<stem>Scale` as one number.
		BodyNumber bodyNumber(pugi::xml_node node, const std::string& stem, Problems& problems) {
			BodyNumber value;
			if (node.attribute(stem.c_str())) {
				value.term = bodyTerm(node, stem.c_str(), problems);
			}
			value.girth = number(node, (stem + "Girth").c_str(), 0.0F, problems);
			value.muscle = number(node, (stem + "Muscle").c_str(), 0.0F, problems);
			value.chest = number(node, (stem + "Chest").c_str(), 0.0F, problems);
			value.scale = bodyScale(node, (stem + "Scale").c_str(), problems).value_or(BodyScale::None);
			return value;
		}

		void checkTermNames(const BodyTerm& term, const std::set<std::string>& known, const std::string& where, Problems& problems) {
			for (const std::string* name : {&term.name, &term.mixWith}) {
				if (!name->empty() && !known.contains(*name)) {
					problems.add(where + " names '" + *name + "', which is no body length and no value named before it");
				}
			}
		}

		// ─── Skeleton ────────────────────────────────────────────────────────────────────────────────────

		std::string bodyLength(pugi::xml_node node, const char* attribute, Problems& problems) {
			const std::string written = text(node, attribute, problems);
			if (!written.empty() && std::ranges::find(kBodyLengthNames, std::string_view(written)) == kBodyLengthNames.end()) {
				problems.add(describe(node) + ": '" + attribute + "' names '" + written + "', which is no body length");
			}
			return written;
		}

		SkeletonDef readSkeleton(pugi::xml_node root, Problems& problems) {
			SkeletonDef skeleton;
			checkChildren(root, {"root", "spine", "head", "limb"}, problems);
			for (const char* once : {"root", "spine", "head"}) {
				const auto found = root.children(once);
				if (std::distance(found.begin(), found.end()) != 1) {
					problems.add(std::string("<Skeleton> has exactly one <") + once + ">");
				}
			}

			const pugi::xml_node rootNode = root.child("root");
			checkAttributes(rootNode, {"name", "footClearance"}, problems);
			skeleton.rootJoint = text(rootNode, "name", problems);
			skeleton.footClearance = number(rootNode, "footClearance", std::nullopt, problems);

			const pugi::xml_node spine = root.child("spine");
			checkAttributes(spine, {"name", "from", "to", "length", "below"}, problems);
			skeleton.spineBone = text(spine, "name", problems);
			skeleton.spineTopJoint = text(spine, "to", problems);
			skeleton.spineLength = bodyLength(spine, "length", problems);
			skeleton.spineBelow = number(spine, "below", 0.0F, problems);
			if (text(spine, "from", problems) != skeleton.rootJoint) {
				problems.add("<spine> runs from the root joint, '" + skeleton.rootJoint + "'");
			}

			const pugi::xml_node head = root.child("head");
			checkAttributes(head, {"name", "from", "bone", "length", "partTo", "radiusAcross", "radiusFront", "radiusUp"}, problems);
			skeleton.headJoint = text(head, "name", problems);
			skeleton.neckBone = text(head, "bone", problems);
			skeleton.neckLength = bodyLength(head, "length", problems);
			skeleton.neckPartTo = number(head, "partTo", 1.0F, problems);
			skeleton.headRadii = {
				number(head, "radiusAcross", std::nullopt, problems),
				number(head, "radiusFront", std::nullopt, problems),
				number(head, "radiusUp", std::nullopt, problems),
			};
			if (text(head, "from", problems) != skeleton.spineTopJoint) {
				problems.add("<head> rises from the spine's top joint, '" + skeleton.spineTopJoint + "'");
			}
			if (skeleton.neckPartTo <= 0.0F || skeleton.neckPartTo > 1.0F) {
				problems.add("<head>: 'partTo' is above 0 and at most 1");
			}
			if (skeleton.headRadii.x <= 0.0F || skeleton.headRadii.y <= 0.0F || skeleton.headRadii.z <= 0.0F) {
				problems.add("<head>: its three radii are above 0");
			}

			for (const pugi::xml_node limbNode : root.children("limb")) {
				SkeletonLimbDef limb;
				checkAttributes(
					limbNode, {"name", "joint", "sides", "mount", "across", "up", "eyeLevelUp", "bend", "lowerOutShare"}, problems
				);
				checkChildren(limbNode, {"bone"}, problems);
				limb.name = text(limbNode, "name", problems);
				limb.joint = text(limbNode, "joint", problems);
				limb.mount = text(limbNode, "mount", problems);
				limb.across = bodyLength(limbNode, "across", problems);
				limb.up = number(limbNode, "up", 0.0F, problems);
				if (limbNode.attribute("eyeLevelUp")) {
					limb.eyeLevelUp = number(limbNode, "eyeLevelUp", std::nullopt, problems);
					if (limb.mount != skeleton.spineTopJoint) {
						problems.add(describe(limbNode) + ": 'eyeLevelUp' is for a limb on the spine's top joint");
					}
				}
				limb.lowerOutShare = number(limbNode, "lowerOutShare", 0.0F, problems);
				if (limb.mount != skeleton.rootJoint && limb.mount != skeleton.spineTopJoint) {
					problems.add(describe(limbNode) + " mounts on the root joint or the spine's top joint");
				}
				if (splitNames(limbNode.attribute("sides").as_string()) != std::vector<std::string>{"left", "right"}) {
					problems.add(describe(limbNode) + ": 'sides' is \"left right\"");
				}
				const std::string_view bend = limbNode.attribute("bend").value();
				if (bend != "back" && bend != "forward") {
					problems.add(describe(limbNode) + ": 'bend' is back or forward");
				}
				limb.bend = bend == "forward" ? LimbBend::Forward : LimbBend::Back;

				size_t count = 0;
				for (const pugi::xml_node boneNode : limbNode.children("bone")) {
					if (count == limb.bones.size()) {
						++count;
						break;
					}
					SkeletonBoneDef& bone = limb.bones[count++];
					checkAttributes(boneNode, {"name", "length", "to", "end", "along", "eyeLevelOut", "seam", "seamLod"}, problems);
					bone.seamLod = lodTag(boneNode, "seamLod", problems);
					bone.name = text(boneNode, "name", problems);
					bone.length = bodyLength(boneNode, "length", problems);
					bone.toJoint = text(boneNode, "to", problems);
					bone.along = number(boneNode, "along", 0.0F, problems);
					bone.eyeLevelOut = number(boneNode, "eyeLevelOut", 0.0F, problems);
					bone.seam = bodyTerm(boneNode, "seam", problems);
					const std::string_view end = boneNode.attribute("end").value();
					const bool			   last = count == limb.bones.size();
					if (last ? (end != "foot" && end != "straight") : !end.empty()) {
						problems.add(describe(boneNode) + ": a limb's third bone has 'end' foot or straight, and its first two none");
					}
					if (boneNode.attribute("eyeLevelOut") && end != "foot") {
						problems.add(describe(boneNode) + ": 'eyeLevelOut' is for a bone whose 'end' is foot");
					}
					bone.end = end == "foot" ? BoneEnd::Foot : end == "straight" ? BoneEnd::Straight : BoneEnd::Bend;
				}
				if (count != limb.bones.size()) {
					problems.add(describe(limbNode) + " has three bones");
				}
				skeleton.limbs.push_back(std::move(limb));
			}

			std::set<std::string> names;
			const auto			  unique = [&](const std::string& name, const char* kind) {
				   if (!name.empty() && !names.insert(std::string(kind) + name).second) {
					   problems.add(std::string("the ") + kind + " '" + name + "' is named twice");
				   }
			};
			unique(skeleton.spineBone, "bone ");
			unique(skeleton.neckBone, "bone ");
			unique(skeleton.rootJoint, "joint ");
			unique(skeleton.spineTopJoint, "joint ");
			unique(skeleton.headJoint, "joint ");
			for (const SkeletonLimbDef& limb : skeleton.limbs) {
				unique(limb.name, "limb ");
				unique(limb.joint, "joint ");
				for (const SkeletonBoneDef& bone : limb.bones) {
					unique(bone.name, "bone ");
					unique(bone.toJoint, "joint ");
				}
			}
			return skeleton;
		}

		// ─── Body ────────────────────────────────────────────────────────────────────────────────────────

		BodyParameters readBaseBody(pugi::xml_node node, Problems& problems) {
			BodyParameters base;
			checkAttributes(
				node, {"height", "legs", "shoulders", "hips", "girth", "muscle", "chest", "head", "skin", "hairStyle", "hairColor", "beard"}, problems
			);
			base.height = number(node, "height", std::nullopt, problems);
			base.legs = number(node, "legs", std::nullopt, problems);
			base.shoulders = number(node, "shoulders", std::nullopt, problems);
			base.hips = number(node, "hips", std::nullopt, problems);
			base.girth = number(node, "girth", std::nullopt, problems);
			base.muscle = number(node, "muscle", std::nullopt, problems);
			base.chest = number(node, "chest", std::nullopt, problems);
			base.head = number(node, "head", std::nullopt, problems);
			base.skin = color(node, "skin", problems);
			base.hairStyle = text(node, "hairStyle", problems);
			base.hairColor = color(node, "hairColor", problems);
			const std::string_view beard = node.attribute("beard").value();
			const auto named = std::ranges::find(kBeardNames, std::string_view(beard));
			if (named == kBeardNames.end()) {
				problems.add("<base>: 'beard' is none, stubble, or full");
			} else {
				base.beard = static_cast<Beard>(named - kBeardNames.begin());
			}
			if (base.height <= 0.0F || base.legs <= 0.0F || base.legs >= 1.0F || base.head <= 0.0F) {
				problems.add("<base>: 'height' and 'head' are above 0, and 'legs' is a share between 0 and 1");
			}
			return base;
		}

		BodyRange readBodyRange(pugi::xml_node ranges, const char* name, bool drawnFirst, Problems& problems) {
			const pugi::xml_node node = ranges.child(name);
			if (!node) {
				problems.add(std::string("<ranges> has a <") + name + ">");
				return {};
			}
			if (drawnFirst) {
				checkAttributes(node, {"from", "to", "power"}, problems);
			} else {
				checkAttributes(node, {"from", "to", "power", "girth", "muscle"}, problems);
			}
			const BodyRange range{
				.from = number(node, "from", std::nullopt, problems),
				.to = number(node, "to", std::nullopt, problems),
				.power = number(node, "power", 1.0F, problems),
				.girth = number(node, "girth", 0.0F, problems),
				.muscle = number(node, "muscle", 0.0F, problems),
			};
			if (range.to < range.from || !(range.power > 0.0F)) {
				problems.add(describe(node) + ": 'to' is at least 'from', and 'power' is above 0");
			}
			return range;
		}

		/// The ranges a body is rolled from. Girth and muscle are drawn first, so neither takes a term of the other.
		BodyRanges readBodyRanges(pugi::xml_node node, Problems& problems) {
			checkChildren(node, {"height", "legs", "shoulders", "hips", "girth", "muscle", "chest", "head"}, problems);
			const BodyRanges ranges{
				.height = readBodyRange(node, "height", false, problems),
				.legs = readBodyRange(node, "legs", false, problems),
				.shoulders = readBodyRange(node, "shoulders", false, problems),
				.hips = readBodyRange(node, "hips", false, problems),
				.girth = readBodyRange(node, "girth", true, problems),
				.muscle = readBodyRange(node, "muscle", true, problems),
				.chest = readBodyRange(node, "chest", false, problems),
				.head = readBodyRange(node, "head", false, problems),
			};
			if (!(ranges.least(ranges.height) > 0.0F) || !(ranges.least(ranges.head) > 0.0F) || !(ranges.least(ranges.legs) > 0.0F) || !(ranges.most(ranges.legs) < 1.0F)) {
				problems.add("<ranges>: <height> and <head> stay above 0, and <legs> is a share between 0 and 1");
			}
			return ranges;
		}

		/// The base body is one the ranges could roll.
		void checkBaseInRanges(const BodyParameters& base, const BodyRanges& ranges, Problems& problems) {
			struct Held {
				const char*		 name;
				float			 value;
				const BodyRange& range;
			};
			const Held held[] = {
				{"height", base.height, ranges.height}, {"legs", base.legs, ranges.legs},		{"shoulders", base.shoulders, ranges.shoulders},
				{"hips", base.hips, ranges.hips},		{"girth", base.girth, ranges.girth},	{"muscle", base.muscle, ranges.muscle},
				{"chest", base.chest, ranges.chest},	{"head", base.head, ranges.head},
			};
			// A range's end as it is written is inside it, whatever the last bit of the float it reads as.
			constexpr float kEndSlack = 1.0e-5F;
			for (const Held& number : held) {
				const float least = ranges.least(number.range);
				const float most = ranges.most(number.range);
				if (number.value < least - kEndSlack || number.value > most + kEndSlack) {
					problems.add(std::format("<base>: '{}' is {:g}, and <ranges> rolls it from {:g} to {:g}", number.name, number.value, least, most));
				}
			}
		}

		std::vector<cedar::Color> readPalette(pugi::xml_node body, std::string_view name, Problems& problems) {
			std::vector<cedar::Color> colors;
			size_t					  found = 0;
			for (const pugi::xml_node node : body.children("palette")) {
				if (node.attribute("name").value() != name) {
					continue;
				}
				++found;
				checkAttributes(node, {"name", "colors"}, problems);
				for (const std::string& written : splitNames(node.attribute("colors").as_string())) {
					const std::optional<cedar::Color> parsed = parseRgbHexColor(written);
					if (!parsed.has_value()) {
						problems.add(describe(node) + ": '" + written + "' is not #RRGGBB");
					}
					colors.push_back(parsed.value_or(cedar::Color{}));
				}
			}
			if (found != 1 || colors.empty() || colors.size() > 255) {
				problems.add("<Body> has one <palette name=\"" + std::string(name) + "\"> of 1 to 255 colours");
			}
			return colors;
		}

		NamedBodyValue readNamedValue(pugi::xml_node node, Problems& problems) {
			NamedBodyValue value;
			checkAttributes(node, {"name", "value", "from", "times", "between", "low", "high", "by", "girth", "muscle", "chest", "scale"}, problems);
			value.name = text(node, "name", problems);
			if (!value.name.empty() && !isName(value.name)) {
				problems.add(describe(node) + ": a name is letters and digits, a letter first");
			}
			const int forms = (node.attribute("value") ? 1 : 0) + (node.attribute("from") ? 1 : 0) + (node.attribute("between") ? 1 : 0);
			if (forms != 1) {
				problems.add(describe(node) + " has one of 'value', 'from', and 'between'");
				return value;
			}
			if (node.attribute("between")) {
				const std::vector<std::string> ends = splitNames(node.attribute("between").as_string());
				if (ends.size() != 2) {
					problems.add(describe(node) + ": 'between' is two names");
					return value;
				}
				value.between = {ends[0], ends[1]};
				value.low = number(node, "low", std::nullopt, problems);
				value.high = number(node, "high", std::nullopt, problems);
				const std::string_view by = node.attribute("by").value();
				if (by != "girth" && by != "muscle" && by != "chest") {
					problems.add(describe(node) + ": 'by' is girth, muscle, or chest");
				}
				value.by = by == "muscle" ? BodyTrait::Muscle : by == "chest" ? BodyTrait::Chest : BodyTrait::Girth;
				return value;
			}
			if (node.attribute("value")) {
				value.sum.term.constant = number(node, "value", std::nullopt, problems);
			} else {
				value.sum.term.name = text(node, "from", problems);
				value.sum.term.factor = number(node, "times", 1.0F, problems);
			}
			value.sum.girth = number(node, "girth", 0.0F, problems);
			value.sum.muscle = number(node, "muscle", 0.0F, problems);
			value.sum.chest = number(node, "chest", 0.0F, problems);
			value.sum.scale = bodyScale(node, "scale", problems).value_or(BodyScale::None);
			return value;
		}

		BodyPartDef readBodyPart(pugi::xml_node node, const std::set<std::string>& known, Problems& problems) {
			BodyPartDef part;
			checkAttributes(node, {"bone", "exponent", "roundStart", "roundEnd", "rimLod", "toneLod"}, problems);
			part.rimLod = lodTag(node, "rimLod", problems);
			part.toneLod = lodTag(node, "toneLod", problems);
			checkChildren(node, {"key"}, problems);
			part.bone = text(node, "bone", problems);
			part.exponent = number(node, "exponent", 2.0F, problems);
			part.roundStart = flag(node, "roundStart", problems);
			part.roundEnd = flag(node, "roundEnd", problems);
			const std::string where = "<part bone=\"" + part.bone + "\">";
			if (part.exponent < 1.0F) {
				problems.add(where + ": 'exponent' is at least 1");
			}
			for (const pugi::xml_node keyNode : node.children("key")) {
				SectionKeyDef key;
				checkAttributes(
					keyNode,
					{"at",			"spine",	   "width",		   "widthGirth",   "widthMuscle",	"widthChest",	"widthScale",  "depth",
					 "depthGirth",	"depthMuscle", "depthChest",   "depthScale",   "radius",		"radiusGirth",	"radiusMuscle", "radiusChest",
					 "forward",		"forwardGirth", "forwardMuscle", "forwardChest", "scale",		"lod"},
					problems
				);
				if ((keyNode.attribute("at") ? 1 : 0) + (keyNode.attribute("spine") ? 1 : 0) != 1) {
					problems.add(where + ": a key has 'at' or 'spine'");
				}
				if (keyNode.attribute("spine")) {
					key.spineShare = number(keyNode, "spine", std::nullopt, problems);
				} else {
					key.at = number(keyNode, "at", 0.0F, problems);
				}
				const bool round = static_cast<bool>(keyNode.attribute("radius"));
				if (round == (keyNode.attribute("width") || keyNode.attribute("depth")) || (!round && !(keyNode.attribute("width") && keyNode.attribute("depth")))) {
					problems.add(where + ": a key has 'radius', or 'width' and 'depth'");
				}
				key.width = bodyNumber(keyNode, round ? "radius" : "width", problems);
				key.depth = bodyNumber(keyNode, round ? "radius" : "depth", problems);
				key.forward = bodyNumber(keyNode, "forward", problems);
				if (const std::optional<BodyScale> both = bodyScale(keyNode, "scale", problems); both.has_value()) {
					key.width.scale = *both;
					key.depth.scale = *both;
				}
				for (const BodyNumber* value : {&key.width, &key.depth, &key.forward}) {
					checkTermNames(value->term, known, where + ": a key", problems);
				}
				key.lod = lodTag(keyNode, "lod", problems);
				part.keys.push_back(std::move(key));
			}
			if (part.keys.size() < 2) {
				problems.add(where + " has at least two keys");
			} else if (part.keys.front().lod > 0.0F || part.keys.back().lod > 0.0F) {
				problems.add(where + ": its first and last keys have no 'lod', so every level lofts the whole bone");
			}
			return part;
		}

		BodyDef readBody(pugi::xml_node root, Problems& problems) {
			BodyDef body;
			checkChildren(root, {"proportions", "base", "ranges", "palette", "head", "width", "radius", "depth", "part"}, problems);
			const pugi::xml_node head = root.child("head");
			checkAttributes(head, {"rimLod", "toneLod"}, problems);
			body.headRimLod = lodTag(head, "rimLod", problems);
			body.headToneLod = lodTag(head, "toneLod", problems);

			const pugi::xml_node proportions = root.child("proportions");
			checkAttributes(
				proportions,
				{"referenceHeight", "thighLength", "shinLength", "armLength", "limbThickness", "trunkDepth", "shoulderWidth", "hipWidth", "headSize", "reach"},
				problems
			);
			if (!proportions) {
				problems.add("<Body> has a <proportions>");
			}
			body.proportions = {
				.referenceHeight = number(proportions, "referenceHeight", std::nullopt, problems),
				.thighLength = number(proportions, "thighLength", std::nullopt, problems),
				.shinLength = number(proportions, "shinLength", std::nullopt, problems),
				.armLength = number(proportions, "armLength", std::nullopt, problems),
				.limbThickness = number(proportions, "limbThickness", std::nullopt, problems),
				.trunkDepth = number(proportions, "trunkDepth", std::nullopt, problems),
				.shoulderWidth = number(proportions, "shoulderWidth", std::nullopt, problems),
				.hipWidth = number(proportions, "hipWidth", std::nullopt, problems),
				.headSize = number(proportions, "headSize", std::nullopt, problems),
				.reach = number(proportions, "reach", std::nullopt, problems),
			};
			if (proportions) {
				const BodyProportions& read = body.proportions;
				const std::pair<const char*, float> written[] = {
					{"referenceHeight", read.referenceHeight}, {"thighLength", read.thighLength},	  {"shinLength", read.shinLength},
					{"armLength", read.armLength},			   {"limbThickness", read.limbThickness}, {"trunkDepth", read.trunkDepth},
					{"shoulderWidth", read.shoulderWidth},	   {"hipWidth", read.hipWidth},			  {"headSize", read.headSize},
					{"reach", read.reach},
				};
				for (const auto& [name, value] : written) {
					if (!(value > 0.0F)) {
						problems.add(std::string("<proportions>: '") + name + "' is above 0");
					}
				}
			}

			const size_t problemsBefore = problems.count;
			if (const pugi::xml_node base = root.child("base")) {
				body.base = readBaseBody(base, problems);
			} else {
				problems.add("<Body> has a <base>, the body of a figure nothing rolled one for");
			}
			if (const pugi::xml_node ranges = root.child("ranges")) {
				body.ranges = readBodyRanges(ranges, problems);
			} else {
				problems.add("<Body> has a <ranges>, what a body is rolled from");
			}
			if (problems.count == problemsBefore) {
				checkBaseInRanges(body.base, body.ranges, problems);
			}
			for (const pugi::xml_node palette : root.children("palette")) {
				const std::string_view name = palette.attribute("name").value();
				if (name != "skin" && name != "hair") {
					problems.add(describe(palette) + ": a palette is skin or hair");
				}
			}
			body.skins = readPalette(root, "skin", problems);
			body.hairColors = readPalette(root, "hair", problems);

			// A value reads only what is named before it, so the names known grow down the file.
			std::set<std::string> known;
			for (const std::string_view length : kBodyLengthNames) {
				known.emplace(length);
			}
			for (const pugi::xml_node node : root.children()) {
				const std::string_view element = node.name();
				if (element == "width" || element == "radius" || element == "depth") {
					NamedBodyValue value = readNamedValue(node, problems);
					checkTermNames(value.sum.term, known, describe(node), problems);
					if (value.between.has_value()) {
						for (const std::string& end : *value.between) {
							if (!known.contains(end)) {
								problems.add(describe(node) + " names '" + end + "', which is no body length and no value named before it");
							}
						}
					}
					if (!value.name.empty() && !known.insert(value.name).second) {
						problems.add(describe(node) + ": the name is already taken");
					}
					body.named.push_back(std::move(value));
				} else if (element == "part") {
					body.parts.push_back(readBodyPart(node, known, problems));
				}
			}
			return body;
		}

		// ─── Clips ───────────────────────────────────────────────────────────────────────────────────────

		struct ChannelName {
			std::string_view name;
			FigureChannel	 channel;
		};

		constexpr std::array<ChannelName, 10> kBodyChannels = {{
			{"lean", FigureChannel::Lean},
			{"sway", FigureChannel::Sway},
			{"rootHeight", FigureChannel::RootHeight},
			{"rootForward", FigureChannel::RootForward},
			{"rootPitch", FigureChannel::RootPitch},
			{"headPitch", FigureChannel::HeadPitch},
			{"headRoll", FigureChannel::HeadRoll},
			{"headYaw", FigureChannel::HeadYaw},
			{"shoulderDrop", FigureChannel::ShoulderDrop},
			{"shoulderForward", FigureChannel::ShoulderForward},
		}};

		constexpr std::array<ChannelName, 5> kLimbChannels = {{
			{"swing", FigureChannel::LimbSwing},
			{"bend", FigureChannel::LimbBend},
			{"out", FigureChannel::LimbOut},
			{"lowerOut", FigureChannel::LimbLowerOut},
			{"inward", FigureChannel::LimbInward},
		}};

		ClipDrive readDrive(pugi::xml_node node, const SkeletonDef& skeleton, const std::string& where, Problems& problems) {
			ClipDrive drive;
			checkAttributes(node, {"channel", "side", "offset", "fn", "amp", "freq", "phase", "power", "perGirth"}, problems);
			const std::string channel = node.attribute("channel").as_string();
			const size_t	  dot = channel.find('.');
			bool			  found = false;
			if (dot == std::string::npos) {
				const auto named = std::ranges::find(kBodyChannels, std::string_view(channel), &ChannelName::name);
				found = named != kBodyChannels.end();
				drive.channel = found ? named->channel : FigureChannel::Lean;
			} else {
				const std::optional<size_t> limb = skeleton.limbIndex(std::string_view(channel).substr(0, dot));
				const auto					named = std::ranges::find(kLimbChannels, std::string_view(channel).substr(dot + 1), &ChannelName::name);
				found = limb.has_value() && named != kLimbChannels.end();
				if (found) {
					drive.channel = named->channel;
					drive.limb = static_cast<uint8_t>(*limb);
				}
			}
			if (!found) {
				problems.add(where + ": '" + channel + "' is no channel of the skeleton");
			}

			const std::string_view side = node.attribute("side").value();
			if (!side.empty() && (!found || !isLimbChannel(drive.channel))) {
				problems.add(where + ": only a limb's channel has a 'side' (" + channel + ")");
			}
			if (side == "left") {
				drive.side = DriveSide::Left;
			} else if (side == "right") {
				drive.side = DriveSide::Right;
			} else if (side == "alternate") {
				drive.side = DriveSide::Alternate;
			} else if (!side.empty() && side != "both") {
				problems.add(where + ": 'side' is left, right, both, or alternate (" + std::string(side) + ")");
			}

			const std::string_view wave = node.attribute("fn").value();
			if (wave == "sine") {
				drive.wave = ClipWave::Sine;
			} else if (wave == "triangle") {
				drive.wave = ClipWave::Triangle;
			} else if (wave == "halfsine") {
				drive.wave = ClipWave::HalfSine;
			} else if (!wave.empty()) {
				problems.add(where + ": 'fn' is sine, triangle, or halfsine (" + std::string(wave) + ")");
			}
			drive.offset = number(node, "offset", 0.0F, problems);
			drive.amp = number(node, "amp", 0.0F, problems);
			drive.freq = number(node, "freq", 1.0F, problems);
			drive.phase = number(node, "phase", 0.0F, problems);
			drive.power = number(node, "power", 1.0F, problems);
			drive.perGirth = number(node, "perGirth", 0.0F, problems);
			if (drive.wave == ClipWave::None && (node.attribute("amp") || node.attribute("freq") || node.attribute("phase") || node.attribute("power"))) {
				problems.add(where + ": 'amp', 'freq', 'phase', and 'power' shape a wave, so the drive needs an 'fn' (" + channel + ")");
			}
			if (drive.wave != ClipWave::HalfSine && node.attribute("power")) {
				problems.add(where + ": 'power' is a halfsine's (" + channel + ")");
			}
			if (drive.power <= 0.0F) {
				problems.add(where + ": 'power' is above 0 (" + channel + ")");
			}
			return drive;
		}

		std::vector<ClipDef> readClips(pugi::xml_node root, const SkeletonDef& skeleton, Problems& problems) {
			std::vector<ClipDef> clips;
			checkChildren(root, {"clip", "posture"}, problems);
			for (const pugi::xml_node node : root.children("clip")) {
				ClipDef clip;
				checkAttributes(node, {"name", "period", "stride", "lying", "seated", "hands", "expression"}, problems);
				checkChildren(node, {"drive"}, problems);
				clip.name = text(node, "name", problems);
				const std::string where = describe(node);
				if ((node.attribute("period") ? 1 : 0) + (node.attribute("stride") ? 1 : 0) != 1) {
					problems.add(where + " has a 'period' (seconds a cycle) or a 'stride' (leg lengths a cycle)");
				}
				clip.period = number(node, "period", 0.0F, problems);
				clip.stride = number(node, "stride", 0.0F, problems);
				if ((node.attribute("period") && !(clip.period > 0.0F)) || (node.attribute("stride") && !(clip.stride > 0.0F))) {
					problems.add(where + ": its 'period' or 'stride' is above 0");
				}
				clip.lying = flag(node, "lying", problems);
				clip.seated = flag(node, "seated", problems);
				if (clip.lying && clip.seated) {
					problems.add(where + " is lying or seated, not both");
				}
				const std::string_view hands = node.attribute("hands").value();
				if (!hands.empty() && hands != "pinned" && hands != "holding") {
					problems.add(where + ": 'hands' is pinned or holding (" + std::string(hands) + ")");
				}
				clip.hands = hands == "pinned" ? ClipHands::Pinned : hands == "holding" ? ClipHands::Holding : ClipHands::Free;
				clip.expression = node.attribute("expression").as_string();
				for (const pugi::xml_node driveNode : node.children("drive")) {
					const ClipDrive drive = readDrive(driveNode, skeleton, where, problems);
					if (drive.channel == FigureChannel::Sway && clip.hands == ClipHands::Pinned) {
						problems.add(where + ": a clip with its hands pinned has no sway, which would take them off the worktop");
					}
					clip.drives.push_back(drive);
				}
				if (std::ranges::any_of(clips, [&](const ClipDef& other) { return other.name == clip.name; })) {
					problems.add(where + " is named twice");
				}
				clips.push_back(std::move(clip));
			}
			if (clips.empty()) {
				problems.add("<Clips> has at least one <clip>");
			}
			return clips;
		}

		std::vector<PostureDef>
		readPostures(pugi::xml_node root, const SkeletonDef& skeleton, std::span<const ClipDef> clips, Problems& problems) {
			std::vector<PostureDef> postures;
			for (const pugi::xml_node node : root.children("posture")) {
				PostureDef posture;
				checkAttributes(node, {"name", "expression", "walk"}, problems);
				checkChildren(node, {"drive"}, problems);
				posture.name = text(node, "name", problems);
				posture.walk = node.attribute("walk").as_string();
				posture.expression = node.attribute("expression").as_string();
				const std::string where = describe(node);
				// A <when> row says none for no posture, and a forced posture is given back by the word mood.
				if (posture.name == "none" || posture.name == "mood") {
					problems.add(where + ": none and mood are not names a posture can have (none is a <when> row's no posture, mood gives a forced one back)");
				}
				const bool walks = std::ranges::any_of(clips, [&](const ClipDef& clip) {
					return clip.name == posture.walk && clip.stride > 0.0F && clip.hands == ClipHands::Free && !clip.lying && !clip.seated;
				});
				if (node.attribute("walk") && !walks) {
					problems.add(where + ": 'walk' is a clip with a stride, on its feet and its hands free (" + posture.walk + ")");
				}
				for (const pugi::xml_node driveNode : node.children("drive")) {
					// A posture is held: a wave has nothing to run on, and alternate is a wave's half cycle between the sides.
					bool held = true;
					for (const char* waves : {"fn", "amp", "freq", "phase", "power"}) {
						if (driveNode.attribute(waves)) {
							problems.add(where + ": a posture is a held stance, so its drives have no '" + waves + "'");
							held = false;
						}
					}
					if (std::string_view(driveNode.attribute("side").value()) == "alternate") {
						problems.add(where + ": a posture's drive is for the left, the right, or both, not alternate");
						held = false;
					}
					if (!held) {
						continue;
					}
					const ClipDrive drive = readDrive(driveNode, skeleton, where, problems);
					// What places the figure is the clip's: a posture that set the root would lift a sitter off his seat.
					if (drive.channel == FigureChannel::RootHeight || drive.channel == FigureChannel::RootForward || drive.channel == FigureChannel::RootPitch) {
						problems.add(where + ": a posture leaves the root to the clip it is laid over");
					}
					if (drive.channel == FigureChannel::Sway) {
						problems.add(where + ": a posture has no sway, which would take the hands off a worktop; its walk may have");
					}
					posture.drives.push_back(drive);
				}
				if (std::ranges::any_of(postures, [&](const PostureDef& other) { return other.name == posture.name; })) {
					problems.add(where + " is named twice");
				}
				postures.push_back(std::move(posture));
			}
			return postures;
		}

		// ─── Face and hair ───────────────────────────────────────────────────────────────────────────────

		FaceDef readFace(pugi::xml_node root, Problems& problems) {
			FaceDef face;
			checkAttributes(
				root,
				{"featureScale", "lift", "tip", "fringe", "eyeLevelFringe", "whiteColor", "irisColor", "blushColor", "mouthColor"},
				problems
			);
			checkChildren(root, {"feature", "expression"}, problems);
			for (const pugi::xml_node node : root.children("feature")) {
				checkAttributes(node, {"name", "lod"}, problems);
				const auto named = std::ranges::find(kFaceFeatureNames, std::string_view(node.attribute("name").value()));
				if (named == kFaceFeatureNames.end()) {
					problems.add(describe(node) + " is no feature of a face (blush, eyeWhite, iris, glint, lash, brow, mouth, nose, ears)");
					continue;
				}
				face.featureLod[static_cast<size_t>(named - kFaceFeatureNames.begin())] = lodTag(node, "lod", problems);
			}
			face.featureScale = number(root, "featureScale", std::nullopt, problems);
			face.lift = number(root, "lift", std::nullopt, problems);
			face.tip = number(root, "tip", std::nullopt, problems);
			face.fringe = number(root, "fringe", std::nullopt, problems);
			if (root.attribute("eyeLevelFringe")) {
				face.eyeLevelFringe = number(root, "eyeLevelFringe", std::nullopt, problems);
			}
			face.whiteColor = color(root, "whiteColor", problems);
			face.irisColor = color(root, "irisColor", problems);
			face.blushColor = color(root, "blushColor", problems);
			face.mouthColor = color(root, "mouthColor", problems);
			if (!(face.featureScale > 0.0F)) {
				problems.add("<Face>: 'featureScale' is above 0");
			}
			for (const pugi::xml_node node : root.children("expression")) {
				ExpressionDef expression;
				checkAttributes(node, {"name", "eye", "brow", "mouth", "blush"}, problems);
				expression.name = text(node, "name", problems);
				const auto shape = [&](const char* attribute, const auto& names, const char* list) {
					const std::string_view written = node.attribute(attribute).value();
					const auto			   named = std::ranges::find(names, written);
					if (named == names.end()) {
						problems.add(describe(node) + ": '" + attribute + "' is " + list + " (" + std::string(written) + ")");
						return size_t{0};
					}
					return static_cast<size_t>(named - names.begin());
				};
				expression.eye = static_cast<EyeShape>(shape("eye", kEyeShapeNames, "open, closed, happy, lidded, angry, or shut"));
				expression.mouth = static_cast<MouthShape>(shape("mouth", kMouthShapeNames, "smile, small, open, flat, frown, or grimace"));
				const std::vector<float> brow = numbers(node, "brow", 3, problems);
				expression.brow = {brow[0], brow[1], brow[2]};
				expression.blush = number(node, "blush", 0.0F, problems);
				if (expression.blush < 0.0F || expression.blush > 1.0F) {
					problems.add(describe(node) + ": 'blush' is an opacity, 0 to 1");
				}
				if (face.expression(expression.name) != nullptr) {
					problems.add(describe(node) + " is named twice");
				}
				face.expressions.push_back(std::move(expression));
			}
			if (face.expression("content") == nullptr) {
				problems.add("<Face> has an expression named content, the face of a figure nothing gives another");
			}
			return face;
		}

		HairDef readHair(pugi::xml_node root, Problems& problems) {
			HairDef hair;
			checkChildren(root, {"edge", "style", "beards"}, problems);
			const auto readMass = [&](pugi::xml_node massNode, pugi::xml_node owner) {
				checkAttributes(massNode, {"bearing", "elevation", "reach", "radii", "eyeLevelRadii", "lod", "blend"}, problems);
				const std::vector<float> radii = numbers(massNode, "radii", 3, problems);
				const std::vector<float> eyeLevelRadii =
					massNode.attribute("eyeLevelRadii") ? numbers(massNode, "eyeLevelRadii", 3, problems) : radii;
				const float				 reach = number(massNode, "reach", 1.0F, problems);
				const auto				 aboveZero = [](float radius) { return radius > 0.0F; };
				if (!std::ranges::all_of(radii, aboveZero) || !std::ranges::all_of(eyeLevelRadii, aboveZero)) {
					problems.add(describe(owner) + ": a <mass>'s three radii are above 0");
				}
				if (!(reach > 0.0F)) {
					problems.add(describe(owner) + ": a <mass>'s 'reach' is above 0");
				}
				return HairMassDef{
					.bearing = number(massNode, "bearing", std::nullopt, problems),
					.elevation = number(massNode, "elevation", std::nullopt, problems),
					.reach = reach,
					.radii = {radii[0], radii[1], radii[2]},
					.eyeLevelRadii = {eyeLevelRadii[0], eyeLevelRadii[1], eyeLevelRadii[2]},
					.lod = lodTag(massNode, "lod", problems),
					.blend = flag(massNode, "blend", problems),
				};
			};
			for (const pugi::xml_node node : root.children("edge")) {
				HairEdgeDef edge;
				checkAttributes(node, {"name"}, problems);
				checkChildren(node, {"at"}, problems);
				edge.name = text(node, "name", problems);
				for (const pugi::xml_node row : node.children("at")) {
					checkAttributes(row, {"bearing", "low"}, problems);
					edge.rows.emplace_back(number(row, "bearing", std::nullopt, problems), number(row, "low", std::nullopt, problems));
				}
				const bool ascending = std::ranges::adjacent_find(edge.rows, [](glm::vec2 first, glm::vec2 second) { return second.x <= first.x; }) ==
									   edge.rows.end();
				if (edge.rows.size() < 2 || !ascending || edge.rows.front().x != 0.0F || edge.rows.back().x != 180.0F) {
					problems.add(describe(node) + " has rows of ascending bearing, the first at 0 and the last at 180");
				}
				if (std::ranges::any_of(hair.edges, [&](const HairEdgeDef& other) { return other.name == edge.name; })) {
					problems.add(describe(node) + " is named twice");
				}
				hair.edges.push_back(std::move(edge));
			}
			for (const pugi::xml_node node : root.children("style")) {
				HairStyleDef style;
				checkAttributes(node, {"name", "label", "ears", "weight", "beard"}, problems);
				checkChildren(node, {"cover", "shadow", "edgeLine", "marks", "shine", "mass", "fall"}, problems);
				style.name = text(node, "name", problems);
				style.label = node.attribute("label").as_string(style.name.c_str());
				style.ears = flag(node, "ears", problems);
				style.weight = number(node, "weight", 1.0F, problems);
				if (style.weight < 0.0F) {
					problems.add(describe(node) + ": 'weight' is 0 or more");
				}
				style.beard = !node.attribute("beard") || flag(node, "beard", problems);
				if (const pugi::xml_node cover = node.child("cover")) {
					checkAttributes(cover, {"edge", "lod", "skinTint", "partDrop"}, problems);
					style.coverHairShare = number(cover, "skinTint", 1.0F, problems);
					if (style.coverHairShare < 0.0F || style.coverHairShare > 1.0F) {
						problems.add(describe(node) + ": a <cover>'s 'skinTint' is a share of the hair's colour, 0 to 1");
					}
					style.partDrop = number(cover, "partDrop", 0.0F, problems);
					const std::string edge = text(cover, "edge", problems);
					const auto		  found = std::ranges::find(hair.edges, edge, &HairEdgeDef::name);
					if (found == hair.edges.end()) {
						problems.add(describe(node) + ": '" + edge + "' is no <edge> written before it");
					} else {
						style.edge = static_cast<size_t>(found - hair.edges.begin());
					}
					style.coverLod = lodTag(cover, "lod", problems);
				}
				const auto part = [&](const char* element, bool& has, float& lod) {
					const pugi::xml_node written = node.child(element);
					checkAttributes(written, {"lod"}, problems);
					has = static_cast<bool>(written);
					lod = lodTag(written, "lod", problems);
					if (has && !style.edge.has_value()) {
						problems.add(describe(node) + ": <" + element + "> is drawn on a <cover>");
					}
				};
				part("shadow", style.shadow, style.shadowLod);
				part("edgeLine", style.edgeLine, style.edgeLineLod);
				part("shine", style.shine, style.shineLod);
				if (const pugi::xml_node marks = node.child("marks")) {
					checkAttributes(marks, {"kind", "lod"}, problems);
					const std::string_view kind = marks.attribute("kind").value();
					const auto			   named = std::ranges::find(kHairMarkNames, kind);
					if (named == kHairMarkNames.end()) {
						problems.add(describe(node) + ": a <marks> 'kind' is radial, side, centre, or whorl (" + std::string(kind) + ")");
					} else {
						style.marks = static_cast<HairMarks>(1 + (named - kHairMarkNames.begin()));
					}
					style.marksLod = lodTag(marks, "lod", problems);
					if (!style.edge.has_value()) {
						problems.add(describe(node) + ": <marks> is drawn on a <cover>");
					}
				}
				for (const pugi::xml_node massNode : node.children("mass")) {
					style.masses.push_back(readMass(massNode, node));
				}
				if (const pugi::xml_node fallNode = node.child("fall")) {
					HairFallDef fall;
					checkAttributes(fallNode, {"length", "lod"}, problems);
					checkChildren(fallNode, {"key"}, problems);
					fall.length = number(fallNode, "length", std::nullopt, problems);
					fall.lod = lodTag(fallNode, "lod", problems);
					for (const pugi::xml_node key : fallNode.children("key")) {
						checkAttributes(key, {"at", "width", "depth"}, problems);
						fall.keys.push_back({
							.at = number(key, "at", std::nullopt, problems),
							.width = number(key, "width", std::nullopt, problems),
							.depth = number(key, "depth", std::nullopt, problems),
						});
					}
					const bool ordered = std::ranges::adjacent_find(fall.keys, [](const HairFallKeyDef& first, const HairFallKeyDef& second) {
											 return second.at <= first.at;
										 }) == fall.keys.end();
					if (fall.keys.size() < 2 || !ordered || fall.keys.front().at != 0.0F || fall.keys.back().at != 1.0F) {
						problems.add(describe(node) + ": a <fall> has two or more <key>s of ascending 'at', the first at 0 and the last at 1");
					}
					if (!(fall.length > 0.0F) || std::ranges::any_of(fall.keys, [](const HairFallKeyDef& key) { return !(key.width > 0.0F && key.depth > 0.0F); })) {
						problems.add(describe(node) + ": a <fall>'s 'length' and its keys' 'width' and 'depth' are above 0");
					}
					style.fall = std::move(fall);
				}
				if (hair.style(style.name) != nullptr) {
					problems.add(describe(node) + " is named twice");
				}
				hair.styles.push_back(std::move(style));
			}
			if (hair.styles.empty()) {
				problems.add("<Hair> has at least one <style>");
			}
			if (!hair.styles.empty() && std::ranges::none_of(hair.styles, [](const HairStyleDef& style) { return style.weight > 0.0F; })) {
				problems.add("<Hair> has a <style> whose 'weight' is above 0, or nobody could be rolled one");
			}

			const pugi::xml_node beards = root.child("beards");
			if (!beards) {
				problems.add("<Hair> has a <beards>");
				return hair;
			}
			checkAttributes(beards, {"chance", "fullShare"}, problems);
			checkChildren(beards, {"stubble", "full"}, problems);
			hair.beards.chance = number(beards, "chance", std::nullopt, problems);
			hair.beards.fullShare = number(beards, "fullShare", std::nullopt, problems);
			if (hair.beards.chance < 0.0F || hair.beards.chance > 1.0F || hair.beards.fullShare < 0.0F || hair.beards.fullShare > 1.0F) {
				problems.add("<beards>: 'chance' and 'fullShare' are shares, 0 to 1");
			}
			const auto readBeard = [&](const char* element, BeardDef& beard) {
				const pugi::xml_node node = beards.child(element);
				if (!node) {
					problems.add(std::string("<beards> has a <") + element + ">");
					return;
				}
				checkAttributes(node, {"halfWidth", "top", "dip", "eyeLevelDip", "drop", "taper", "hairShare", "lod"}, problems);
				checkChildren(node, {"mass"}, problems);
				beard.halfWidth = number(node, "halfWidth", std::nullopt, problems);
				beard.top = number(node, "top", std::nullopt, problems);
				beard.dip = number(node, "dip", 0.0F, problems);
				beard.eyeLevelDip = number(node, "eyeLevelDip", 0.0F, problems);
				beard.drop = number(node, "drop", std::nullopt, problems);
				beard.taper = number(node, "taper", 0.0F, problems);
				beard.hairShare = number(node, "hairShare", 1.0F, problems);
				beard.lod = lodTag(node, "lod", problems);
				if (!(beard.halfWidth > 0.0F && beard.halfWidth <= 120.0F) || !(beard.drop > 0.0F)) {
					problems.add(describe(node) + ": 'halfWidth' is above 0 and no more than 120, and 'drop' is above 0");
				}
				if (beard.taper < 0.0F || beard.taper >= 1.0F || beard.hairShare < 0.0F || beard.hairShare > 1.0F) {
					problems.add(describe(node) + ": 'taper' is from 0 to under 1 and 'hairShare' from 0 to 1");
				}
				for (const pugi::xml_node massNode : node.children("mass")) {
					// A beard's mass is drawn behind the head at every turn, where a blended rim means nothing, and not at all
					// at eye level.
					for (const char* unread : {"blend", "eyeLevelRadii"}) {
						if (massNode.attribute(unread)) {
							problems.add(describe(node) + ": a beard's <mass> takes no '" + unread + "'");
						}
					}
					beard.masses.push_back(readMass(massNode, node));
				}
			};
			readBeard("stubble", hair.beards.stubble);
			readBeard("full", hair.beards.full);
			return hair;
		}

		// ─── Across the files ────────────────────────────────────────────────────────────────────────────

		void checkAcrossFiles(const FigureDef& figure, Problems& problems) {
			const SkeletonDef& skeleton = figure.skeleton;

			problems.field = "body";
			std::vector<bool> hasPart(skeleton.boneCount(), false);
			// A spine key is placed by the spine's length, the base body's here as in the body every figure draws.
			const float spine = resolveBody(figure, figure.body.base).value(skeleton.spineLength);
			for (const BodyPartDef& part : figure.body.parts) {
				const std::optional<size_t> bone = skeleton.boneIndex(part.bone);
				const std::string			where = "<part bone=\"" + part.bone + "\">";
				if (!bone.has_value()) {
					problems.add(where + ": the skeleton has no such bone");
					continue;
				}
				if (hasPart[*bone]) {
					problems.add(where + " is written twice");
				}
				hasPart[*bone] = true;
				float previous = -1.0F;
				for (const SectionKeyDef& key : part.keys) {
					if (key.spineShare.has_value() && *bone != SkeletonDef::kSpineBone) {
						problems.add(where + ": only the spine's part places a key by 'spine'");
					}
					const float at = key.spineShare.has_value() ? (skeleton.spineBelow + *key.spineShare * spine) / (skeleton.spineBelow + spine) : key.at;
					if (at < 0.0F || at > 1.0F || at <= previous) {
						problems.add(where + ": its keys run from 0 to 1 in ascending order");
					}
					previous = at;
				}
			}
			for (size_t bone = 0; bone < hasPart.size(); ++bone) {
				if (!hasPart[bone]) {
					const std::string name = bone == SkeletonDef::kSpineBone ? skeleton.spineBone
											 : bone == SkeletonDef::kNeckBone ? skeleton.neckBone
																			  : skeleton.limbs[(bone - 2) / 3].bones[(bone - 2) % 3].name;
					problems.add("the bone '" + name + "' has no <part>");
				}
			}
			if (figure.hair.style(figure.body.base.hairStyle) == nullptr) {
				problems.add("<base>: '" + figure.body.base.hairStyle + "' is no hair style");
			}
			// A lying figure rests on its back, at the height the body's backDepth gives (FigurePose).
			const bool lies = std::ranges::any_of(figure.clips, [](const ClipDef& clip) { return clip.lying; });
			if (lies && std::ranges::none_of(figure.body.named, [](const NamedBodyValue& value) { return value.name == "backDepth"; })) {
				problems.add("a clip is lying, so the body names a value 'backDepth'");
			}
			// A seated figure rests on its thighs, at the height the body's thighTop gives.
			const bool sits = std::ranges::any_of(figure.clips, [](const ClipDef& clip) { return clip.seated; });
			if (sits && std::ranges::none_of(figure.body.named, [](const NamedBodyValue& value) { return value.name == "thighTop"; })) {
				problems.add("a clip is seated, so the body names a value 'thighTop'");
			}
			// A figure is drawn with a load in its arms in both clips or neither (FigureDrawing): walking with it and
			// standing with it, the arms held under it.
			const ClipDef* carry = figure.clip("carry");
			const ClipDef* hold = figure.clip("hold");
			if ((carry != nullptr) != (hold != nullptr)) {
				problems.add("the clips 'carry' and 'hold' come together: a figure that walks with a load stands with it");
			}
			for (const ClipDef* holding : {carry, hold}) {
				if (holding != nullptr && holding->hands != ClipHands::Holding) {
					problems.add("the clip '" + holding->name + "' has hands=\"holding\"");
				}
			}

			problems.field = "skeleton";
			std::set<std::string> known;
			for (const std::string_view length : kBodyLengthNames) {
				known.emplace(length);
			}
			for (const NamedBodyValue& value : figure.body.named) {
				known.insert(value.name);
			}
			for (const SkeletonLimbDef& limb : skeleton.limbs) {
				for (const SkeletonBoneDef& bone : limb.bones) {
					checkTermNames(bone.seam, known, "<bone name=\"" + bone.name + "\">: 'seam'", problems);
				}
			}

			problems.field = "clips";
			for (const ClipDef& clip : figure.clips) {
				if (!clip.expression.empty() && figure.face.expression(clip.expression) == nullptr) {
					problems.add("<clip name=\"" + clip.name + "\">: '" + clip.expression + "' is no expression of the face");
				}
			}
			if (figure.clip(kStandClip) == nullptr) {
				problems.add("<Clips> has a clip named stand, the pose of a figure doing nothing");
			}
			for (const PostureDef& posture : figure.postures) {
				if (!posture.expression.empty() && figure.face.expression(posture.expression) == nullptr) {
					problems.add("<posture name=\"" + posture.name + "\">: '" + posture.expression + "' is no expression of the face");
				}
			}
		}

		// ─── Garments ────────────────────────────────────────────────────────────────────────────────────

		/// "0.985,-32 0.86,0": pairs of fraction and bearing.
		std::vector<glm::vec2> decalPoints(pugi::xml_node node, Problems& problems) {
			std::vector<glm::vec2> points;
			bool				   clean = true;
			for (const std::string& pair : splitNames(node.attribute("points").as_string())) {
				const size_t			   comma = pair.find(',');
				const std::optional<float> fraction = parseConfigNumber(std::string_view(pair).substr(0, comma));
				const std::optional<float> bearing =
					comma == std::string::npos ? std::nullopt : parseConfigNumber(std::string_view(pair).substr(comma + 1));
				clean = clean && fraction.has_value() && bearing.has_value();
				points.emplace_back(fraction.value_or(0.0F), bearing.value_or(0.0F));
			}
			if (!clean || points.size() < 2) {
				problems.add(describe(node) + ": 'points' is two or more fraction,bearing pairs (" + node.attribute("points").as_string() + ")");
			}
			return points;
		}

		GarmentDecalDef readDecal(pugi::xml_node node, const GarmentDef& garment, Problems& problems) {
			GarmentDecalDef		   decal;
			const std::string_view element = node.name();
			decal.kind = element == "patch" ? DecalKind::Patch : element == "ring" ? DecalKind::Ring : DecalKind::Line;
			const std::string named = text(node, "color", problems);
			if (named == "skin") {
				decal.colorSource = DecalColorSource::Skin;
			} else if (const std::optional<size_t> index = garment.colorIndex(named); index.has_value()) {
				decal.garmentColor = *index;
			} else if (const std::optional<cedar::Color> fixed = parseRgbHexColor(named); fixed.has_value()) {
				decal.colorSource = DecalColorSource::Fixed;
				decal.fixedColor = *fixed;
			} else if (!named.empty()) {
				problems.add(describe(node) + ": '" + named + "' is none of the garment's colours, skin, or #RRGGBB");
			}
			decal.lod = lodTag(node, "lod", problems);
			switch (decal.kind) {
				case DecalKind::Line:
					checkAttributes(node, {"color", "width", "points", "lod"}, problems);
					decal.width = number(node, "width", std::nullopt, problems);
					decal.points = decalPoints(node, problems);
					break;
				case DecalKind::Patch:
					checkAttributes(node, {"color", "points", "rim", "lod"}, problems);
					decal.rim = flag(node, "rim", problems);
					decal.points = decalPoints(node, problems);
					if (decal.points.size() < 3) {
						problems.add("<patch> has at least three points");
					}
					break;
				case DecalKind::Ring:
					checkAttributes(node, {"color", "width", "at", "lod"}, problems);
					decal.width = number(node, "width", std::nullopt, problems);
					decal.ringAt = number(node, "at", std::nullopt, problems);
					break;
			}
			if (decal.kind != DecalKind::Patch && !(decal.width > 0.0F)) {
				problems.add(describe(node) + ": 'width' is above 0");
			}
			return decal;
		}

		/// The decals written inside `parent`, each tagged the larger of its own lod and `parentLod`.
		std::vector<GarmentDecalDef> readDecals(pugi::xml_node parent, const GarmentDef& garment, float parentLod, Problems& problems) {
			std::vector<GarmentDecalDef> decals;
			for (const pugi::xml_node node : parent.children()) {
				const std::string_view element = node.name();
				if (element == "line" || element == "patch" || element == "ring") {
					decals.push_back(readDecal(node, garment, problems));
					decals.back().lod = std::max(decals.back().lod, parentLod);
				}
			}
			return decals;
		}

		std::string listed(std::span<const std::string_view> names) {
			std::string list;
			for (const std::string_view name : names) {
				list += (list.empty() ? "" : ", ") + std::string(name);
			}
			return list;
		}

		/// Whether `written` can name a branch of the tree of garment types: no small letter first, and one space between two
		/// words. An alphabet that isn't a to z is let be.
		bool isTypeName(std::string_view written) {
			return !written.empty() && !(written.front() >= 'a' && written.front() <= 'z') && written.front() != ' ' && written.back() != ' ' &&
				   written.find("  ") == std::string_view::npos;
		}

		/// Where a garment is worn, and its place in the tree of types (FigureDef.h).
		void readWhereWorn(pugi::xml_node node, GarmentDef& garment, Problems& problems) {
			const std::vector<std::string> slots = splitNames(node.attribute("wornIn").as_string());
			for (const std::string& name : slots) {
				const auto found = std::ranges::find(kClothingSlotNames, name);
				if (found == kClothingSlotNames.end()) {
					problems.add("<garment>: 'wornIn' has '" + name + "', which is none of " + listed(kClothingSlotNames));
					continue;
				}
				const auto slot = static_cast<ClothingSlot>(std::distance(kClothingSlotNames.begin(), found));
				if (std::ranges::find(garment.wornIn, slot) != garment.wornIn.end()) {
					problems.add("<garment>: 'wornIn' has '" + name + "' twice");
					continue;
				}
				garment.wornIn.push_back(slot);
			}
			garment.onBack = flag(node, "onBack", problems);
			garment.armour = flag(node, "armour", problems);
			if (slots.empty() && !garment.onBack) {
				problems.add("<garment> needs a 'wornIn', or onBack=\"true\"");
				return;
			}

			const pugi::xml_attribute type = node.attribute("type");
			if (!type) {
				return;
			}
			if (slots.empty()) {
				problems.add("<garment>: a garment with no 'wornIn' is in no slot's tree of types, so it has no 'type'");
				return;
			}
			std::string_view left = type.value();
			for (bool more = true; more;) {
				const size_t		   slash = left.find('/');
				const std::string_view name = left.substr(0, slash);
				if (!isTypeName(name)) {
					problems.add(
						"<garment>: 'type' is names with a / between two, each starting with a capital, as in Coats/Bulletproof Coats ('" +
						std::string(type.value()) + "')"
					);
					garment.type.clear();
					return;
				}
				garment.type.emplace_back(name);
				more = slash != std::string_view::npos;
				left.remove_prefix(more ? slash + 1 : left.size());
			}
		}

		std::vector<GarmentEffectDef> readEffects(pugi::xml_node garmentNode, Problems& problems) {
			std::vector<GarmentEffectDef> effects;
			for (const pugi::xml_node node : garmentNode.children("effect")) {
				checkAttributes(node, {"name", "value"}, problems);
				GarmentEffectDef effect{.name = text(node, "name", problems), .value = number(node, "value", std::nullopt, problems)};
				if (std::ranges::find(effects, effect.name, &GarmentEffectDef::name) != effects.end()) {
					problems.add("<garment> has two " + describe(node));
				}
				effects.push_back(std::move(effect));
			}
			return effects;
		}

		std::vector<GarmentColorDef> readColors(pugi::xml_node garmentNode, Problems& problems) {
			std::vector<GarmentColorDef> colors;
			for (const pugi::xml_node node : garmentNode.children("color")) {
				checkAttributes(node, {"name", "value", "shade"}, problems);
				if (!node.text().empty()) {
					problems.add(describe(node) + " has text in it (" + node.text().as_string() + "), which colours nothing");
				}
				GarmentColorDef named{.name = text(node, "name", problems), .value = {}, .shade = std::nullopt};
				if (colors.empty()) {
					if (named.name != "main") {
						problems.add(describe(node) + ": the first of a garment's colours is main");
					} else if (node.attribute("value") || node.attribute("shade")) {
						problems.add(describe(node) + " is the colour of what the garment is made of, so it has no 'value' and no 'shade'");
					}
				} else if (static_cast<bool>(node.attribute("value")) == static_cast<bool>(node.attribute("shade"))) {
					problems.add(describe(node) + " has a 'shade' of main or a 'value' of its own, one of the two");
				} else if (node.attribute("shade")) {
					named.shade = number(node, "shade", std::nullopt, problems);
					if (!(*named.shade > 0.0F) || *named.shade > 2.0F) {
						problems.add(describe(node) + ": 'shade' is above 0 and at most 2");
					}
				} else {
					named.value = color(node, "value", problems);
				}
				if (std::ranges::any_of(colors, [&](const GarmentColorDef& other) { return other.name == named.name; })) {
					problems.add(describe(node) + " is named twice");
				}
				colors.push_back(std::move(named));
			}
			if (colors.empty()) {
				problems.add("<garment> has colours, the first <color name=\"main\"/>");
			}
			return colors;
		}

		/// How far apart two loosenesses that meet may be written, metres.
		constexpr float kSameLoose = 1.0e-4F;
		// Template units: cloth this near a template's edge reaches it.
		constexpr float kAtEdge = 1.0F;
		constexpr float kDefaultLoose = 0.012F;
		constexpr float kMostLoose = 0.3F;

		std::string slotElement(GarmentSlot slot) {
			return "<slot name=\"" + std::string(slotName(slot)) + "\">";
		}

		using GarmentSlots = std::array<GarmentSlotDef, kGarmentSlotCount>; ///< by GarmentSlot, drawn or not

		bool hasSide(const GarmentSlotDef& slot, SlotSide side) {
			return slot.drawings[static_cast<size_t>(side)].has_value();
		}

		bool isDrawn(const GarmentSlotDef& slot) {
			return hasSide(slot, SlotSide::Front) || hasSide(slot, SlotSide::Back);
		}

		std::string lowered(std::string text) {
			std::ranges::transform(text, text.begin(), [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
			return text;
		}

		/// Every .svg in a garment's folder, and in the folders under it that are no other def's.
		std::vector<std::filesystem::path> drawingsIn(const std::filesystem::path& folder) {
			std::vector<std::filesystem::path> drawings;
			std::error_code					   unreadable; // no folder is no drawings
			for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(folder, unreadable)) {
				if (lowered(entry.path().extension().string()) == ".svg") {
					drawings.push_back(entry.path());
					continue;
				}
				std::error_code notAFolder;
				if (!entry.is_directory(notAFolder)) {
					continue;
				}
				const std::filesystem::directory_iterator inside(entry.path(), notAFolder);
				if (std::ranges::none_of(inside, [](const std::filesystem::directory_entry& file) { return lowered(file.path().extension().string()) == ".xml"; })) {
					std::ranges::move(drawingsIn(entry.path()), std::back_inserter(drawings));
				}
			}
			std::ranges::sort(drawings);
			return drawings;
		}

		/// Reads the drawings beside a garment's file, each named for its slot, into `slots`.
		void readDrawings(const std::filesystem::path& folder, const GarmentDef& garment, GarmentSlots& slots, Problems& problems) {
			std::map<std::string, std::pair<GarmentSlot, SlotSide>> files;
			for (const GarmentSlotDef& slot : slots) {
				for (const SlotSide side : {SlotSide::Front, SlotSide::Back}) {
					files[slotFile(slot.slot, side)] = {slot.slot, side};
				}
			}
			for (const std::filesystem::path& path : drawingsIn(folder)) {
				const std::string name = path.filename().string();
				const auto		  problem = [&](const std::string& message) {
					problems.report.add(Severity::Error, problems.defName, problems.field, message, path.string());
					++problems.count;
				};
				if (path.parent_path() != folder) {
					problem(path.lexically_relative(folder).generic_string() + " isn't read: a garment's drawings go beside its XML file, not in a folder of their own");
					continue;
				}
				const auto found = files.find(name);
				if (found == files.end()) {
					problem(
						files.contains(lowered(name))
							? name + " isn't read: a drawing's name is in lower case, " + lowered(name)
							: name + " is no slot's drawing: one is named for its slot and side, as " + slotFile(GarmentSlot::Body, SlotSide::Front) + " is"
					);
					continue;
				}
				std::optional<std::string> svg = readSvgFile(path);
				if (!svg.has_value()) {
					problem(name + " can't be read");
					continue;
				}
				SlotDrawing drawing;
				drawing.file = name;
				drawing.svg = std::move(*svg);
				std::vector<std::string>	  issues;
				const std::vector<DrawnShape> shapes = readSlotDrawing({.svg = drawing.svg, .file = name, .slot = found->second.first, .colors = garment.colors}, issues);
				for (const std::string& issue : issues) {
					problem(issue);
				}
				GarmentSlotDef& slot = slots[static_cast<size_t>(found->second.first)];
				drawing.drawnFrom = std::numeric_limits<float>::max();
				drawing.drawnTo = std::numeric_limits<float>::lowest();
				for (const DrawnShape& shape : shapes) {
					for (const glm::vec2 corner : shape.triangles) {
						drawing.drawnFrom = std::min(drawing.drawnFrom, std::max(corner.y, 0.0F));
						drawing.drawnTo = std::max(drawing.drawnTo, std::min(corner.y, slotSize(slot.slot).y));
					}
				}
				slot.drawnFrom = std::min(slot.drawnFrom, drawing.drawnFrom);
				slot.drawnTo = std::max(slot.drawnTo, drawing.drawnTo);
				slot.drawings[static_cast<size_t>(found->second.second)] = std::move(drawing);
			}
		}

		/// What a garment's <slot>s say is meant, which would else be warned of.
		struct SlotIntent {
			std::set<GarmentSlot> bare;
			std::set<GarmentSlot> oneSided;
		};

		/// Reads a <slot>'s 'loose', the template's start and end.
		void readLoose(pugi::xml_node node, GarmentSlotDef& slot, Problems& problems) {
			std::string loose = node.attribute("loose").value();
			std::ranges::replace(loose, ',', ' ');
			const std::vector<std::string> values = splitNames(loose.c_str());
			const std::optional<float>	   start = values.empty() ? std::nullopt : parseConfigNumber(values.front());
			const std::optional<float>	   end = values.empty() ? std::nullopt : parseConfigNumber(values.back());
			const size_t				   most = slot.slot == GarmentSlot::Head ? 1 : 2;
			const auto					   held = [](std::optional<float> value) { return value.has_value() && *value >= 0.0F && *value <= kMostLoose; };
			if (values.size() > most || !held(start) || !held(end)) {
				problems.add(
					describe(node) + ": 'loose' is " + (most == 1 ? "one number" : "one number, or two for its start and end,") + " from 0 to 0.3 (" + loose + ")"
				);
			}
			slot.looseStart = start.value_or(kDefaultLoose);
			slot.looseEnd = end.value_or(kDefaultLoose);
		}

		/// Reads a garment's <slot>s onto `slots`, whose drawings are read.
		SlotIntent readSlotRows(pugi::xml_node garmentNode, GarmentSlots& slots, Problems& problems) {
			SlotIntent			  intent;
			std::set<GarmentSlot> written;
			std::set<GarmentSlot> ownLoose;
			for (const pugi::xml_node node : garmentNode.children("slot")) {
				checkAttributes(node, {"name", "loose", "mirror", "back", "sides", "bare"}, problems);
				checkChildren(node, {}, problems);
				const std::string				 name = text(node, "name", problems);
				const std::optional<GarmentSlot> named = slotNamed(name);
				if (!named.has_value()) {
					if (!name.empty()) {
						problems.add(describe(node) + ": there is no slot '" + name + "'");
					}
					continue;
				}
				if (!written.insert(*named).second) {
					problems.add(describe(node) + " is written twice");
					continue;
				}
				GarmentSlotDef& slot = slots[static_cast<size_t>(*named)];
				if (node.attribute("loose")) {
					readLoose(node, slot, problems);
					ownLoose.insert(*named);
				}
				if (flag(node, "bare", problems)) {
					intent.bare.insert(*named);
					if (!otherSideOf(*named).has_value()) {
						problems.add(describe(node) + ": only an arm, a hand, a leg, or a foot is 'bare'");
					} else if (isDrawn(slot) || node.attribute("mirror")) {
						problems.add(describe(node) + " is 'bare' and drawn");
					}
				}
				if (const pugi::xml_attribute mirror = node.attribute("mirror")) {
					const std::optional<GarmentSlot> of = slotNamed(mirror.value());
					if (!of.has_value() || of != otherSideOf(*named)) {
						problems.add(describe(node) + ": 'mirror' is the other side's slot (" + mirror.value() + ")");
					} else if (isDrawn(slot)) {
						problems.add(describe(node) + " mirrors " + mirror.value() + " and has a drawing of its own");
					} else if (!isDrawn(slots[static_cast<size_t>(*of)])) {
						problems.add(describe(node) + " mirrors " + mirror.value() + ", which has no drawing");
					}
					slot.mirrorOf = of;
				}
				if (const pugi::xml_attribute back = node.attribute("back")) {
					if (std::string_view(back.value()) != "plain") {
						problems.add(describe(node) + ": 'back' is plain (" + back.value() + ")");
					} else if (!hasSide(slot, SlotSide::Front) || hasSide(slot, SlotSide::Back)) {
						problems.add(describe(node) + ": a plain back is for a slot with a front drawing and no back one");
					}
					slot.plainBack = true;
				}
				if (const pugi::xml_attribute sides = node.attribute("sides")) {
					const std::string_view only = sides.value();
					intent.oneSided.insert(*named);
					if (only != "front" && only != "back") {
						problems.add(describe(node) + ": 'sides' is front or back (" + std::string(only) + ")");
					} else if (hasSide(slot, SlotSide::Front) != (only == "front") || hasSide(slot, SlotSide::Back) != (only == "back") || slot.plainBack) {
						problems.add(describe(node) + ": 'sides' says only its " + std::string(only) + " is drawn, and that is not what its files hold");
					}
				}
				if (!isDrawn(slot) && !slot.mirrorOf.has_value() && !intent.bare.contains(*named) && !slot.plainBack && !intent.oneSided.contains(*named)) {
					problems.add(describe(node) + " has no drawing, no 'mirror', and is not 'bare'");
				}
			}
			for (GarmentSlotDef& slot : slots) {
				if (!slot.mirrorOf.has_value()) {
					continue;
				}
				const GarmentSlotDef& source = slots[static_cast<size_t>(*slot.mirrorOf)];
				if (!ownLoose.contains(slot.slot)) {
					slot.looseStart = source.looseStart;
					slot.looseEnd = source.looseEnd;
				}
				slot.drawnFrom = source.drawnFrom;
				slot.drawnTo = source.drawnTo;
			}
			return intent;
		}

		/// Reports the slots that don't go together, or are likely not what was meant.
		void checkSlots(const GarmentSlots& slots, const SlotIntent& intent, Problems& problems) {
			for (const GarmentSlotDef& slot : slots) {
				if (hasSide(slot, SlotSide::Front) != hasSide(slot, SlotSide::Back) && !slot.plainBack && !intent.oneSided.contains(slot.slot)) {
					const SlotSide drawn = hasSide(slot, SlotSide::Front) ? SlotSide::Front : SlotSide::Back;
					const SlotSide missing = drawn == SlotSide::Front ? SlotSide::Back : SlotSide::Front;
					problems.warn(
						"there is a " + slotFile(slot.slot, drawn) + " and no " + slotFile(slot.slot, missing) + "; " + slotElement(slot.slot) + " says sides=\"" +
						(drawn == SlotSide::Front ? "front" : "back") + "\" when that is meant"
					);
				}
				const std::optional<GarmentSlot> other = otherSideOf(slot.slot);
				if (other.has_value() && isDrawn(slot) && !intent.bare.contains(*other)) {
					const GarmentSlotDef& across = slots[static_cast<size_t>(*other)];
					if (!isDrawn(across) && !across.mirrorOf.has_value()) {
						problems.warn(
							std::string(slotName(slot.slot)) + " is drawn and " + std::string(slotName(*other)) + " isn't; " + slotElement(*other) + " says mirror=\"" +
							std::string(slotName(slot.slot)) + "\", or bare=\"true\" when that is meant"
						);
					}
				}
			}
			const GarmentSlotDef& body = slots[static_cast<size_t>(GarmentSlot::Body)];
			const GarmentSlotDef& legs = slots[static_cast<size_t>(GarmentSlot::Legs)];
			if (isDrawn(body) && isDrawn(legs)) {
				if (std::abs(legs.looseStart - body.looseEnd) > kSameLoose) {
					problems.add(std::format(
						"{} starts at {:g} and {} ends at {:g}: they meet at the waist, so the two are the same", slotElement(legs.slot), legs.looseStart,
						slotElement(body.slot), body.looseEnd
					));
				}
			}
			// A plain back is as its front is, and what the front is told isn't said of it again.
			const auto drawingOf = [](const GarmentSlotDef& slot, SlotSide side) -> const std::optional<SlotDrawing>& {
				return slot.drawings[slot.plainBack ? 0 : static_cast<size_t>(side)];
			};
			const auto unread = [](const std::optional<SlotDrawing>& drawing) { return drawing.has_value() && drawing->drawnFrom > drawing->drawnTo; };
			for (const SlotSide side : {SlotSide::Front, SlotSide::Back}) {
				const std::optional<SlotDrawing>& skirt = drawingOf(legs, side);
				const std::optional<SlotDrawing>& waist = drawingOf(body, side);
				const bool						  plain = side == SlotSide::Back && legs.plainBack;
				if (!skirt.has_value() || unread(skirt)) {
					continue;
				}
				if (skirt->drawnFrom >= kAtEdge) {
					if (!plain) {
						problems.warn(std::format("{} starts at y {:g}: start it at 0, or there is a gap at the waist, or body's cloth hides its top", skirt->file, skirt->drawnFrom));
					}
				} else if (!unread(waist) && (!waist.has_value() || waist->drawnTo <= kBodyCrotch - kAtEdge) && !(plain && (body.plainBack || !isDrawn(body)))) {
					problems.warn(
						skirt->file + " has cloth at its top, and " + (waist.has_value() ? waist->file : slotFile(body.slot, side)) +
						" has none at its bottom: what is worn under it at the waist shows over it"
					);
				}
			}
		}

		/// The slots a garment is drawn on: the drawings beside its file, and what its <slot>s say of them
		/// (garment-slots.md, sections 1 and 10).
		void readSlots(pugi::xml_node garmentNode, const std::filesystem::path& folder, GarmentDef& garment, Problems& problems) {
			GarmentSlots slots;
			for (size_t index = 0; index < slots.size(); ++index) {
				slots[index] = {
					.slot = static_cast<GarmentSlot>(index),
					.looseStart = kDefaultLoose,
					.looseEnd = kDefaultLoose,
					.mirrorOf = std::nullopt,
					.drawings = {},
					.drawnFrom = std::numeric_limits<float>::max(),
					.drawnTo = std::numeric_limits<float>::lowest(),
					.cuts = {},
				};
			}
			readDrawings(folder, garment, slots, problems);
			const SlotIntent intent = readSlotRows(garmentNode, slots, problems);
			checkSlots(slots, intent, problems);
			for (GarmentSlotDef& slot : slots) {
				if (isDrawn(slot) || slot.mirrorOf.has_value()) {
					garment.slots.push_back(std::move(slot));
				}
			}
		}

		/// The def's <detailLevels> and the <tessellation> lists cut for them, one entry a level.
		void readLevels(pugi::xml_node defNode, FigureDef& figure, Problems& problems) {
			const std::string				  written = defNode.child_value("detailLevels");
			std::optional<std::vector<float>> levels = parseDetailLevels(written);
			if (!defNode.child("detailLevels") || !levels.has_value()) {
				problems.add(std::string("a def with a <figure> has a <detailLevels>, which must list ") + kDetailLevelsRule + " (" + written + ")");
				return;
			}
			figure.detailLevels = std::move(*levels);
			if (std::ranges::find(figure.detailLevels, kReferencePixelsPerMeter) == figure.detailLevels.end()) {
				problems.add("<detailLevels> lists the reference density, 24, which the selection outline is cut at (" + written + ")");
			}

			const pugi::xml_node node = defNode.child("figure").child("tessellation");
			if (!node) {
				problems.add("<figure> has a <tessellation>");
				return;
			}
			checkAttributes(
				node, {"ringPoints", "roundEndRings", "midStations", "lumpPoints", "coverColumns", "coverRows", "clothColumns", "clothSteps", "clothCurve"}, problems
			);
			const auto listOf = [&](const char* attribute, auto least, auto most, const char* what, const auto& parse) {
				std::string text = node.attribute(attribute).as_string();
				std::ranges::replace(text, ',', ' ');
				std::vector<decltype(least)> values;
				bool						 clean = true;
				for (const std::string& item : splitNames(text.c_str())) {
					const auto value = parse(item);
					clean = clean && value.has_value() && *value >= least && *value <= most;
					values.push_back(value.value_or(least));
				}
				if (!clean || values.size() != figure.detailLevels.size()) {
					problems.add(std::format(
						"<tessellation>: '{}' is one {} a detail level ({}), each {} to {} ({})", attribute, what, figure.detailLevels.size(), least, most, text
					));
					values.assign(figure.detailLevels.size(), least);
				}
				return values;
			};
			const auto list = [&](const char* attribute, int least, int most) {
				return listOf(attribute, least, most, "whole number", [](const std::string& item) { return parseConfigInteger(item); });
			};
			figure.tessellation = {
				.ringPoints = list("ringPoints", 4, 32),
				.roundEndRings = list("roundEndRings", 0, 4),
				.midStations = list("midStations", 0, 4),
				.lumpPoints = list("lumpPoints", 6, 48),
				.coverColumns = list("coverColumns", 4, 90),
				.coverRows = list("coverRows", 1, 6),
				.clothColumns = list("clothColumns", 1, 16),
				.clothSteps = list("clothSteps", 0, 2),
				.clothCurve = listOf("clothCurve", kFinestClothCurve, 20.0F, "number", [](const std::string& item) { return parseConfigNumber(item); }),
			};
		}

	} // namespace

	std::vector<std::string> figureFileNames(pugi::xml_node defNode) {
		std::vector<std::string> names;
		const pugi::xml_node	 figure = defNode.child("figure");
		for (const char* attribute : {"skeleton", "body", "clips", "face", "hair"}) {
			if (const std::string name = figure.attribute(attribute).as_string(); !name.empty()) {
				names.push_back(name);
			}
		}
		return names;
	}

	std::shared_ptr<const FigureDef>
	loadFigure(pugi::xml_node defNode, const std::filesystem::path& folder, const std::string& defName, ValidationReport& report) {
		const pugi::xml_node figureNode = defNode.child("figure");
		Problems			 problems{.report = report, .defName = defName, .field = "figure", .file = {}};
		auto				 figure = std::make_shared<FigureDef>();

		checkAttributes(figureNode, {"skeleton", "body", "clips", "face", "hair", "shade"}, problems);
		figure->shade = number(figureNode, "shade", std::nullopt, problems);
		if (figure->shade <= 0.0F || figure->shade > 1.0F) {
			problems.add("<figure>: 'shade' is above 0 and at most 1");
		}
		checkChildren(figureNode, {"tessellation"}, problems);
		readLevels(defNode, *figure, problems);

		// Each file under its root; a file that cannot be read stops the figure, since the others read names from it.
		struct File {
			const char*		   attribute;
			const char*		   root;
			pugi::xml_document document;
			pugi::xml_node	   node;
		};
		std::array<File, 5> files = {{{"skeleton", "Skeleton", {}, {}}, {"body", "Body", {}, {}}, {"clips", "Clips", {}, {}}, {"face", "Face", {}, {}}, {"hair", "Hair", {}, {}}}};
		for (File& file : files) {
			const std::string name = figureNode.attribute(file.attribute).as_string();
			if (name.empty()) {
				problems.add(std::string("<figure> names its ") + file.attribute + " file");
				continue;
			}
			const std::filesystem::path path = (folder / name).lexically_normal();
			const std::filesystem::path back = path.lexically_relative(folder.lexically_normal());
			if (back.empty() || *back.begin() == "..") {
				problems.add(std::string("the ") + file.attribute + " file is outside the def's folder (" + name + ")");
				continue;
			}
			std::vector<std::string> errors;
			file.node = readRootElement(file.document, path, file.root, name, errors);
			for (const std::string& error : errors) {
				problems.file = path.string();
				problems.add(error);
				problems.file.clear();
			}
		}
		if (problems.count > 0) {
			return nullptr;
		}

		const auto readFile = [&](size_t index) {
			problems.field = files[index].attribute;
			problems.file = (folder / figureNode.attribute(files[index].attribute).as_string()).lexically_normal().string();
			return files[index].node;
		};
		figure->skeleton = readSkeleton(readFile(0), problems);
		figure->body = readBody(readFile(1), problems);
		// The clips read the skeleton's limbs by name, so a skeleton with problems stops here.
		if (problems.count > 0) {
			return nullptr;
		}
		figure->clips = readClips(readFile(2), figure->skeleton, problems);
		figure->postures = readPostures(readFile(2), figure->skeleton, figure->clips, problems);
		figure->face = readFace(readFile(3), problems);
		figure->hair = readHair(readFile(4), problems);
		problems.file.clear();
		if (problems.count > 0) {
			return nullptr;
		}
		checkAcrossFiles(*figure, problems);

		problems.field = "outfit";
		for (const pugi::xml_node outfitNode : defNode.children("outfit")) {
			OutfitDef outfit;
			checkAttributes(outfitNode, {"name", "under"}, problems);
			checkChildren(outfitNode, {"wear"}, problems);
			outfit.name = text(outfitNode, "name", problems);
			outfit.under = flag(outfitNode, "under", problems);
			if (outfit.under && std::ranges::any_of(figure->outfits, &OutfitDef::under)) {
				problems.add(describe(outfitNode) + ": one outfit has 'under' at most");
			}
			for (const pugi::xml_node wearNode : outfitNode.children("wear")) {
				checkAttributes(wearNode, {"garment", "material"}, problems);
				checkChildren(wearNode, {}, problems);
				if (const pugi::xml_attribute material = wearNode.attribute("material"); material && *material.value() == '\0') {
					problems.add(describe(wearNode) + " has an empty 'material'; leave it out for the usual one");
				}
				OutfitWearDef wear{.garment = text(wearNode, "garment", problems), .material = wearNode.attribute("material").as_string()};
				if (std::ranges::any_of(outfit.wears, [&](const OutfitWearDef& earlier) { return earlier.garment == wear.garment; })) {
					problems.add(describe(outfitNode) + " wears " + wear.garment + " twice");
				}
				outfit.wears.push_back(std::move(wear));
			}
			if (figure->outfit(outfit.name) != nullptr) {
				problems.add(describe(outfitNode) + " is named twice");
			}
			figure->outfits.push_back(std::move(outfit));
		}
		problems.field = "postures";
		const auto tables = defNode.children("postures");
		if (std::distance(tables.begin(), tables.end()) > 1) {
			problems.add("<figure> has one <postures> at most");
		}
		if (const pugi::xml_node table = defNode.child("postures")) {
			checkAttributes(table, {}, problems);
			checkChildren(table, {"when"}, problems);
			for (const pugi::xml_node node : table.children("when")) {
				checkAttributes(node, {"asleep", "episode", "band", "feeling", "withinGameMinutes", "posture"}, problems);
				std::string row = "<when";
				for (const pugi::xml_attribute attribute : node.attributes()) {
					row += std::string(" ") + attribute.name() + "=\"" + attribute.value() + "\"";
				}
				row += ">";
				PostureRuleDef rule{
					.band = node.attribute("band").as_string(),
					.feeling = node.attribute("feeling").as_string(),
					.withinGameMinutes = number(node, "withinGameMinutes", 0.0F, problems),
					.posture = node.attribute("posture").as_string(),
				};
				if (rule.feeling.empty() ? static_cast<bool>(node.attribute("withinGameMinutes")) : !(rule.withinGameMinutes > 0.0F)) {
					problems.add(row + " has a 'feeling' and a 'withinGameMinutes' above 0, or neither");
				}
				if (node.attribute("asleep")) {
					rule.asleep = flag(node, "asleep", problems);
				}
				if (node.attribute("episode")) {
					rule.episode = flag(node, "episode", problems);
				}
				if (!node.attribute("posture")) {
					problems.add(row + " has a 'posture': none, or a <posture> of the figure's clips");
				} else if (rule.posture == "none") {
					rule.posture.clear();
				} else if (figure->posture(rule.posture) == nullptr) {
					problems.add("<when posture=\"" + rule.posture + "\"> is none, or a <posture> of the figure's clips");
				}
				// The first matching row wins, so a row is dead when one before it matches whenever it would: the same
				// row again, or any row after one with no condition.
				const bool reached = std::ranges::none_of(figure->postureRules, [&](const PostureRuleDef& before) {
					return (!before.asleep.has_value() || before.asleep == rule.asleep) && (!before.episode.has_value() || before.episode == rule.episode) &&
						   (before.band.empty() || before.band == rule.band) &&
						   (before.feeling.empty() || (before.feeling == rule.feeling && before.withinGameMinutes >= rule.withinGameMinutes));
				});
				if (!reached) {
					problems.add(row + " is never reached: a <when> before it matches whenever it would");
				}
				figure->postureRules.push_back(std::move(rule));
			}
		}

		problems.field = "wardrobe";
		const auto wardrobes = defNode.children("wardrobe");
		if (std::distance(wardrobes.begin(), wardrobes.end()) > 1) {
			problems.add("<figure> has one <wardrobe> at most");
		}
		if (const pugi::xml_node wardrobe = defNode.child("wardrobe")) {
			checkAttributes(wardrobe, {}, problems);
			checkChildren(wardrobe, {"start", "materials"}, problems);
			for (const pugi::xml_node node : wardrobe.children("start")) {
				checkAttributes(node, {"outfit", "weight"}, problems);
				WardrobeStartDef start{.outfit = text(node, "outfit", problems), .weight = number(node, "weight", 1.0F, problems)};
				if (figure->outfit(start.outfit) == nullptr) {
					problems.add("<start outfit=\"" + start.outfit + "\"> is none of the figure's outfits");
				}
				if (!(start.weight > 0.0F)) {
					problems.add("<start outfit=\"" + start.outfit + "\">: 'weight' is above 0");
				}
				figure->wardrobe.starts.push_back(std::move(start));
			}
			for (const pugi::xml_node node : wardrobe.children("materials")) {
				checkAttributes(node, {"garment", "values"}, problems);
				WardrobeMaterialsDef materials{.garment = text(node, "garment", problems), .values = splitNames(node.attribute("values").as_string())};
				const std::string	 where = "<materials garment=\"" + materials.garment + "\">";
				if (materials.values.empty()) {
					problems.add(where + " has 'values', one item or more");
				}
				if (std::ranges::any_of(figure->wardrobe.materials, [&](const WardrobeMaterialsDef& other) { return other.garment == materials.garment; })) {
					problems.add(where + " is there twice");
				}
				figure->wardrobe.materials.push_back(std::move(materials));
			}
		}
		return problems.count == 0 ? figure : nullptr;
	}

	namespace {
		/// A garment is a thing somebody holds, stores, and owns, so its def is an item of one kind.
		void checkGarmentItem(pugi::xml_node defNode, Problems& problems) {
			std::string			 wrong;
			const auto			 also = [&wrong](const std::string& fault) { wrong += (wrong.empty() ? "" : ", ") + fault; };
			const pugi::xml_node item = defNode.child("item");
			if (!item) {
				also("it has no <item>");
			} else if (const unsigned stackSize = item.child("stackSize").text().as_uint(1); stackSize != 1) {
				also("its <stackSize> is " + std::to_string(stackSize));
			}
			if (const std::string category = defNode.child_value("category"); itemCategoryFromName(category) != ItemCategory::Clothing) {
				also(category.empty() ? "it has no <category>" : "its <category> is " + category);
			}
			if (const unsigned hands = defNode.child("handsRequired").text().as_uint(1); hands != 1) {
				also("its <handsRequired> is " + std::to_string(hands));
			}
			if (!wrong.empty()) {
				problems.add("a garment is an item of the category Clothing that stacks to 1 and is held in one hand: " + wrong);
			}
			if (item && !item.child("mass")) {
				problems.warn("a garment has a <mass> in its <item>; with none it is 1 kg");
			}
			if (!defNode.child("capabilities").child("carryable")) {
				problems.warn("a garment has a <carryable> in its <capabilities>; with none nobody picks it up");
			}
		}
	} // namespace

	std::shared_ptr<const GarmentDef>
	loadGarment(pugi::xml_node defNode, const std::filesystem::path& file, const std::string& defName, ValidationReport& report) {
		Problems			 problems{.report = report, .defName = defName, .field = "garment", .file = file.string()};
		const pugi::xml_node garmentNode = defNode.child("garment");
		if (!garmentNode) {
			problems.add("a garment def (<assetType>garment</assetType>) has a <garment>");
			return nullptr;
		}
		checkGarmentItem(defNode, problems);
		auto garment = std::make_shared<GarmentDef>();
		checkAttributes(garmentNode, {"fits", "wornIn", "onBack", "armour", "type", "materialGroup"}, problems);
		checkChildren(garmentNode, {"effect", "color", "piece", "hang", "cap", "pack", "shell", "cover", "slot"}, problems);
		garment->fits = text(garmentNode, "fits", problems);
		readWhereWorn(garmentNode, *garment, problems);
		garment->materialGroup = text(garmentNode, "materialGroup", problems);
		garment->effects = readEffects(garmentNode, problems);
		garment->colors = readColors(garmentNode, problems);
		readSlots(garmentNode, file.parent_path(), *garment, problems);
		for (const pugi::xml_node pieceNode : garmentNode.children("piece")) {
			GarmentPieceDef piece;
			checkAttributes(pieceNode, {"bone", "from", "to", "standOff", "color", "over", "lod"}, problems);
			piece.lod = lodTag(pieceNode, "lod", problems);
			checkChildren(pieceNode, {"line", "patch", "ring"}, problems);
			piece.bone = text(pieceNode, "bone", problems);
			const std::string where = "<piece bone=\"" + piece.bone + "\">";
			piece.from = number(pieceNode, "from", std::nullopt, problems);
			piece.to = number(pieceNode, "to", std::nullopt, problems);
			if (piece.from < 0.0F || piece.to > 1.0F || piece.from >= piece.to) {
				problems.add(where + " runs from a fraction to a larger one, both 0 to 1");
			}
			std::string standOff = pieceNode.attribute("standOff").as_string();
			std::ranges::replace(standOff, ',', ' ');
			const std::vector<std::string> standOffs = splitNames(standOff.c_str());
			const std::optional<float>	   start = standOffs.empty() ? std::nullopt : parseConfigNumber(standOffs.front());
			const std::optional<float>	   end = standOffs.empty() ? std::nullopt : parseConfigNumber(standOffs.back());
			if (standOffs.empty() || standOffs.size() > 2 || !start.has_value() || !end.has_value() || *start < 0.0F || *end < 0.0F) {
				problems.add(where + ": 'standOff' is one distance, or two for its start and end (" + standOff + ")");
			}
			piece.standOffStart = start.value_or(0.0F);
			piece.standOffEnd = end.value_or(0.0F);
			if (const std::string named = pieceNode.attribute("color").as_string("main"); garment->colorIndex(named).has_value()) {
				piece.color = *garment->colorIndex(named);
			} else {
				problems.add(where + ": '" + named + "' is none of the garment's colours");
			}
			const std::optional<int> over = pieceNode.attribute("over") ? parseConfigInteger(pieceNode.attribute("over").value()) : std::optional<int>(0);
			if (!over.has_value() || *over < -1 || *over > 1) {
				problems.add(where + ": 'over' is -1, 0, or 1");
			}
			piece.over = over.value_or(0);
			piece.decals = readDecals(pieceNode, *garment, piece.lod, problems);
			garment->pieces.push_back(std::move(piece));
		}
		// A colour an element names, or the garment's `fallback` colour when it names none, or main without that.
		const auto colorNamed = [&](pugi::xml_node node, const char* attribute, const char* fallback) -> size_t {
			const pugi::xml_attribute written = node.attribute(attribute);
			if (!written) {
				return garment->colorIndex(fallback).value_or(0);
			}
			const std::optional<size_t> index = garment->colorIndex(written.value());
			if (!index.has_value()) {
				problems.add(describe(node) + ": '" + written.value() + "' is none of the garment's colours");
			}
			return index.value_or(0);
		};
		const auto stretch = [&](pugi::xml_node node, float& from, float& to) {
			from = number(node, "from", std::nullopt, problems);
			to = number(node, "to", std::nullopt, problems);
			if (from < 0.0F || to > 1.0F || from >= to) {
				problems.add(describe(node) + " runs from a fraction to a larger one, both 0 to 1");
			}
		};
		for (const pugi::xml_node node : garmentNode.children("hang")) {
			GarmentHangDef hang;
			checkAttributes(node, {"from", "hem", "standOff", "flare", "color", "lod"}, problems);
			checkChildren(node, {"line", "patch", "ring"}, problems);
			hang.from = text(node, "from", problems);
			hang.hem = number(node, "hem", std::nullopt, problems);
			hang.standOff = number(node, "standOff", std::nullopt, problems);
			hang.flare = number(node, "flare", 1.0F, problems);
			if (!(hang.hem > 0.0F) || hang.hem > 2.0F || hang.standOff < 0.0F || hang.flare < 1.0F) {
				problems.add("<hang> has a hem above 0 and no more than 2, a standOff of 0 or more, and a flare of 1 or more");
			}
			hang.color = colorNamed(node, "color", "main");
			hang.lod = lodTag(node, "lod", problems);
			hang.decals = readDecals(node, *garment, hang.lod, problems);
			garment->hangs.push_back(std::move(hang));
		}
		for (const pugi::xml_node node : garmentNode.children("cap")) {
			GarmentCapDef cap;
			checkAttributes(node, {"bone", "radii", "shift", "color", "lod"}, problems);
			checkChildren(node, {}, problems);
			cap.bone = text(node, "bone", problems);
			const std::vector<float> radii = numbers(node, "radii", 3, problems);
			cap.radii = {radii[0], radii[1], radii[2]};
			if (node.attribute("shift")) {
				const std::vector<float> shift = numbers(node, "shift", 3, problems);
				cap.shift = {shift[0], shift[1], shift[2]};
			}
			if (!(cap.radii.x > 0.0F && cap.radii.y > 0.0F && cap.radii.z > 0.0F)) {
				problems.add("<cap bone=\"" + cap.bone + "\">: 'radii' are above 0");
			}
			cap.color = colorNamed(node, "color", "main");
			cap.lod = lodTag(node, "lod", problems);
			garment->caps.push_back(std::move(cap));
		}
		for (const pugi::xml_node node : garmentNode.children("pack")) {
			GarmentPackDef pack;
			checkAttributes(node, {"bone", "from", "to", "halfWidth", "halfDepth", "squareness", "capTone", "color", "trim", "lod", "trimLod"}, problems);
			checkChildren(node, {"ring", "backLine"}, problems);
			pack.bone = text(node, "bone", problems);
			stretch(node, pack.from, pack.to);
			pack.halfWidth = number(node, "halfWidth", std::nullopt, problems);
			pack.halfDepth = number(node, "halfDepth", std::nullopt, problems);
			if (!(pack.halfWidth > 0.0F && pack.halfDepth > 0.0F)) {
				problems.add("<pack bone=\"" + pack.bone + "\">: 'halfWidth' and 'halfDepth' are above 0");
			}
			pack.color = colorNamed(node, "color", "main");
			pack.trim = colorNamed(node, "trim", "trim");
			pack.lod = lodTag(node, "lod", problems);
			pack.trimLod = std::max(pack.lod, lodTag(node, "trimLod", problems));
			pack.squareness = number(node, "squareness", std::nullopt, problems);
			pack.capTone = number(node, "capTone", std::nullopt, problems);
			if (pack.squareness < 2.0F || pack.squareness > 8.0F || !(pack.capTone > 0.0F) || pack.capTone > 2.0F) {
				problems.add("<pack bone=\"" + pack.bone + "\">: 'squareness' is from 2 to 8 and 'capTone' above 0 and at most 2");
			}
			if (const pugi::xml_node ring = node.child("ring")) {
				checkAttributes(ring, {"at", "width"}, problems);
				pack.ring = true;
				pack.ringAt = number(ring, "at", std::nullopt, problems);
				pack.ringWidth = number(ring, "width", std::nullopt, problems);
				if (pack.ringAt < 0.0F || pack.ringAt > 1.0F || !(pack.ringWidth > 0.0F)) {
					problems.add("<pack bone=\"" + pack.bone + "\">: <ring> has 'at' from 0 to 1 and a 'width' above 0");
				}
			}
			if (const pugi::xml_node backLine = node.child("backLine")) {
				checkAttributes(backLine, {"from", "to", "width"}, problems);
				pack.backLine = true;
				pack.backLineFrom = number(backLine, "from", std::nullopt, problems);
				pack.backLineTo = number(backLine, "to", std::nullopt, problems);
				pack.backLineWidth = number(backLine, "width", std::nullopt, problems);
				if (pack.backLineFrom < 0.0F || pack.backLineFrom > 1.0F || pack.backLineTo < 0.0F || pack.backLineTo > 1.0F || !(pack.backLineWidth > 0.0F)) {
					problems.add("<pack bone=\"" + pack.bone + "\">: <backLine> has 'from' and 'to' from 0 to 1 and a 'width' above 0");
				}
			}
			garment->packs.push_back(std::move(pack));
		}
		if (!garment->packs.empty() && !garment->onBack) {
			problems.add("<garment> with a <pack> is worn on the back: it needs onBack=\"true\"");
		}
		for (const pugi::xml_node node : garmentNode.children("shell")) {
			GarmentShellDef shell;
			checkAttributes(node, {"bone", "from", "to", "standOff", "lod"}, problems);
			checkChildren(node, {"line", "patch", "ring"}, problems);
			shell.bone = text(node, "bone", problems);
			stretch(node, shell.from, shell.to);
			shell.standOff = number(node, "standOff", std::nullopt, problems);
			if (shell.standOff < 0.0F) {
				problems.add("<shell bone=\"" + shell.bone + "\">: 'standOff' is 0 or more");
			}
			shell.lod = lodTag(node, "lod", problems);
			shell.decals = readDecals(node, *garment, shell.lod, problems);
			garment->shells.push_back(std::move(shell));
		}
		for (const pugi::xml_node node : garmentNode.children("cover")) {
			if (garment->cover.has_value()) {
				problems.add("<garment> has one <cover> at most");
				break;
			}
			GarmentCoverDef cover;
			checkAttributes(node, {"edge", "scale", "color", "trim", "lod"}, problems);
			checkChildren(node, {"edgeLine", "ridge", "nasal"}, problems);
			cover.edge = text(node, "edge", problems);
			cover.scale = number(node, "scale", 1.0F, problems);
			if (cover.scale < 1.0F || cover.scale > 1.5F) {
				problems.add("<cover>: 'scale' is from 1 to 1.5");
			}
			cover.color = colorNamed(node, "color", "main");
			cover.trim = colorNamed(node, "trim", "trim");
			cover.lod = lodTag(node, "lod", problems);
			// A mark's widths are above 0; every number of a mark that is written is required.
			const auto width = [&](pugi::xml_node written, const char* attribute) {
				const float value = number(written, attribute, std::nullopt, problems);
				if (!(value > 0.0F)) {
					problems.add("<cover>: <" + std::string(written.name()) + "> has a '" + attribute + "' above 0");
				}
				return value;
			};
			if (const pugi::xml_node written = node.child("edgeLine")) {
				checkAttributes(written, {"lod", "width", "trimWidth"}, problems);
				cover.edgeLine = true;
				cover.edgeLineLod = std::max(cover.lod, lodTag(written, "lod", problems));
				cover.edgeLineWidth = width(written, "width");
				cover.edgeLineTrimWidth = width(written, "trimWidth");
			}
			if (const pugi::xml_node written = node.child("ridge")) {
				checkAttributes(written, {"lod", "width", "tone", "to"}, problems);
				cover.ridge = true;
				cover.ridgeLod = std::max(cover.lod, lodTag(written, "lod", problems));
				cover.ridgeWidth = width(written, "width");
				cover.ridgeTone = number(written, "tone", std::nullopt, problems);
				cover.ridgeTo = number(written, "to", std::nullopt, problems);
				if (!(cover.ridgeTone > 0.0F) || cover.ridgeTone > 2.0F || cover.ridgeTo < -90.0F || cover.ridgeTo > 75.0F) {
					problems.add("<cover>: <ridge> has a 'tone' above 0 and at most 2 and a 'to' from -90 to 75");
				}
			}
			if (const pugi::xml_node written = node.child("nasal")) {
				checkAttributes(written, {"lod", "drop", "width", "trimWidth"}, problems);
				cover.nasal = true;
				cover.nasalLod = std::max(cover.lod, lodTag(written, "lod", problems));
				cover.nasalDrop = number(written, "drop", std::nullopt, problems);
				cover.nasalWidth = width(written, "width");
				cover.nasalTrimWidth = width(written, "trimWidth");
				if (!(cover.nasalDrop > 0.0F) || cover.nasalDrop > 90.0F) {
					problems.add("<cover>: <nasal> has a 'drop' above 0 and at most 90");
				}
			}
			garment->cover = std::move(cover);
		}
		if (garment->pieces.empty() && garment->hangs.empty() && garment->caps.empty() && garment->packs.empty() && garment->shells.empty() &&
			!garment->cover.has_value() && garment->slots.empty()) {
			problems.add("<garment> has at least one <piece>, <hang>, <cap>, <pack>, <shell>, or <cover>, or a drawing on a slot");
		}
		return problems.count == 0 ? garment : nullptr;
	}

	namespace {
		// The registry loads a def from the file of its folder's name.
		std::string fileOf(const AssetDefinition& def) {
			return (def.baseFolder / (def.baseFolder.filename().string() + ".xml")).string();
		}

		/// Every garment's material group has a material in it. Of what else is in the group, an item with no colour is
		/// likely a material that lacks one, and anything that is no item is there for its placement.
		void checkMaterials(const std::unordered_map<std::string, AssetDefinition>& definitions, ValidationReport& report) {
			std::map<std::string, std::vector<const AssetDefinition*>> garmentsByGroup;
			for (const auto& [name, def] : definitions) {
				if (def.garment != nullptr) {
					garmentsByGroup[def.garment->materialGroup].push_back(&def);
				}
			}
			for (auto& [group, garments] : garmentsByGroup) {
				std::ranges::sort(garments, {}, &AssetDefinition::defName);
				std::vector<const AssetDefinition*> materials;
				std::vector<const AssetDefinition*> uncolored;
				for (const auto& [name, def] : definitions) {
					if (def.isMaterialOf(group)) {
						materials.push_back(&def);
					} else if (def.itemProperties.has_value() && std::ranges::find(def.placement.groups, group) != def.placement.groups.end()) {
						uncolored.push_back(&def);
					}
				}
				if (materials.empty()) {
					for (const AssetDefinition* garment : garments) {
						report.add(
							Severity::Error, garment->defName, "garment",
							"its 'materialGroup' is " + group + ", and nothing in that group is a material: an <item> with a <color name=\"...\">",
							fileOf(*garment)
						);
					}
					continue;
				}
				std::ranges::sort(uncolored, {}, &AssetDefinition::defName);
				for (const AssetDefinition* item : uncolored) {
					report.add(
						Severity::Warning, item->defName, "color",
						"it is in the group " + group + ", which " + garments.front()->defName +
							" is made of, but its <item> has no <color name=\"...\">, so no garment is made of it",
						fileOf(*item)
					);
				}
				std::ranges::sort(materials, {}, &AssetDefinition::defName);
				std::map<std::string, const AssetDefinition*> byColorName;
				for (const AssetDefinition* material : materials) {
					if (const auto [first, added] = byColorName.emplace(material->itemProperties->color->name, material); !added) {
						report.add(
							Severity::Warning, material->defName, "color",
							"its colour is named " + first->first + ", and so is " + first->second->defName + "'s, so an outfit that asks for " + first->first + " takes either",
							fileOf(*material)
						);
					}
				}
			}
		}
	} // namespace

	void checkFigureReferences(const std::unordered_map<std::string, AssetDefinition>& definitions, ValidationReport& report) {
		checkMaterials(definitions, report);
		const auto isMaterialOf = [&](const std::string& item, const std::string& group) {
			const auto found = definitions.find(item);
			return found != definitions.end() && found->second.isMaterialOf(group);
		};
		// In name order, so the report reads the same whatever order the defs loaded in.
		std::vector<const AssetDefinition*> ordered;
		for (const auto& [name, def] : definitions) {
			if (def.garment != nullptr || def.figure != nullptr) {
				ordered.push_back(&def);
			}
		}
		std::ranges::sort(ordered, {}, &AssetDefinition::defName);

		for (const AssetDefinition* def : ordered) {
			if (def->garment == nullptr) {
				continue;
			}
			const std::string file = fileOf(*def);
			const auto wearer = definitions.find(def->garment->fits);
			if (wearer == definitions.end() || wearer->second.figure == nullptr) {
				report.add(Severity::Error, def->defName, "garment", "it fits '" + def->garment->fits + "', which is no figure def", file);
				continue;
			}
			const FigureDef&   figure = *wearer->second.figure;
			const SkeletonDef& skeleton = figure.skeleton;
			const auto		   problem = [&](const std::string& message) { report.add(Severity::Error, def->defName, "garment", message, file); };
			const auto		   bone = [&](const char* element, const std::string& name) {
				if (!skeleton.boneIndex(name).has_value()) {
					problem(std::string("<") + element + " bone=\"" + name + "\">: " + def->garment->fits + "'s skeleton has no such bone");
				}
			};
			if (const size_t keys = spineKeyCount(figure); !def->garment->slots.empty() && keys != kBodySlotKeys) {
				problem(std::format(
					"it is drawn on slots, which are laid on {} keys of the {}, and {}'s has {}", kBodySlotKeys, skeleton.spineBone, def->garment->fits, keys
				));
			}
			for (const GarmentPieceDef& piece : def->garment->pieces) {
				bone("piece", piece.bone);
			}
			for (const GarmentShellDef& shell : def->garment->shells) {
				bone("shell", shell.bone);
			}
			for (const GarmentCapDef& cap : def->garment->caps) {
				bone("cap", cap.bone);
			}
			for (const GarmentPackDef& pack : def->garment->packs) {
				if (pack.bone != skeleton.spineBone) {
					problem("<pack bone=\"" + pack.bone + "\">: a pack is worn on " + def->garment->fits + "'s spine bone, " + skeleton.spineBone);
				}
			}
			for (const GarmentHangDef& hang : def->garment->hangs) {
				const bool mounted = std::ranges::any_of(skeleton.limbs, [&](const SkeletonLimbDef& limb) { return limb.mount == skeleton.rootJoint; });
				if (hang.from != skeleton.rootJoint || !mounted) {
					problem("<hang from=\"" + hang.from + "\">: a hang is from " + def->garment->fits + "'s root joint, " + skeleton.rootJoint + ", over the limbs mounted there");
				}
			}
			if (def->garment->cover.has_value() &&
				std::ranges::none_of(figure.hair.edges, [&](const HairEdgeDef& edge) { return edge.name == def->garment->cover->edge; })) {
				problem("<cover edge=\"" + def->garment->cover->edge + "\">: " + def->garment->fits + "'s hair has no such edge");
			}
		}
		for (const AssetDefinition* def : ordered) {
			if (def->figure == nullptr) {
				continue;
			}
			const std::string file = fileOf(*def);
			for (const OutfitDef& outfit : def->figure->outfits) {
				const std::string where = "<outfit name=\"" + outfit.name + "\">: ";
				const auto		  problem = [&](const std::string& message) { report.add(Severity::Error, def->defName, "outfit", where + message, file); };
				// Two packs would be sized alike from the same body and tie in the part order.
				size_t packs = 0;
				std::vector<const AssetDefinition*> garments;
				for (const OutfitWearDef& wear : outfit.wears) {
					const auto worn = definitions.find(wear.garment);
					if (worn == definitions.end() || worn->second.garment == nullptr) {
						continue;
					}
					const GarmentDef& garment = *worn->second.garment;
					packs += garment.packs.size();
					for (const AssetDefinition* other : garments) {
						if (const std::optional<std::string_view> place = clashingPlace(*other->garment, garment); place.has_value()) {
							problem(other->defName + " and " + wear.garment + " clash: both fill " + std::string(*place));
						}
					}
					garments.push_back(&worn->second);
				}
				if (packs > 1) {
					problem("its garments have more than one <pack>");
				}
				for (const OutfitWearDef& wear : outfit.wears) {
					const auto		  worn = definitions.find(wear.garment);
					if (worn == definitions.end() || worn->second.garment == nullptr) {
						problem("'" + wear.garment + "' is no garment def");
						continue;
					}
					if (worn->second.garment->fits != def->defName) {
						problem(wear.garment + " fits " + worn->second.garment->fits + ", not this figure");
					}
					if (const std::string& group = worn->second.garment->materialGroup; !wear.material.empty() && !isMaterialOf(wear.material, group)) {
						problem(wear.garment + " is made of a material of the group " + group + ", and '" + wear.material + "' is none");
					}
				}
			}
			for (const WardrobeMaterialsDef& materials : def->figure->wardrobe.materials) {
				const auto problem = [&](const std::string& message) {
					report.add(Severity::Error, def->defName, "wardrobe", "<materials garment=\"" + materials.garment + "\">: " + message, file);
				};
				const auto made = definitions.find(materials.garment);
				if (made == definitions.end() || made->second.garment == nullptr) {
					problem("it is no garment def");
					continue;
				}
				if (made->second.garment->fits != def->defName) {
					problem("it fits " + made->second.garment->fits + ", not this figure");
				}
				for (const std::string& material : materials.values) {
					if (const std::string& group = made->second.garment->materialGroup; !isMaterialOf(material, group)) {
						problem("it is made of a material of the group " + group + ", and '" + material + "' is none");
					}
				}
			}
		}
	}

} // namespace assets
