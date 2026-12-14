#include "assets/TerrainConfig.h"
#include "assets/ConfigNumber.h"
#include "assets/ConfigXml.h"

#include <cedar/utils/Log.h>

#include <pugixml.hpp>

#include <utility>

namespace assets {

	TerrainConfig& TerrainConfig::Get() {
		static TerrainConfig instance;
		return instance;
	}

	bool TerrainConfig::loadFromFile(const std::filesystem::path& configRoot, const std::filesystem::path& file) {
		clear();

		const std::string	 source = file.generic_string();
		pugi::xml_document	 document;
		const pugi::xml_node root = readRootElement(document, configRoot / file, "Terrain", source, problemList);
		if (!root) {
			return false;
		}

		ConfigReader reader(source);
		wadingModifier = reader.childNumber(root, "Terrain", "wadingSpeedModifier");

		std::vector<std::string> problems = reader.takeProblems();
		if (!problems.empty()) {
			clear();
			problemList = std::move(problems);
			LOG_ERROR(Engine, "Terrain config %s has %zu bad value(s)", source.c_str(), problemList.size());
			return false;
		}
		isLoaded = true;
		LOG_INFO(Engine, "Loaded terrain config from %s", source.c_str());
		return true;
	}

	void TerrainConfig::clear() {
		isLoaded = false;
		wadingModifier = 0.0F;
		problemList.clear();
	}

} // namespace assets
