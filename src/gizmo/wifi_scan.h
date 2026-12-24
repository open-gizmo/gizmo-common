#ifndef GIZMO_WIFI_SCAN_H
#define GIZMO_WIFI_SCAN_H

#include <stdint.h>
#include <vector>

// The Wi-Fi scan and the networks it finds, kept free of hardware headers so the native tests can drive them (times are millis(), 32-bit like on the ESP32)

namespace gizmo {
	constexpr uint32_t WIFI_SCAN_TIMEOUT_MS = 15000; // How long a scan may take before it counts as failed (a full one takes about 4 seconds)

	constexpr uint32_t WIFI_SCAN_RETRY_INTERVAL_MS = 500; // Wait before starting again a scan the Wi-Fi refused
	constexpr uint8_t WIFI_SCAN_MAX_STARTS = 5; // How many times a scan may be refused before it counts as failed

	// Where the scan is
	enum class WifiScanPhase : uint8_t {
		Idle, // No scan asked, or the last one is done
		Waiting, // Asked, and waiting for its turn: the Wi-Fi can't scan while it's connecting
		Running,
		Failed // The last scan failed
	};

	// The scan (asked by the web server, started by the main loop, ended by the Wi-Fi events: guard it with a lock)
	struct WifiScan {
		WifiScanPhase phase = WifiScanPhase::Idle;
		uint32_t startedAt = 0; // When it last started, or tried to
		uint8_t refusedStarts = 0; // How many times the Wi-Fi refused to start it
	};

	// Ask for a scan (one that is already waiting or running counts as the one asked)
	void requestWifiScan(WifiScan &scan);

	// Move the scan on by one loop iteration: true when it must start now
	bool stepWifiScan(WifiScan &scan, uint32_t now, bool isAttemptInProgress);

	// The Wi-Fi refused to start the scan: it can still be busy ending a connection attempt, so try again in a moment, a few times
	void postponeWifiScan(WifiScan &scan);

	// The running scan ended: true if it was still expected (one that timed out is not)
	bool finishWifiScan(WifiScan &scan, bool isSuccessful);

	// Check whether a scan is waiting or running
	bool isWifiScanPending(const WifiScan &scan);

	// One network found by a scan
	struct ScannedNetwork {
		char ssid[33]; // Up to 32 characters, plus the terminator
		int32_t rssi;
		uint8_t channel;
		bool secured;
	};

	// Add a network to the ones found, keeping the strongest access point of each name (a mesh or a repeater answers once per access point)
	void addScannedNetwork(std::vector<ScannedNetwork> &networks, const ScannedNetwork &network);

	// Turn an RSSI into a signal quality from 0 to 100 (-100 dBm or less is 0, -50 dBm or more is 100)
	int getSignalQuality(int rssi);
}

#endif