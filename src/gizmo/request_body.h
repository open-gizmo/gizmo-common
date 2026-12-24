#ifndef GIZMO_REQUEST_BODY_H
#define GIZMO_REQUEST_BODY_H

#include <stddef.h>
#include <stdint.h>

// The body of a web request that arrives in pieces, kept free of hardware headers so the native tests can drive it

namespace gizmo {
	// Largest accepted request body (every gizmo API payload is well under 1 KB)
	constexpr size_t MAX_REQUEST_BODY_SIZE = 2048;

	// Progress of a request body that arrives in chunks
	enum class RequestBodyState : uint8_t {
		InProgress,
		Ready,
		Error,
		TooLarge,
		Ignored, // A later chunk of a body that was already rejected (its error response was already sent)
	};

	// The request body once it's complete
	struct RequestBodyResult {
		RequestBodyState state;
		const char *data;
		size_t length;
	};

	// Add a piece of a request body to its buffer (allocated on the first piece, always a text ended by a null character, and freed when the body is refused)
	// total is the length the client announced, or 0 when it sent the body with chunked encoding and no length: the end is then a piece of 0 bytes
	RequestBodyResult appendRequestBody(void *&buffer, const uint8_t *data, size_t len, size_t index, size_t total);

	// Free the buffer of a request body
	void freeRequestBody(void *&buffer);
}

#endif