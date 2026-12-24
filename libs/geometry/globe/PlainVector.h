#pragma once

#include <glm/ext/vector_int3_sized.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

// glm's vectors hold unions, which MSVC keeps in memory through every step of a sum. These are plain numbers, which it keeps
// in registers: for loops that do little else. Internal to geometry.

namespace geometry::globe {

	struct PlainVector2 {
		double x = 0.0;
		double y = 0.0;

		PlainVector2() = default;
		PlainVector2(double x, double y)
			: x(x),
			  y(y) {}
		explicit PlainVector2(const glm::dvec2& numbers)
			: PlainVector2(numbers.x, numbers.y) {}

		friend PlainVector2 operator+(const PlainVector2& a, const PlainVector2& b) { return {a.x + b.x, a.y + b.y}; }
		friend PlainVector2 operator-(const PlainVector2& a, const PlainVector2& b) { return {a.x - b.x, a.y - b.y}; }
		friend PlainVector2 operator*(const PlainVector2& a, double by) { return {a.x * by, a.y * by}; }
		friend bool			operator==(const PlainVector2& a, const PlainVector2& b) = default;
	};

	inline double dot(const PlainVector2& a, const PlainVector2& b) {
		return a.x * b.x + a.y * b.y;
	}

	inline double cross(const PlainVector2& a, const PlainVector2& b) {
		return a.x * b.y - a.y * b.x;
	}

	struct PlainVector3 {
		double x = 0.0;
		double y = 0.0;
		double z = 0.0;

		PlainVector3() = default;
		PlainVector3(double x, double y, double z)
			: x(x),
			  y(y),
			  z(z) {}
		explicit PlainVector3(const glm::i64vec3& numbers)
			: PlainVector3(static_cast<double>(numbers.x), static_cast<double>(numbers.y), static_cast<double>(numbers.z)) {}

		friend PlainVector3 operator+(const PlainVector3& a, const PlainVector3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
		friend PlainVector3 operator-(const PlainVector3& a, const PlainVector3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
		friend PlainVector3 operator+(const PlainVector3& a, double b) { return {a.x + b, a.y + b, a.z + b}; }
		friend PlainVector3 operator-(const PlainVector3& a, double b) { return {a.x - b, a.y - b, a.z - b}; }
		friend PlainVector3 operator*(const PlainVector3& a, double by) { return {a.x * by, a.y * by, a.z * by}; }
		friend bool			operator==(const PlainVector3& a, const PlainVector3& b) = default;
	};

	inline double dot(const PlainVector3& a, const PlainVector3& b) {
		return a.x * b.x + a.y * b.y + a.z * b.z;
	}

	inline PlainVector3 cross(const PlainVector3& a, const PlainVector3& b) {
		return {a.y * b.z - b.y * a.z, a.z * b.x - b.z * a.x, a.x * b.y - b.x * a.y};
	}

	inline PlainVector3 leastOf(const PlainVector3& a, const PlainVector3& b) {
		return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)};
	}

	inline PlainVector3 mostOf(const PlainVector3& a, const PlainVector3& b) {
		return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)};
	}

	inline double lengthOf(const PlainVector2& a) {
		return std::sqrt(dot(a, a));
	}
	inline double lengthOf(const PlainVector3& a) {
		return std::sqrt(dot(a, a));
	}

	// Cut toward nothing.
	inline glm::i64vec3 wholeOf(const PlainVector3& a) {
		return {static_cast<std::int64_t>(a.x), static_cast<std::int64_t>(a.y), static_cast<std::int64_t>(a.z)};
	}

} // namespace geometry::globe
