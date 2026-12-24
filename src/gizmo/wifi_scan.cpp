#include "wifi_scan.h"

#include <string.h>

namespace gizmo {
	// Ask for a scan
	void requestWifiScan(WifiScan &scan) {
		if (isWifiScanPending(scan)) {
			return;
		}
		scan.phase = WifiScanPhase::Waiting;
		scan.refusedStarts = 0;
	}

	// Move the scan on by one loop iteration: true when it must start now
	bool stepWifiScan(WifiScan &scan, uint32_t now, bool isAttemptInProgress) {
		// Start the scan once no connection attempt is in the way (a refused one waits a moment first)
		const bool isStartDue = scan.refusedStarts == 0 || now - scan.startedAt >= WIFI_SCAN_RETRY_INTERVAL_MS;
		if (scan.phase == WifiScanPhase::Waiting && !isAttemptInProgress && isStartDue) {
			scan.phase = WifiScanPhase::Running;
			scan.startedAt = now;
			return true;
		}

		// Give up on a scan that never says it ended, so it can't block the next ones
		if (scan.phase == WifiScanPhase::Running && now - scan.startedAt >= WIFI_SCAN_TIMEOUT_MS) {
			scan.phase = WifiScanPhase::Failed;
		}
		return false;
	}

	// The Wi-Fi refused to start the scan: try again in a moment, a few times
	void postponeWifiScan(WifiScan &scan) {
		if (scan.phase != WifiScanPhase::Running) {
			return;
		}
		scan.refusedStarts += 1;
		scan.phase = scan.refusedStarts < WIFI_SCAN_MAX_STARTS ? WifiScanPhase::Waiting : WifiScanPhase::Failed;
	}

	// The running scan ended: true if it was still expected
	bool finishWifiScan(WifiScan &scan, bool isSuccessful) {
		if (scan.phase != WifiScanPhase::Running) {
			return false;
		}
		scan.phase = isSuccessful ? WifiScanPhase::Idle : WifiScanPhase::Failed;
		return true;
	}

	// Check whether a scan is waiting or running
	bool isWifiScanPending(const WifiScan &scan) {
		return scan.phase == WifiScanPhase::Waiting || scan.phase == WifiScanPhase::Running;
	}

	// Add a network to the ones found, keeping the strongest access point of each name
	void addScannedNetwork(std::vector<ScannedNetwork> &networks, const ScannedNetwork &network) {
		// Hidden networks have no name to show
		if (network.ssid[0] == '\0') {
			return;
		}

		// Keep the strongest of two access points with the same name
		for (ScannedNetwork &knownNetwork : networks) {
			if (strcmp(knownNetwork.ssid, network.ssid) == 0) {
				if (network.rssi > knownNetwork.rssi) {
					knownNetwork = network;
				}
				return;
			}
		}

		// Add a network with a new name
		networks.push_back(network);
	}

	// Turn an RSSI into a signal quality from 0 to 100
	int getSignalQuality(int rssi) {
		if (rssi <= -100) {
			return 0;
		}
		if (rssi >= -50) {
			return 100;
		}
		return 2 * (rssi + 100);
	}
}