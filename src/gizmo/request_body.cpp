#include "request_body.h"

#include <stdlib.h>
#include <string.h>

namespace gizmo {
	// Add a piece of a request body to its buffer
	RequestBodyResult appendRequestBody(void *&buffer, const uint8_t *data, size_t len, size_t index, size_t total) {
		// Room for the announced length, or for the largest body when the client announced none (chunked encoding)
		const size_t capacity = total > 0 ? total : MAX_REQUEST_BODY_SIZE;

		// If it's the first piece, allocate memory for the entire body
		if (index == 0) {
			freeRequestBody(buffer);

			// Reject bodies larger than any valid API payload before allocating them
			if (capacity > MAX_REQUEST_BODY_SIZE) {
				return { RequestBodyState::TooLarge, nullptr, 0 };
			}

			// Allocate the body buffer
			buffer = malloc(capacity + 1);
			if (buffer == nullptr) {
				return { RequestBodyState::Error, nullptr, 0 };
			}
		}

		// If the body was already rejected, ignore the rest of it (the error response was already sent)
		if (buffer == nullptr) {
			return { RequestBodyState::Ignored, nullptr, 0 };
		}

		// Reject a body that goes past its buffer (with chunked encoding, the announced length can be missing or wrong)
		if (index > capacity || len > capacity - index) {
			freeRequestBody(buffer);
			return { RequestBodyState::TooLarge, nullptr, 0 };
		}

		// Copy the piece, and end the text after it
		char *body = static_cast<char *>(buffer);
		if (len > 0) {
			memcpy(body + index, data, len);
		}
		const size_t length = index + len;
		body[length] = '\0';

		// Wait for the next piece, unless the announced length is reached or an empty piece ended a chunked body
		if (length != total && len != 0) {
			return { RequestBodyState::InProgress, nullptr, 0 };
		}

		// All data received, return the complete body
		return { RequestBodyState::Ready, body, length };
	}

	// Free the buffer of a request body
	void freeRequestBody(void *&buffer) {
		free(buffer);
		buffer = nullptr;
	}
}