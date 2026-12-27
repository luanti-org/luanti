// Luanti
// SPDX-License-Identifier: LGPL-2.1-or-later
// Copyright (C) 2026 cplir-c

#include <functional>
#include <type_traits>
#include <limits>
#include <optional>
#include <vector>

#define CATCH_CONFIG_ENABLE_OPTIONAL_STRINGMAKER 1
#include "catch.h"

#include "irrlichttypes.h"
#include "util/checked_ops.h"

template<typename T>
static constexpr const T high_bit = T(1) << (sizeof(T) * 8 - 1);

template<typename T>
static std::optional<T> make_optional(bool did_overflow, T value)
{
	if (!did_overflow) {
		return value;
	} else {
		return std::nullopt;
	}
}

template<typename T, bool is_signed = std::is_signed_v<T>, size_t size = sizeof(T)>
extern const char *const short_name;

template<typename T, bool operation(T, T, T*), bool overflows(T, T), char op_name>
static void testExpected(T a, T b, bool expected_overflow, T expected_result)
{
	// If T is a `char` (sized) type, then print it as an s32, otherwise print it as T.
	using PrintingType = std::conditional_t<sizeof(T) == 1, s32, T>;

	const char *const ty = short_name<T>;

	DYNAMIC_SECTION( "testing overflow checks for: " \
			<< PrintingType(a) << ty << " " << op_name << " " << PrintingType(b) << ty ) {

		SECTION("bool op_overflows(T, T)") {
			REQUIRE( overflows(a, b) == expected_overflow );
		}
		SECTION("bool operation(T, T, T*)") {
			T actual_result = 0;
			bool actual_overflow = operation(a, b, &actual_result);

			REQUIRE( \
				 make_optional(expected_overflow, expected_result) \
				 == make_optional(actual_overflow, actual_result) );
		}

	}
}

template<typename T>
static constexpr void (&testExpectedAdd)(T a, T b, bool expected_overflow, T expected_result)
		= testExpected<T, checked::add, checked::add_overflows, '+'>;
template<typename T>
static constexpr void (&testExpectedSub)(T a, T b, bool expected_overflow, T expected_result)
		= testExpected<T, checked::sub, checked::sub_overflows, '-'>;
template<typename T>
static constexpr void (&testExpectedMul)(T a, T b, bool expected_overflow, T expected_result)
		= testExpected<T, checked::mul, checked::mul_overflows, '*'>;

#define MAKE_SHORT_NAME(is_signed, bytes, namestr) \
	template<typename T> \
	static constexpr const char *const short_name<T, is_signed, bytes> = namestr;

MAKE_SHORT_NAME(false, 1, "u8")
MAKE_SHORT_NAME(false, 2, "u16")
MAKE_SHORT_NAME(false, 4, "u32")
MAKE_SHORT_NAME(false, 8, "u64")
MAKE_SHORT_NAME(false, 16, "u128")
MAKE_SHORT_NAME(true, 1, "s8")
MAKE_SHORT_NAME(true, 2, "s16")
MAKE_SHORT_NAME(true, 4, "s32")
MAKE_SHORT_NAME(true, 8, "s64")
MAKE_SHORT_NAME(true, 16, "s128")

#undef MAKE_SHORT_NAME

template<typename T>
static constexpr const T MIN = std::numeric_limits<T>::min();
template<typename T>
static constexpr const T MAX = std::numeric_limits<T>::max();

TEST_CASE("fixed checked (+)/(-) tests") {
	SECTION( "std::optional interface" ) {
		using OI = std::optional<s32>;
		// check for support of optional return values
		REQUIRE( checked::add(0, 0) == OI(0) );
		REQUIRE( checked::add(1, 0) == OI(1) );
		REQUIRE( checked::add(1, 1) == OI(2) );
		REQUIRE( checked::add(0, 1) == OI(1) );
		REQUIRE( checked::add(MIN<s32>, MIN<s32>) == OI() );
	}

	SECTION( "~0 + ~0 overflows for unsigned" ) {
		testExpectedAdd<s32>(-1, -1, false, -2);
		testExpectedAdd<s64>(-1ll, -1ll, false, -2ll);
		testExpectedAdd<u32>(~u32(0), ~u32(0), true, 0u /* stays the same */);
		testExpectedAdd<u64>(~u64(0), ~u64(0), true, 0ull /* stays the same */);
	}

	SECTION( "high_bit + high_bit always overflows" ) {
		testExpectedAdd<s32>(high_bit<s32>, high_bit<s32>, true, 0 /* stays the same */);
		testExpectedAdd<s64>(high_bit<s64>, high_bit<s64>, true, 0ll /* stays the same */);
		testExpectedAdd<u32>(high_bit<u32>, high_bit<u32>, true, 0u /* stays the same */);
		testExpectedAdd<u64>(high_bit<u64>, high_bit<u64>, true, 0ull /* stays the same */);
	}

	SECTION( "1 + 2 never overflows" ) {
		testExpectedAdd<s32>(1, 2, false, 3);
		testExpectedAdd<s64>(1ll, 2ll, false, 3ll);
		testExpectedAdd<u32>(1u, 2u, false, 3u);
		testExpectedAdd<u64>(1ull, 2ull, false, 3ull);
	}
}

TEST_CASE("fixed checked (*) tests") {
	SECTION( "2 * 3 never overflows" ) {
		testExpectedMul<s32>(2, 3, false, 6);
		testExpectedMul<s64>(2ll, 3ll, false, 6ll);
		testExpectedMul<u32>(2u, 3u, false, 6u);
		testExpectedMul<u64>(2ull, 3ull, false, 6ull);
	}

	SECTION( "~0 * 2 overflows for unsigned" ) {
		testExpectedMul<s32>(~s32(0), 2, false, -2);
		testExpectedMul<s64>(~s64(0), 2, false, -2);
		testExpectedMul<u32>(~u32(0), 2, true, 0 /* stays the same */ );
		testExpectedMul<u64>(~u64(0), 2, true, 0 /* stays the same */ );
		testExpectedMul<s32>(2, ~s32(0), false, -2);
		testExpectedMul<s64>(2, ~s64(0), false, -2);
		testExpectedMul<u32>(2, ~u32(0), true, 0 /* stays the same */ );
		testExpectedMul<u64>(2, ~u64(0), true, 0 /* stays the same */ );
	}

	SECTION( "~0 * ~0 overflows for unsigned" ) {
		testExpectedMul<s32>(~s32(0), ~s32(0), false, 1);
		testExpectedMul<s64>(~s64(0), ~s64(0), false, 1ll);
		testExpectedMul<u32>(~u32(0), ~u32(0), true, 0u /* stays the same */ );
		testExpectedMul<u64>(~u64(0), ~u64(0), true, 0ull /* stays the same */ );
	}

	SECTION( "min<T> * ~0 overflows for signed" ) {
		testExpectedMul<s32>(MIN<s32>, ~s32(0), true, 0 /* stays the same */ );
		testExpectedMul<s64>(MIN<s64>, ~s64(0), true, 0ll /* stays the same */ );
		testExpectedMul<u32>(MIN<u32>, ~u32(0), false, 0u);
		testExpectedMul<u64>(MIN<u64>, ~u64(0), false, 0ull);
	}
	SECTION( "min<T> * 1 never overflows" ) {
		testExpectedMul<s32>(MIN<s32>, 1, false, MIN<s32>);
		testExpectedMul<s64>(MIN<s64>, 1ll, false, MIN<s64>);
		testExpectedMul<u32>(MIN<u32>, 1u, false, 0u);
		testExpectedMul<u64>(MIN<u64>, 1ull, false, 0ull);
	}

	SECTION( "high_bit * high_bit always overflows" ) {
		testExpectedMul<s32>(high_bit<s32>, high_bit<s32>, true, 0 /* stays the same */ );
		testExpectedMul<s64>(high_bit<s64>, high_bit<s64>, true, 0ll /* stays the same */ );
		testExpectedMul<u32>(high_bit<u32>, high_bit<u32>, true, 0u /* stays the same */ );
		testExpectedMul<u64>(high_bit<u64>, high_bit<u64>, true, 0ull /* stays the same */ );
	}
}

#ifdef __SIZEOF_INT128__
using s128 = __int128;
using u128 = unsigned __int128;
#endif

template<typename T>
static constexpr auto higher_val()
{
#ifdef __SIZEOF_INT128__
	if constexpr (sizeof(T) == 8) {
		if constexpr (std::is_signed_v<T>) {
			return s128 ();
		} else {
			return u128 ();
		}
	} else {
		// Can't lift this branch into the scope above because
		// then the compiler will always compile it
#endif
		return checked::detail::NextSize<T> ();
#ifdef __SIZEOF_INT128__
	}
#endif
}

#ifdef __SIZEOF_INT128__
#define MAYBE_KEEP_INT64(...) __VA_ARGS__
#else
#define MAYBE_KEEP_INT64(...) /**/
#endif

template<typename T, typename Higher>
void test_all_ops_vs_widened(T a, T b)
{
	T expected_result = 0;
	bool expected_overflow = checked::detail::check_widening<T, std::plus, Higher>(a, b, &expected_result);
	testExpectedAdd<T>(a, b, expected_overflow, expected_result);

	expected_result = 0;
	expected_overflow = checked::detail::check_widening<T, std::minus, Higher>(a, b, &expected_result);
	testExpectedSub<T>(a, b, expected_overflow, expected_result);

	expected_result = 0;
	expected_overflow = checked::detail::check_widening<T, std::multiplies, Higher>(a, b, &expected_result);
	testExpectedMul<T>(a, b, expected_overflow, expected_result);
}

TEMPLATE_TEST_CASE("random checked operation tests", "", \
					char, s8, u8, s16, u16, \
					s32, u32
					/* test it on 64-bit integers too, when __int128 is available */
					MAYBE_KEEP_INT64(, s64, u64)
					) {
	using T = TestType;
	using Higher = decltype(higher_val<T>());

	if constexpr (sizeof(T) == 1) {
		SECTION( "exhaustive 8-bit" ) {
			T a = (T) GENERATE(range((int) MIN<T>, 1 + (int) MAX<T>));
			T b = (T) GENERATE(range((int) MIN<T>, 1 + (int) MAX<T>));

			test_all_ops_vs_widened<T, Higher>(a, b);
		}
	} else {
		SECTION( "random additions, in half range (can't overflow)" ) {
			std::vector<T> pair = GENERATE( \
					take(1000,
						chunk(2,
							random( \
								MIN<T>, \
								MAX<T>))));
			T add_a = pair[0] >> 1;
			T add_b = pair[1] >> 1;

			T expected_result = add_a + add_b;
			bool expected_overflow = false;
			testExpectedAdd<T>(add_a, add_b, expected_overflow, expected_result);
		}
		SECTION( "random, in full range" ) {
			std::vector<T> pair = GENERATE( \
					take(16384,
						chunk(2,
							random( \
								MIN<T>, \
								MAX<T>))));
			T a = pair[0];
			T b = pair[1];

			test_all_ops_vs_widened<T, Higher>(a, b);
		}
	}
}
