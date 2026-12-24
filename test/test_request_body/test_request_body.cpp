#include <stdint.h>
#include <unity.h>

#include <gizmo/request_body.h>

using gizmo::isChunkInsideBody;

// Nothing to prepare before each test
void setUp() {}

// Nothing to clean up after each test
void tearDown() {}

// The chunks of a normal body fit, up to its last byte
void test_accepts_the_chunks_of_a_body() {
	TEST_ASSERT_TRUE(isChunkInsideBody(100, 0, 100));
	TEST_ASSERT_TRUE(isChunkInsideBody(60, 0, 100));
	TEST_ASSERT_TRUE(isChunkInsideBody(40, 60, 100));
}

// A body sent with chunked encoding declares no size, so its chunks used to be written past the end of a one-byte buffer
void test_refuses_a_body_without_a_size() {
	TEST_ASSERT_FALSE(isChunkInsideBody(1, 0, 0));
	TEST_ASSERT_FALSE(isChunkInsideBody(1460, 0, 0));
	TEST_ASSERT_FALSE(isChunkInsideBody(10, 1460, 0));
}

// A body longer than it declared is refused at the chunk that crosses the end
void test_refuses_a_body_longer_than_declared() {
	TEST_ASSERT_FALSE(isChunkInsideBody(41, 60, 100));
	TEST_ASSERT_FALSE(isChunkInsideBody(1, 100, 100));
	TEST_ASSERT_FALSE(isChunkInsideBody(1, 101, 100));
}

// The check itself can't overflow
void test_does_not_overflow() {
	TEST_ASSERT_FALSE(isChunkInsideBody(SIZE_MAX, 1, 100));
	TEST_ASSERT_FALSE(isChunkInsideBody(1, SIZE_MAX, 100));
}

// Run all the request body tests
int main() {
	UNITY_BEGIN();
	RUN_TEST(test_accepts_the_chunks_of_a_body);
	RUN_TEST(test_refuses_a_body_without_a_size);
	RUN_TEST(test_refuses_a_body_longer_than_declared);
	RUN_TEST(test_does_not_overflow);
	return UNITY_END();
}
