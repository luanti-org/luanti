// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2026 cplir-c

#pragma once

#include <type_traits>
#include <cstdint>
#include <limits>
#include <functional>
#include <optional>

// declarations
namespace checked {

// These functions return true on overflow, and false otherwise.
//
// It is unspecified whether *result is modified on overflow.

template<typename T>
bool add(T a, T b, T *result);

template<typename T>
bool sub(T a, T b, T *result);

template<typename T>
bool mul(T a, T b, T *result);


namespace detail {

// For the clearer std::optional interface
template<typename T, bool op(T, T, T *result)>
std::optional<T> wrap_in_optional(T a, T b)
{
	T out {};
	if (op(a, b, &out)) {
		return std::nullopt;
	} else {
		return out;
	}
}

} // namespace detail


// std::optional interface
//
// Returns a std::optional() with a value when the operation does not overflow
template<typename T>
std::optional<T> add(T a, T b)
{
	return detail::wrap_in_optional<T, add<T>>(a, b);
}
template<typename T>
std::optional<T> sub(T a, T b)
{
	return detail::wrap_in_optional<T, sub<T>>(a, b);
}
template<typename T>
std::optional<T> mul(T a, T b)
{
	return detail::wrap_in_optional<T, mul<T>>(a, b);
}

// an implementation detail!
namespace detail {

// Assert that the given type is an integral type
template<typename T>
constexpr void assert_integral()
{
	static_assert( std::is_integral_v<T>,
		"checked add(), sub(), and mul() can only operate on "
		"an integral argument between 1 and 8 bytes in size" );
}

template<typename T>
struct NextSize_;
// C++ doesn't specify whether char is signed or unsigned
//		This specialization might be unnecessary
template<>
struct NextSize_<char> {
	using Type = std::conditional_t<std::is_signed_v<char>, int_fast16_t, uint_fast16_t>;
};

// Make the macro normal instead of having `Larger` be __VA_ARGS__ to incorporate the above,
// so it's more understandable
#define MAKE_NEXT_SIZE(TypeName, Larger) \
	template<> \
	struct NextSize_<TypeName> { \
		using Type = Larger;     \
	};

MAKE_NEXT_SIZE(int8_t, int_fast16_t)
MAKE_NEXT_SIZE(uint8_t, uint_fast16_t)
MAKE_NEXT_SIZE(int16_t, int_fast32_t)
MAKE_NEXT_SIZE(uint16_t, uint_fast32_t)
MAKE_NEXT_SIZE(int32_t, int_fast64_t)
MAKE_NEXT_SIZE(uint32_t, uint_fast64_t)

template<typename T>
using NextSize = typename NextSize_<T>::Type;

#undef MAKE_NEXT_SIZE


// Operator is a templated callable struct
//
// This function implements checked arithmetic using a wider type
template<typename T, template<typename> typename Operator, typename Wider = detail::template NextSize<T>>
constexpr bool check_widening(T a, T b, T *result)
{
	Wider w_result = Operator<Wider>()(Wider(a), Wider(b));
	if (w_result == Wider(T(w_result))) {
		*result = T(w_result);
		return false; // didn't overflow
	}
	return true; // did overflow
}

} // namespace detail


// Check whether the operation would overflow,
//		using bit-operations
template<typename T>
constexpr bool add_overflows(T a, T b);
template<typename T>
constexpr bool sub_overflows(T a, T b);
template<typename T>
constexpr bool mul_overflows(T a, T b);


namespace detail {

template<typename T, bool op_overflows(T, T), typename Operator>
constexpr bool checked_op(T a, T b, T *result)
{
	if (op_overflows(a, b)) {
		return true; // overflowed
	}
	// didn't overflow!
	*result = Operator()(a, b);
	return false;
}

} // namespace detail


#if defined(__GNUC__) || defined(__clang__)

// We have some builtins!
template<typename T>
bool add(T a, T b, T *result)
{
	detail::assert_integral<T>();
	if constexpr (sizeof(T) < 4) {
		// Builtins only go down to int-size.
		//
		// See this comment on Luanti PR 17656, among others:
		//     https://github.com/luanti-org/luanti/pull/17656#discussion_r4985161142
		return detail::check_widening<T, std::plus>(a, b, result);
	} else {
		return __builtin_add_overflow(a, b, result);
	}
}

template<typename T>
bool sub(T a, T b, T *result)
{
	detail::assert_integral<T>();
	if constexpr (sizeof(T) < 4) {
		return detail::check_widening<T, std::minus>(a, b, result);
	} else {
		return __builtin_sub_overflow(a, b, result);
	}
}

template<typename T>
bool mul(T a, T b, T *result)
{
	detail::assert_integral<T>();
	if constexpr (sizeof(T) < 4) {
		return detail::check_widening<T, std::multiplies>(a, b, result);
	} else {
		return __builtin_mul_overflow(a, b, result);
	}
}

#else
// MSVC, or something else, so we don't have nice builtins.
//
// We could theoretically use arch-specific intrinsics,
// but that sounds more annoying.

template<typename T>
bool add(T a, T b, T *result)
{
	detail::assert_integral<T>();
	if constexpr (sizeof(T) <= 4) {
		return detail::check_widening<T, std::plus>(a, b, result);
	} else {
		// T is 64-bit, so use the complicated version
		// because we don't have a 128-bit type.
		return detail::checked_op<T, add_overflows<T>, std::plus<T>>(a, b, result);
	}
}

template<typename T>
bool sub(T a, T b, T *result)
{
	detail::assert_integral<T>();
	if constexpr (sizeof(T) <= 4) {
		return detail::check_widening<T, std::minus>(a, b, result);
	} else {
		// T is 64-bit, so use the complicated version
		// because we don't have a 128-bit type.
		return detail::checked_op<T, sub_overflows<T>, std::minus<T>>(a, b, result);
	}
}

template<typename T>
bool mul(T a, T b, T *result)
{
	detail::assert_integral<T>();
	if constexpr (sizeof(T) <= 4) {
		return detail::check_widening<T, std::multiplies>(a, b, result);
	} else {
		// T is 64-bit, so use the complicated version
		// because we don't have a 128-bit type.
		return detail::checked_op<T, mul_overflows<T>, std::multiplies<T>>(a, b, result);
	}
}
#endif


namespace detail {

template<typename T>
constexpr T full_mask()
{
	return ~T(0);
}

template<typename T>
constexpr T sign_bit()
{
	return T(1) << (sizeof(T) * 8 - 1);
}
template<typename T>
constexpr T get_sign_bit(T t)
{
	return t & sign_bit<T>();
}

} // namespace detail


template<typename T>
constexpr bool add_overflows(T x, T y)
{
	// Formulas from Hacker's Delight Second Edition
	if constexpr (std::is_signed_v<T>) {
		// Page 30,
		// "as the formulas that do not even use the carry bit"
		using U = std::make_unsigned_t<T>;
		return detail::get_sign_bit(~(x ^ y) & (T(U(x) + U(y)) ^ x)) != 0;
	} else {
		// page 31
		//
		// ~x + x == max<T>, thus x + y <= max<T> iff y <= ~x
		//
		// Therefore there's an overflow if y > ~x
		return y > T(~x);
	}
}

template<typename T>
constexpr bool sub_overflows(T x, T y)
{
	// Formulas from Hacker's Delight Second Edition
	if constexpr (std::is_signed_v<T>) {
		// Page 30,
		// "as the formulas that do not even use the carry bit"
		using U = std::make_unsigned_t<T>;
		return detail::get_sign_bit((x ^ y) & (T(U(x) - U(y)) ^ x)) != 0;
	} else {
		// page 31
		//
		// Very straightforward: x - y >= 0 iff x >= y,
		// so it overflows if x < y.
		return x < y;
	}
}


namespace detail {

// Because std::abs is not constexpr until C++23
template<typename T>
constexpr std::make_unsigned_t<T> abs(T t)
{
	using U = std::make_unsigned_t<T>;
	return t >= 0? U(t): ~U(t) + 1 /* aka U(-t) but less UB? */;
}

} // namespace detail


template<typename T>
constexpr bool mul_overflows(T x, T y)
{
	// Formulas from Hacker's Delight Second Edition
	if constexpr (!std::is_signed_v<T>) {
		// unsigned

		// Page 32, center
		//
		// x * y <= max<T> => x <= max<T> / y && y != 0
		return y != 0 && (x > (detail::full_mask<T>() / y));
	} else {
		// Signed

		// page 33, top
		using U = std::make_unsigned_t<T>;

		// subtract 1 from the sign bit if the result would be positive
		U c = detail::sign_bit<U>() - ((x > 0) == (y > 0));
		U ux = detail::abs(x);
		U uy = detail::abs(y);
		return uy != 0 && (ux > (c / uy));
	}
}

} // namespace checked
