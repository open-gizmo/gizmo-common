#ifndef GIZMO_REQUEST_BODY_H
#define GIZMO_REQUEST_BODY_H

#include <stddef.h>

// The limits of a request body, kept free of hardware headers so the native tests can use them

namespace gizmo {
	// Largest accepted request body (every gizmo API payload is well under 1 KB)
	constexpr size_t MAX_REQUEST_BODY_SIZE = 2048;

	// Whether a part of a request body fits the buffer made for it: the whole body within the limit, and the part within the length the request announced (0 when it announced none, like a body sent in chunks, whose real length is only known at the end)
	bool isRequestBodyPartValid(size_t length, size_t index, size_t total);
}

#endif
