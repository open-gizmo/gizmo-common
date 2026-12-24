#ifndef GIZMO_HTTP_H
#define GIZMO_HTTP_H

// Web API helpers, only available on Arduino targets (native test builds skip them)
#ifdef ARDUINO

#include <ArduinoJson.h>
#include <ESPAsyncWebServer.h>
#include "request_body.h"

namespace gizmo {
	// Progress of a request body that arrives in chunks
	enum class RequestBodyState : uint8_t {
		InProgress,
		Ready,
		Error,
		TooLarge, // Bigger than any valid payload, longer than the request announced, or sent without its length
		Ignored, // A later chunk of a body that was already rejected (its error response was already sent)
	};

	// The request body once it's complete
	struct RequestBodyResult {
		RequestBodyState state;
		const char *data;
		size_t length;
	};

	// Send a success response ({ errorId: null, errorMessage: null, data })
	void sendSuccessResponse(AsyncWebServerRequest *request, uint16_t statusCode = 200, const JsonDocument *data = nullptr);

	// Send an error response ({ errorId, errorMessage, data: null })
	void sendErrorResponse(AsyncWebServerRequest *request, uint16_t statusCode, const char *errorId, const char *errorMessage);

	// Allow requests from the device's own page only, and send a 403 response otherwise (every API endpoint calls it first): same origin, and what the request guard allows
	bool ensureCorsAllowed(AsyncWebServerRequest *request);

	// A check every API request must pass besides its origin: the ID of the error to send, or nullptr to let it through (setupWifi installs one)
	using RequestGuard = const char *(*)(AsyncWebServerRequest *request);

	// Install the request guard (nullptr removes it)
	void setRequestGuard(RequestGuard guard);

	// Answer a CORS preflight request
	void sendCorsPreflightResponse(AsyncWebServerRequest *request, const char *allowedMethods);

	// Gather a request body that arrives in chunks
	RequestBodyResult accumulateRequestBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total);

	// Free the memory of a gathered request body
	void releaseRequestBody(AsyncWebServerRequest *request);

	// Read a JSON object body in a body handler: true once it's parsed, false while waiting or after an error response was sent
	bool readJsonBody(AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total, JsonDocument &doc);

	// Answer a request whose body never reached the body handler: a missing one, or one sent as a form (the request handler of every route that reads a JSON body: without it, the web server answers a 501 that isn't JSON)
	void handleMissingBody(AsyncWebServerRequest *request);
}

#endif

#endif