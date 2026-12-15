#include "worldgen/grid/WrappedLattice.h"

#include <algorithm>
#include <cassert>

#if defined(_MSC_VER) && !defined(__clang__)
	#include <intrin.h>
#endif

namespace worldgen {

	QuotientRemainder multiplyDivide(std::int64_t a, std::int64_t b, std::int64_t divisor) {
		assert(a >= 0 && b >= 0 && divisor > 0);
#if defined(_MSC_VER) && !defined(__clang__)
		std::uint64_t		high = 0;
		const std::uint64_t low = _umul128(static_cast<std::uint64_t>(a), static_cast<std::uint64_t>(b), &high);
		std::uint64_t		remainder = 0;
		const std::uint64_t quotient = _udiv128(high, low, static_cast<std::uint64_t>(divisor), &remainder);
		return {static_cast<std::int64_t>(quotient), static_cast<std::int64_t>(remainder)};
#else
		const unsigned __int128 product = static_cast<unsigned __int128>(a) * static_cast<unsigned __int128>(b);
		return {
			static_cast<std::int64_t>(product / static_cast<unsigned __int128>(divisor)),
			static_cast<std::int64_t>(product % static_cast<unsigned __int128>(divisor)),
		};
#endif
	}

	std::int64_t wrappedLatticeCount(std::int64_t widthNanometers, std::int64_t nominalNanometers, std::int32_t closingMultiple) {
		assert(widthNanometers > 0 && nominalNanometers > 0 && closingMultiple > 0);
		if (widthNanometers % nominalNanometers == 0 && (widthNanometers / nominalNanometers) % closingMultiple == 0) {
			return widthNanometers / nominalNanometers;
		}
		const std::int64_t step = nominalNanometers * closingMultiple;
		const std::int64_t groups = std::max<std::int64_t>(1, (widthNanometers + step / 2) / step);
		return groups * closingMultiple;
	}

} // namespace worldgen
