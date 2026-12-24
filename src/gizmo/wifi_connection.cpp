#include "wifi_connection.h"

namespace {
	// Start an attempt: the old link must drop first if it is still up
	void beginAttempt(gizmo::WifiConnection &connection, const gizmo::WifiConnectionInputs &inputs, gizmo::WifiConnectionActions &actions) {
		connection.phase = inputs.isLinkUp ? gizmo::WifiConnectionPhase::WaitingForOldLink : gizmo::WifiConnectionPhase::Connecting;
		connection.isAttemptWithNewCredentials = inputs.hasNewCredentials;
		connection.attemptStartedAt = inputs.now;
		actions.startAttempt = true;
	}

	// Check whether the setup hotspot can close, while connected: a moment after the setup page got its answer, or once the Wi-Fi has been back for a while
	bool canCloseAccessPoint(gizmo::WifiConnection &connection, const gizmo::WifiConnectionInputs &inputs) {
		// Nothing to close (an answer to a page of the local network must not close the next hotspot)
		if (!inputs.isAccessPointOn) {
			connection.isAccessPointClosing = false;
			return false;
		}

		// Remember when the setup page got its first answer
		if (inputs.isSetupAnswered && !connection.isAccessPointClosing) {
			connection.isAccessPointClosing = true;
			connection.accessPointClosingSince = inputs.now;
		}

		// Wait for the answer to reach the phone, or for the Wi-Fi to prove stable
		const bool isAnswerDelivered = connection.isAccessPointClosing && inputs.now - connection.accessPointClosingSince >= gizmo::SETUP_ANSWER_DELAY_MS;
		return isAnswerDelivered || inputs.now - connection.connectedSince >= gizmo::ACCESS_POINT_SHUTDOWN_DELAY_MS;
	}
}

namespace gizmo {
	// Move the connection on by one loop iteration, and say what to do
	WifiConnectionActions stepWifiConnection(WifiConnection &connection, const WifiConnectionInputs &inputs) {
		WifiConnectionActions actions;

		// Start an attempt requested from the web app right away, even if already connected
		if (inputs.isAttemptRequested) {
			actions.stopMdns = true;
			connection.isAccessPointClosing = false;
			connection.retryDelay = 0;
			beginAttempt(connection, inputs, actions);
			return actions;
		}

		// While an attempt waits for the previous link to drop, don't take the old connection for the new one
		if (connection.phase == WifiConnectionPhase::WaitingForOldLink && !inputs.isLinkUp) {
			connection.phase = WifiConnectionPhase::Connecting;
		}

		// Connected (by an attempt, or by the Wi-Fi coming back on its own)
		if (inputs.isLinkUp && connection.phase != WifiConnectionPhase::WaitingForOldLink) {
			// An attempt just worked: save the new credentials it used
			if (connection.phase == WifiConnectionPhase::Connecting) {
				actions.hasConnected = true;
				actions.saveNewCredentials = connection.isAttemptWithNewCredentials;
			}

			// Remember when the connection came back
			if (connection.phase != WifiConnectionPhase::Connected) {
				connection.connectedSince = inputs.now;
			}
			connection.phase = WifiConnectionPhase::Connected;
			connection.isAttemptWithNewCredentials = false;
			connection.retryDelay = 0; // Try again right away if the link drops

			// Turn the setup hotspot off once it's not needed anymore, and answer on the mDNS name
			actions.stopAccessPoint = canCloseAccessPoint(connection, inputs);
			actions.startMdns = true;
			return actions;
		}

		// Not connected: the setup hotspot is needed again
		actions.stopMdns = true;
		connection.isAccessPointClosing = false;

		// Someone on the hotspot is picking a network: leave the radio free to scan, and try the saved network again later (never at boot: the hotspot opens only once the saved network failed)
		const bool isTryingNewCredentials = connection.isAttemptWithNewCredentials || inputs.hasNewCredentials;
		if (inputs.isScanWanted && inputs.isAccessPointOn && !isTryingNewCredentials) {
			actions.stopAttempt = isWifiAttemptInProgress(connection);
			connection.phase = WifiConnectionPhase::Idle;
			connection.retryDelay = 0;
			actions.startAccessPoint = true;
			return actions;
		}

		// Poll the current attempt until it succeeds or times out (the elapsed time stays right across a millis() rollover)
		if (isWifiAttemptInProgress(connection)) {
			if (inputs.now - connection.attemptStartedAt >= WIFI_CONNECT_TIMEOUT_MS) {
				actions.hasFailed = true;
				actions.dropNewCredentials = connection.isAttemptWithNewCredentials;
				actions.startAccessPoint = true;
				connection.phase = WifiConnectionPhase::Idle;
				connection.isAttemptWithNewCredentials = false;
				connection.retryWaitStartedAt = inputs.now;
				connection.retryDelay = WIFI_RETRY_INTERVAL_MS;
			}
			return actions;
		}

		// The link dropped
		connection.phase = WifiConnectionPhase::Idle;

		// Retry the saved network when it's time and no scan is on, keeping the hotspot available meanwhile (not while new credentials wait for their answer to leave: they are tried in a moment)
		if (inputs.hasSavedCredentials && !inputs.isScanPending && !inputs.isAttemptWaiting && inputs.now - connection.retryWaitStartedAt >= connection.retryDelay) {
			beginAttempt(connection, inputs, actions);
			return actions;
		}
		actions.startAccessPoint = true;
		return actions;
	}

	// Ask for something that waits a moment (asking again doesn't make it wait longer)
	void requestLater(DelayedRequest &request, uint32_t now) {
		if (request.isPending) {
			return;
		}
		request.requestedAt = now;
		request.isPending = true;
	}

	// Check whether a request has waited long enough (the elapsed time stays right across a millis() rollover)
	bool isRequestDue(const DelayedRequest &request, uint32_t now, uint32_t delay) {
		return request.isPending && now - request.requestedAt >= delay;
	}

	// Check whether an attempt is under way
	bool isWifiAttemptInProgress(const WifiConnection &connection) {
		return connection.phase == WifiConnectionPhase::Connecting || connection.phase == WifiConnectionPhase::WaitingForOldLink;
	}

	// The status for the web app: Connecting only while new credentials from the web app are tried
	WifiStatus getWifiConnectionStatus(const WifiConnection &connection) {
		if (connection.phase == WifiConnectionPhase::Connected) {
			return WifiStatus::Connected;
		}
		if (isWifiAttemptInProgress(connection) && connection.isAttemptWithNewCredentials) {
			return WifiStatus::Connecting;
		}
		return WifiStatus::Disconnected;
	}
}
