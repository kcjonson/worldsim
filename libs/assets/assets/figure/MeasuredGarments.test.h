#pragma once

// A coat and a helmet described by measurements, for the tests of what only those have: a hang, and a head's cover.
// Neither is shipped.

#include "assets/figure/Figure.test.h"
#include "assets/figure/GarmentDrawings.test.h"

#include <filesystem>
#include <memory>

namespace assets {

	inline std::vector<TestGarment> measuredGarments() {
		return {
			{
				.name = "MeasuredCoat",
				.main = "#6A4F3A",
				.garment = R"(<garment fits="Human" wornIn="Outerwear" type="Coats" materialGroup="cloth">
					<color name="main"/>
					<color name="trim" shade="0.41"/>
					<color name="lining" shade="0.56"/>
					<piece bone="torso" from="0" to="1" standOff="0.028">
						<line color="lining" width="0.012" points="1,8 0.85,6 0.7,5 0.55,5 0.4,5 0.2,5 0.05,5" lod="48"/>
						<patch color="lining" points="0.99,-30 0.8,4 0.99,34 1,12 1,-10" lod="24"/>
					</piece>
					<hang from="hips" hem="1.3" standOff="0.03" flare="1.12">
						<line color="lining" width="0.012" points="0.1,5 0.4,4 0.7,4 1,4" lod="48"/>
					</hang>
					<piece bone="upperArm" from="0" to="1" standOff="0.022"/>
					<piece bone="forearm" from="0" to="0.93" standOff="0.022 0.032"/>
					<piece bone="neck" from="0" to="0.55" standOff="0.022" lod="24"/>
					<piece bone="torso" from="0.4" to="0.47" standOff="0.034" color="trim" over="1" lod="24">
						<patch color="#C9A44A" points="0.42,-7 0.42,7 0.46,7 0.46,-7" lod="48"/>
					</piece>
				</garment>)",
				.drawings = {},
			},
			{
				.name = "MeasuredHelmet",
				.main = "#9AA4AC",
				.garment = R"(<garment fits="Human" wornIn="Head" type="Helmets" armour="true" materialGroup="metal">
					<color name="main"/>
					<color name="trim" shade="0.7"/>
					<cover edge="helmet" scale="1.07">
						<edgeLine lod="24" width="0.024" trimWidth="0.013"/>
						<ridge lod="48" width="0.024" tone="1.25" to="-30"/>
						<nasal lod="24" drop="32" width="0.036" trimWidth="0.024"/>
					</cover>
				</garment>)",
				.drawings = {},
			},
		};
	}

	/// Adds the measured garments to `human`; what is wrong with one goes in his report.
	inline void addMeasuredGarments(HumanFigure& human, const std::filesystem::path& root) {
		addGarments(human, root, measuredGarments());
	}

} // namespace assets
