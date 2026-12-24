#ifndef GIZMO_REQUEST_BODY_H
#define GIZMO_REQUEST_BODY_H

#include <stddef.h>

// The rules of a request body that arrives in chunks, kept free of hardware headers so the native tests can check them

namespace gizmo {
	// Check that a chunk stays inside the size the request declared (a body sent with chunked encoding declares none, so its size is 0 here)
	constexpr bool isChunkInsideBody(size_t length, size_t index, size_t total) {
		return index <= total && length <= total - index;
	}
}

#endif