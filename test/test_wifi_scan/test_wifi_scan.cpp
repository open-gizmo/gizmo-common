#include <stdint.h>
#include <string.h>
#include <unity.h>
#include <vector>

#include <gizmo/wifi_scan.h>

using gizmo::ScannedNetwork;
using gizmo::WifiScan;
using gizmo::WifiScanPhase;

namespace {
	// The scan under test
	WifiScan scan;

	// Check the phase of the scan
	void assertPhase(WifiScanPhase phase) {
		TEST_ASSERT_EQUAL(static_cast<int>(phase), static_cast<int>(scan.phase));
	}

	// Build a network found by a scan
	ScannedNetwork buildNetwork(const char *ssid, int32_t rssi, uint8_t channel, bool isSecured) {
		ScannedNetwork network = {};
		strncpy(network.ssid, ssid, sizeof(network.ssid) - 1);
		network.rssi = rssi;
		network.channel = channel;
		network.secured = isSecured;
		return network;
	}
}

// Start each test with no scan
void setUp() {
	scan = WifiScan();
}

// Nothing to clean up after each test
void tearDown() {}

/******************************** The scan ********************************/

// Nothing starts until the web app asks for a scan
void test_no_scan_until_asked() {
	TEST_ASSERT_FALSE(gizmo::stepWifiScan(scan, 1000, false));
	TEST_ASSERT_FALSE(gizmo::isWifiScanPending(scan));
}

// A scan starts on the next loop iteration, once, and ends with its results
void test_scan_runs_once_asked() {
	gizmo::requestWifiScan(scan);
	TEST_ASSERT_TRUE(gizmo::isWifiScanPending(scan));
	TEST_ASSERT_TRUE(gizmo::stepWifiScan(scan, 1000, false));
	TEST_ASSERT_FALSE(gizmo::stepWifiScan(scan, 1010, false));
	assertPhase(WifiScanPhase::Running);

	// Asking again while it runs doesn't start another one
	gizmo::requestWifiScan(scan);
	TEST_ASSERT_FALSE(gizmo::stepWifiScan(scan, 1020, false));

	// The results arrive
	TEST_ASSERT_TRUE(gizmo::finishWifiScan(scan, true));
	assertPhase(WifiScanPhase::Idle);
	TEST_ASSERT_FALSE(gizmo::isWifiScanPending(scan));
}

// While the device tries its saved network a scan can't start (it used to fail with wifi_scan_failed, more than half of the time without a working network), so it waits
void test_scan_waits_for_a_connection_attempt() {
	gizmo::requestWifiScan(scan);
	TEST_ASSERT_FALSE(gizmo::stepWifiScan(scan, 1000, true));
	TEST_ASSERT_TRUE(gizmo::isWifiScanPending(scan));
	TEST_ASSERT_TRUE(gizmo::stepWifiScan(scan, 9000, false));
	TEST_ASSERT_EQUAL_UINT32(9000, scan.startedAt);
}

// A failed scan says so until the next one is asked
void test_failed_scan_can_be_asked_again() {
	gizmo::requestWifiScan(scan);
	gizmo::stepWifiScan(scan, 1000, false);
	TEST_ASSERT_TRUE(gizmo::finishWifiScan(scan, false));
	assertPhase(WifiScanPhase::Failed);
	TEST_ASSERT_FALSE(gizmo::isWifiScanPending(scan));
	gizmo::requestWifiScan(scan);
	TEST_ASSERT_TRUE(gizmo::stepWifiScan(scan, 2000, false));
}

// The Wi-Fi can refuse a scan right after a connection attempt was stopped for it: try again in a moment, but not forever
void test_refused_scan_is_tried_again() {
	gizmo::requestWifiScan(scan);
	TEST_ASSERT_TRUE(gizmo::stepWifiScan(scan, 1000, false));
	gizmo::postponeWifiScan(scan);
	TEST_ASSERT_TRUE(gizmo::isWifiScanPending(scan));
	TEST_ASSERT_FALSE(gizmo::stepWifiScan(scan, 1000 + gizmo::WIFI_SCAN_RETRY_INTERVAL_MS - 1, false));
	uint32_t now = 1000;

	// Refuse every start up to the last one
	for (int start = 2; start <= gizmo::WIFI_SCAN_MAX_STARTS; start++) {
		now += gizmo::WIFI_SCAN_RETRY_INTERVAL_MS;
		TEST_ASSERT_TRUE(gizmo::stepWifiScan(scan, now, false));
		gizmo::postponeWifiScan(scan);
	}
	assertPhase(WifiScanPhase::Failed);

	// The next scan starts right away, with all its tries
	gizmo::requestWifiScan(scan);
	TEST_ASSERT_TRUE(gizmo::stepWifiScan(scan, now + 1, false));
	gizmo::postponeWifiScan(scan);
	assertPhase(WifiScanPhase::Waiting);
}

// A scan that never said it ended used to block every scan until a restart
void test_scan_times_out() {
	gizmo::requestWifiScan(scan);
	const uint32_t startedAt = 0xFFFFF000UL; // The times wrap around during the scan
	gizmo::stepWifiScan(scan, startedAt, false);
	gizmo::stepWifiScan(scan, static_cast<uint32_t>(startedAt + gizmo::WIFI_SCAN_TIMEOUT_MS - 1), false);
	assertPhase(WifiScanPhase::Running);
	TEST_ASSERT_FALSE(gizmo::stepWifiScan(scan, static_cast<uint32_t>(startedAt + gizmo::WIFI_SCAN_TIMEOUT_MS), false));
	assertPhase(WifiScanPhase::Failed);

	// Its results are not expected anymore
	TEST_ASSERT_FALSE(gizmo::finishWifiScan(scan, true));
	assertPhase(WifiScanPhase::Failed);
}

/******************************** The networks ********************************/

// A mesh or a repeater answers once per access point: it used to fill the list with copies of the same name
void test_keeps_the_strongest_access_point_of_a_name() {
	std::vector<ScannedNetwork> networks;
	gizmo::addScannedNetwork(networks, buildNetwork("Home", -80, 1, true));
	gizmo::addScannedNetwork(networks, buildNetwork("Office", -60, 6, true));
	gizmo::addScannedNetwork(networks, buildNetwork("Home", -45, 11, true));
	gizmo::addScannedNetwork(networks, buildNetwork("Home", -70, 3, true));
	TEST_ASSERT_EQUAL_UINT(2, networks.size());
	TEST_ASSERT_EQUAL_STRING("Home", networks[0].ssid);
	TEST_ASSERT_EQUAL_INT32(-45, networks[0].rssi);
	TEST_ASSERT_EQUAL_UINT8(11, networks[0].channel);
	TEST_ASSERT_EQUAL_STRING("Office", networks[1].ssid);
}

// Names that only differ by their case are different networks, and hidden networks are left out
void test_names_are_exact_and_hidden_networks_left_out() {
	std::vector<ScannedNetwork> networks;
	gizmo::addScannedNetwork(networks, buildNetwork("Home", -80, 1, true));
	gizmo::addScannedNetwork(networks, buildNetwork("home", -45, 11, false));
	gizmo::addScannedNetwork(networks, buildNetwork("", -30, 11, true));
	TEST_ASSERT_EQUAL_UINT(2, networks.size());
}

// The signal quality goes from 0 to 100
void test_signal_quality() {
	TEST_ASSERT_EQUAL_INT(100, gizmo::getSignalQuality(-30));
	TEST_ASSERT_EQUAL_INT(100, gizmo::getSignalQuality(-50));
	TEST_ASSERT_EQUAL_INT(50, gizmo::getSignalQuality(-75));
	TEST_ASSERT_EQUAL_INT(0, gizmo::getSignalQuality(-100));
	TEST_ASSERT_EQUAL_INT(0, gizmo::getSignalQuality(-120));
}

// Run all the Wi-Fi scan tests
int main() {
	UNITY_BEGIN();

	// The scan
	RUN_TEST(test_no_scan_until_asked);
	RUN_TEST(test_scan_runs_once_asked);
	RUN_TEST(test_scan_waits_for_a_connection_attempt);
	RUN_TEST(test_failed_scan_can_be_asked_again);
	RUN_TEST(test_refused_scan_is_tried_again);
	RUN_TEST(test_scan_times_out);

	// The networks
	RUN_TEST(test_keeps_the_strongest_access_point_of_a_name);
	RUN_TEST(test_names_are_exact_and_hidden_networks_left_out);
	RUN_TEST(test_signal_quality);
	return UNITY_END();
}