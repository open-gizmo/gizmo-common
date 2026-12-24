#include <stdint.h>
#include <unity.h>

#include <gizmo/request_body.h>

using gizmo::isRequestBodyPartValid;
using gizmo::MAX_REQUEST_BODY_SIZE;

// Nothing to prepare before each test
void setUp() {}

// Nothing to clean up after each test
void tearDown() {}

// A body within the limit is accepted, whole or in parts
void test_a_body_within_the_limit_is_accepted() {
	TEST_ASSERT_TRUE(isRequestBodyPartValid(40, 0, 40));
	TEST_ASSERT_TRUE(isRequestBodyPartValid(1436, 0, MAX_REQUEST_BODY_SIZE));
	TEST_ASSERT_TRUE(isRequestBodyPartValid(612, 1436, MAX_REQUEST_BODY_SIZE));
	TEST_ASSERT_TRUE(isRequestBodyPartValid(0, 0, 0));
}

// A body bigger than any valid payload is refused before its buffer is made
void test_a_body_over_the_limit_is_refused() {
	TEST_ASSERT_FALSE(isRequestBodyPartValid(1436, 0, MAX_REQUEST_BODY_SIZE + 1));
}

// A body without its length used to be written past the end of a 1-byte buffer
void test_a_body_without_its_length_is_refused() {
	TEST_ASSERT_FALSE(isRequestBodyPartValid(1, 0, 0));
	TEST_ASSERT_FALSE(isRequestBodyPartValid(1436, 0, 0));
	TEST_ASSERT_FALSE(isRequestBodyPartValid(1436, 1436, 0));
}

// A body longer than the request announced used to be written past the end of its buffer
void test_a_body_longer_than_announced_is_refused() {
	TEST_ASSERT_FALSE(isRequestBodyPartValid(41, 0, 40));
	TEST_ASSERT_FALSE(isRequestBodyPartValid(1, 40, 40));
	TEST_ASSERT_FALSE(isRequestBodyPartValid(1, 41, 40));

	// The sum of the two doesn't wrap around
	TEST_ASSERT_FALSE(isRequestBodyPartValid(SIZE_MAX, 10, 40));
}

// Run all the request body tests
int main() {
	UNITY_BEGIN();
	RUN_TEST(test_a_body_within_the_limit_is_accepted);
	RUN_TEST(test_a_body_over_the_limit_is_refused);
	RUN_TEST(test_a_body_without_its_length_is_refused);
	RUN_TEST(test_a_body_longer_than_announced_is_refused);
	return UNITY_END();
}
