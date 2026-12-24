#include <stdint.h>
#include <string.h>
#include <unity.h>

#include <gizmo/request_body.h>

using gizmo::RequestBodyResult;
using gizmo::RequestBodyState;

namespace {
	// The buffer of the body under test (request->_tempObject on the device)
	void *buffer = nullptr;

	// Add a piece of text to the body
	RequestBodyResult append(const char *text, size_t index, size_t total) {
		return gizmo::appendRequestBody(buffer, reinterpret_cast<const uint8_t *>(text), strlen(text), index, total);
	}

	// Check the state of a step
	void assertState(RequestBodyState expected, const RequestBodyResult &result) {
		TEST_ASSERT_EQUAL(static_cast<int>(expected), static_cast<int>(result.state));
	}

	// Check that the body is complete, with a text
	void assertReady(const char *expected, const RequestBodyResult &result) {
		assertState(RequestBodyState::Ready, result);
		TEST_ASSERT_EQUAL_STRING(expected, result.data);
		TEST_ASSERT_EQUAL_UINT(strlen(expected), result.length);
	}
}

// Start every test with no body
void setUp() {
	buffer = nullptr;
}

// Free the body of the test
void tearDown() {
	gizmo::freeRequestBody(buffer);
}

// A small body arrives in one piece
void test_body_in_one_piece() {
	assertReady("{\"a\":1}", append("{\"a\":1}", 0, 7));
}

// A longer body arrives in several pieces
void test_body_in_several_pieces() {
	assertState(RequestBodyState::InProgress, append("{\"a\"", 0, 7));
	assertState(RequestBodyState::InProgress, append(":", 4, 7));
	assertReady("{\"a\":1}", append("1}", 5, 7));
}

// The largest body fits, and one byte more is refused before anything is allocated
void test_size_limit() {
	static char text[gizmo::MAX_REQUEST_BODY_SIZE + 2];
	memset(text, 'x', sizeof(text) - 1);
	text[gizmo::MAX_REQUEST_BODY_SIZE] = '\0';
	assertReady(text, append(text, 0, gizmo::MAX_REQUEST_BODY_SIZE));

	// Announce one byte more
	assertState(RequestBodyState::TooLarge, append("x", 0, gizmo::MAX_REQUEST_BODY_SIZE + 1));
	TEST_ASSERT_NULL(buffer);
	assertState(RequestBodyState::Ignored, append("x", 1, gizmo::MAX_REQUEST_BODY_SIZE + 1));
}

// A body sent with chunked encoding announces no length, and used to be written past a buffer of one byte
void test_chunked_body_without_length() {
	assertState(RequestBodyState::InProgress, append("{\"ssid\":", 0, 0));
	assertState(RequestBodyState::InProgress, append("\"Home\"}", 8, 0));
	assertReady("{\"ssid\":\"Home\"}", append("", 15, 0));
}

// A chunked body that never ends is refused once it's past the largest size, and the rest is ignored
void test_chunked_body_too_large() {
	static char text[1025];
	memset(text, 'x', sizeof(text) - 1);
	assertState(RequestBodyState::InProgress, append(text, 0, 0));
	assertState(RequestBodyState::InProgress, append(text, 1024, 0));
	assertState(RequestBodyState::TooLarge, append("x", 2048, 0));
	TEST_ASSERT_NULL(buffer);
	assertState(RequestBodyState::Ignored, append(text, 2049, 0));
	assertState(RequestBodyState::Ignored, append("", 3073, 0));
}

// A chunked request can also announce a length smaller than its body, which must not be written past the buffer
void test_chunked_body_longer_than_announced() {
	assertState(RequestBodyState::TooLarge, append("much longer than four bytes", 0, 4));
	TEST_ASSERT_NULL(buffer);
	assertState(RequestBodyState::InProgress, append("abc", 0, 4));
	assertState(RequestBodyState::TooLarge, append("de", 3, 4));
	TEST_ASSERT_NULL(buffer);
}

// A chunked body shorter than the length it announced ends with its last chunk
void test_chunked_body_shorter_than_announced() {
	assertState(RequestBodyState::InProgress, append("{}", 0, 100));
	assertReady("{}", append("", 2, 100));
}

// An empty chunked body is an empty text
void test_empty_chunked_body() {
	assertReady("", append("", 0, 0));
}

// A new body replaces the one before it
void test_new_body_replaces_the_old_one() {
	assertState(RequestBodyState::InProgress, append("old", 0, 10));
	assertReady("new", append("new", 0, 3));
}

// Run all the request body tests
int main() {
	UNITY_BEGIN();
	RUN_TEST(test_body_in_one_piece);
	RUN_TEST(test_body_in_several_pieces);
	RUN_TEST(test_size_limit);
	RUN_TEST(test_chunked_body_without_length);
	RUN_TEST(test_chunked_body_too_large);
	RUN_TEST(test_chunked_body_longer_than_announced);
	RUN_TEST(test_chunked_body_shorter_than_announced);
	RUN_TEST(test_empty_chunked_body);
	RUN_TEST(test_new_body_replaces_the_old_one);
	return UNITY_END();
}