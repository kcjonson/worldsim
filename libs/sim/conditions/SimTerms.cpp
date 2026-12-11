#include "SimTerms.h"

#include "ColonistTerms.h"
#include "ConditionVocabulary.h"
#include "NearbyTerms.h"
#include "TimeTerms.h"

#include <assets/Entries.h>

namespace conditions {

	std::vector<std::string>
	buildSimVocabulary(ConditionVocabulary& vocabulary, const assets::ConditionConfig& config, const assets::TraitRegistry& traits, const SimNames& names) {
		std::vector<std::string> errors = vocabulary.declare(config);
		provideColonistTerms(vocabulary, config, traits, names.chainIds, names.needIds, errors);
		provideMoodTerms(vocabulary, names.needIds, names.thoughtTypeIds, names.lowMoodBehaviors, errors);
		provideNearbyTerms(vocabulary, config, errors);
		provideQueryTerms(vocabulary, names.queryIds, names.facts, errors);
		provideTimeTerms(vocabulary, config, errors);
		vocabulary.freeze();
		return errors;
	}

	std::vector<NamedBehavior> lowMoodBehaviorsOf(const assets::EntryLibrary& library) {
		std::vector<NamedBehavior> named;
		for (std::size_t index = 0; index < library.behaviors.size(); ++index) {
			if (library.behaviors[index].lowMood) {
				named.push_back(
					{.id = library.behaviors[index].id, .index = static_cast<uint32_t>(index), .shifts = library.behaviors[index].lowMood->affinities}
				);
			}
		}
		return named;
	}

} // namespace conditions
