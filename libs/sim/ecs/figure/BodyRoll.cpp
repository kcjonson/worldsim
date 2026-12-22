#include "BodyRoll.h"

#include "ecs/RandomDraw.h"

#include <algorithm>
#include <cmath>

namespace ecs {

	namespace {

		template <typename Entry>
		const Entry& entryAt(const std::vector<Entry>& entries, uint8_t index) {
			return entries[std::min<size_t>(index, entries.size() - 1)];
		}

		/// The steps a range is drawn in. A power of two, so a share is exact, and under a step is nothing seen.
		constexpr double kShareSteps = 4096.0;

	} // namespace

	Body rollBody(const assets::FigureDef& figure, std::mt19937& rng) {
		const assets::BodyDef& rules = figure.body;
		Body				   body{};
		for (const BodyField& field : kBodyFields) {
			const assets::BodyRange& range = rules.ranges.*field.range;
			// std::pow is not rounded the same by every C library, so the share is cut to a step far coarser than
			// they differ by: a seed gives the same body everywhere.
			const double share = std::floor(std::pow(drawUnit(rng), static_cast<double>(range.power)) * kShareSteps) / kShareSteps;
			body.*field.value = static_cast<float>(
				static_cast<double>(range.from) + share * static_cast<double>(range.to - range.from) +
				static_cast<double>(range.girth * body.girth + range.muscle * body.muscle)
			);
		}
		body.skin = static_cast<uint8_t>(drawIndex(rng, rules.skins.size()));
		body.hairColor = static_cast<uint8_t>(drawIndex(rng, rules.hairColors.size()));
		const auto style = std::ranges::find(figure.hair.styles, rules.base.hairStyle, &assets::HairStyleDef::name);
		body.hairStyle = static_cast<uint8_t>(style == figure.hair.styles.end() ? 0 : style - figure.hair.styles.begin());
		body.beard = assets::Beard::None;
		return body;
	}

	void rollHair(const assets::FigureDef& figure, Body& body, std::mt19937& rng) {
		const std::vector<assets::HairStyleDef>& styles = figure.hair.styles;
		double									 total = 0.0;
		for (const assets::HairStyleDef& style : styles) {
			total += static_cast<double>(style.weight);
		}
		double left = drawUnit(rng) * total;
		for (size_t style = 0; style < styles.size() && total > 0.0; ++style) {
			left -= static_cast<double>(styles[style].weight);
			// The last style that weighs anything takes what rounding leaves.
			if (styles[style].weight > 0.0F) {
				body.hairStyle = static_cast<uint8_t>(style);
			}
			if (left < 0.0) {
				break;
			}
		}
		const bool bearded = drawUnit(rng) < static_cast<double>(figure.hair.beards.chance);
		const bool full = drawUnit(rng) < static_cast<double>(figure.hair.beards.fullShare);
		body.beard = !bearded || !entryAt(styles, body.hairStyle).beard ? assets::Beard::None : full ? assets::Beard::Full : assets::Beard::Stubble;
	}

	assets::BodyParameters bodyParameters(const Body& body, const assets::FigureDef& figure) {
		return {
			.height = body.height,
			.legs = body.legs,
			.shoulders = body.shoulders,
			.hips = body.hips,
			.girth = body.girth,
			.muscle = body.muscle,
			.chest = body.chest,
			.head = body.head,
			.skin = entryAt(figure.body.skins, body.skin),
			.hairStyle = entryAt(figure.hair.styles, body.hairStyle).name,
			.hairColor = entryAt(figure.body.hairColors, body.hairColor),
			.beard = body.beard,
		};
	}

} // namespace ecs
