#include "request_body.h"

namespace gizmo {
	// Whether a part of a request body fits the buffer made for it
	bool isRequestBodyPartValid(size_t length, size_t index, size_t total) {
		return total <= MAX_REQUEST_BODY_SIZE && index <= total && length <= total - index;
	}
}
