#pragma once

// The shipped construction config with two more types of opening, 0.9 m wide: "Shutter", that passes neither movement nor
// sight, and "SolidDoor", that sight passes only while it stands open.

#include <assets/ConstructionRegistry.h>

#include <test-support/RepoRoot.h>
#include <test-support/TempFolder.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace construction::test {

	// Whether the registry holds it now, in place of all it held.
	[[nodiscard]] inline bool loadWithOpaqueOpenings() {
		const std::filesystem::path	   shipped = test_support::repoRoot() / "assets" / "config" / "construction";
		const test_support::TempFolder temporary("opaque-openings");
		const std::filesystem::path	   folder = temporary.path() / "construction";
		std::filesystem::copy(shipped, folder);
		std::ifstream	  file(shipped / "materials.xml");
		std::string		  materials((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
		const std::size_t end = materials.find("</Opening>");
		if (end == std::string::npos) {
			return false;
		}
		const auto type = [](const std::string& name, bool isPathable) {
			return "<Type name=\"" + name + "\"><material>Wood</material><widthMeters>0.9</widthMeters><pathable>" +
				   (isPathable ? "true" : "false") +
				   "</pathable><transparentToSight>false</transparentToSight><costItems>2.0</costItems><workUnits>40.0</workUnits>"
				   "<sillMeters>0</sillMeters><headMeters>2.0</headMeters></Type>";
		};
		materials.insert(end, type("Shutter", false) + type("SolidDoor", true));
		std::ofstream(folder / "materials.xml", std::ios::trunc) << materials;
		assets::ConstructionRegistry& registry = assets::ConstructionRegistry::Get();
		registry.clear();
		return registry.load(folder.string()) && registry.getOpeningType("Shutter") != nullptr && registry.getOpeningType("SolidDoor") != nullptr;
	}

} // namespace construction::test
