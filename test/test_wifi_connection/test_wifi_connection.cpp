#include <stdint.h>
#include <unity.h>

#include <gizmo/wifi_connection.h>

using gizmo::WifiConnection;
using gizmo::WifiConnectionActions;
using gizmo::WifiConnectionInputs;
using gizmo::WifiConnectionPhase;
using gizmo::WifiStatus;

namespace {
	// The connection under test, and the Wi-Fi around it
	WifiConnection connection;
	WifiConnectionInputs inputs;

	// Run one loop iteration at a time, like manageWifi (a request and an answer to the setup page last one iteration)
	WifiConnectionActions stepAt(uint32_t now) {
		inputs.now = now;
		const WifiConnectionActions actions = gizmo::stepWifiConnection(connection, inputs);
		inputs.isAttemptRequested = false;
		inputs.isSetupAnswered = false;
		return actions;
	}

	// The web app sends new credentials
	WifiConnectionActions requestAt(uint32_t now) {
		inputs.isAttemptRequested = true;
		inputs.hasNewCredentials = true;
		return stepAt(now);
	}

	// What manageWifi does with the new credentials once they worked or failed
	void applyCredentialActions(const WifiConnectionActions &actions) {
		if (actions.saveNewCredentials) {
			inputs.hasSavedCredentials = true;
			inputs.hasNewCredentials = false;
		}
		if (actions.dropNewCredentials) {
			inputs.hasNewCredentials = false;
		}
	}

	// Check the phase and the status the web app sees
	void assertState(WifiConnectionPhase phase, WifiStatus status) {
		TEST_ASSERT_EQUAL(static_cast<int>(phase), static_cast<int>(connection.phase));
		TEST_ASSERT_EQUAL(static_cast<int>(status), static_cast<int>(gizmo::getWifiConnectionStatus(connection)));
	}

	// Boot with a saved network and connect to it at a given time
	void connectAtBoot(uint32_t connectedAt) {
		inputs.hasSavedCredentials = true;
		stepAt(0);
		inputs.isLinkUp = true;
		stepAt(connectedAt);
	}
}

// Start each test from a fresh boot: no network, nothing saved, hotspot off
void setUp() {
	connection = WifiConnection();
	inputs = { 0, false, false, false, false, false, false, false, false, false };
}

// Nothing to clean up after each test
void tearDown() {}

/******************************** Boot ********************************/

// A saved network is tried right away, without saying Connecting (that's for the web app's own attempts)
void test_tries_the_saved_network_at_boot() {
	inputs.hasSavedCredentials = true;
	const WifiConnectionActions actions = stepAt(0);
	TEST_ASSERT_TRUE(actions.startAttempt);
	TEST_ASSERT_FALSE(actions.startAccessPoint);
	assertState(WifiConnectionPhase::Connecting, WifiStatus::Disconnected);
}

// With nothing saved, the setup hotspot opens and no attempt starts
void test_opens_the_hotspot_without_a_saved_network() {
	for (uint32_t now = 0; now <= 60000; now += 1000) {
		const WifiConnectionActions actions = stepAt(now);
		TEST_ASSERT_FALSE(actions.startAttempt);
		TEST_ASSERT_TRUE(actions.startAccessPoint);
	}
	assertState(WifiConnectionPhase::Idle, WifiStatus::Disconnected);
}

// The attempt works: connected, mDNS on, and nothing to save (the network was already saved)
void test_connects_to_the_saved_network() {
	inputs.hasSavedCredentials = true;
	stepAt(0);
	TEST_ASSERT_FALSE(stepAt(3000).startMdns);
	inputs.isLinkUp = true;
	const WifiConnectionActions actions = stepAt(4000);
	TEST_ASSERT_TRUE(actions.hasConnected);
	TEST_ASSERT_TRUE(actions.startMdns);
	TEST_ASSERT_FALSE(actions.saveNewCredentials);
	assertState(WifiConnectionPhase::Connected, WifiStatus::Connected);
	TEST_ASSERT_EQUAL_UINT32(4000, connection.connectedSince);

	// Staying connected keeps mDNS on, without reporting a new connection
	const WifiConnectionActions later = stepAt(5000);
	TEST_ASSERT_FALSE(later.hasConnected);
	TEST_ASSERT_TRUE(later.startMdns);
	TEST_ASSERT_EQUAL_UINT32(4000, connection.connectedSince);
}

/******************************** Failures and retries ********************************/

// An attempt that doesn't connect in time fails, opens the hotspot, and is retried after the retry interval
void test_retries_after_a_timeout() {
	inputs.hasSavedCredentials = true;
	stepAt(0);
	TEST_ASSERT_FALSE(stepAt(gizmo::WIFI_CONNECT_TIMEOUT_MS - 1).hasFailed);

	// The attempt times out
	const WifiConnectionActions failed = stepAt(gizmo::WIFI_CONNECT_TIMEOUT_MS);
	TEST_ASSERT_TRUE(failed.hasFailed);
	TEST_ASSERT_TRUE(failed.startAccessPoint);
	TEST_ASSERT_FALSE(failed.dropNewCredentials);
	assertState(WifiConnectionPhase::Idle, WifiStatus::Disconnected);

	// Wait for the retry interval, with the hotspot on
	const uint32_t failedAt = gizmo::WIFI_CONNECT_TIMEOUT_MS;
	const WifiConnectionActions waiting = stepAt(failedAt + gizmo::WIFI_RETRY_INTERVAL_MS - 1);
	TEST_ASSERT_FALSE(waiting.startAttempt);
	TEST_ASSERT_TRUE(waiting.startAccessPoint);

	// Then try again
	TEST_ASSERT_TRUE(stepAt(failedAt + gizmo::WIFI_RETRY_INTERVAL_MS).startAttempt);
	assertState(WifiConnectionPhase::Connecting, WifiStatus::Disconnected);
}

// When the link drops (a router reboot), the saved network is tried again right away, even after earlier failures
void test_reconnects_right_away_when_the_link_drops() {
	inputs.hasSavedCredentials = true;
	stepAt(0);
	stepAt(gizmo::WIFI_CONNECT_TIMEOUT_MS);
	inputs.isLinkUp = true;
	stepAt(gizmo::WIFI_CONNECT_TIMEOUT_MS + 1000);
	inputs.isLinkUp = false;
	const WifiConnectionActions actions = stepAt(gizmo::WIFI_CONNECT_TIMEOUT_MS + 2000);
	TEST_ASSERT_TRUE(actions.stopMdns);
	TEST_ASSERT_TRUE(actions.startAttempt);
	assertState(WifiConnectionPhase::Connecting, WifiStatus::Disconnected);
}

// The Wi-Fi coming back on its own while waiting counts as connected, without an attempt to report
void test_takes_a_link_that_comes_back_on_its_own() {
	inputs.hasSavedCredentials = true;
	stepAt(0);
	stepAt(gizmo::WIFI_CONNECT_TIMEOUT_MS);
	inputs.isLinkUp = true;
	const WifiConnectionActions actions = stepAt(gizmo::WIFI_CONNECT_TIMEOUT_MS + 2000);
	TEST_ASSERT_FALSE(actions.hasConnected);
	TEST_ASSERT_TRUE(actions.startMdns);
	assertState(WifiConnectionPhase::Connected, WifiStatus::Connected);
}

/******************************** New credentials from the web app ********************************/

// New credentials from the setup hotspot: Connecting at once, saved once they work
void test_saves_new_credentials_that_work() {
	stepAt(0);
	const WifiConnectionActions requested = requestAt(5000);
	TEST_ASSERT_TRUE(requested.startAttempt);
	TEST_ASSERT_TRUE(requested.stopMdns);
	assertState(WifiConnectionPhase::Connecting, WifiStatus::Connecting);

	// The attempt works
	inputs.isLinkUp = true;
	const WifiConnectionActions connected = stepAt(9000);
	TEST_ASSERT_TRUE(connected.hasConnected);
	TEST_ASSERT_TRUE(connected.saveNewCredentials);
	assertState(WifiConnectionPhase::Connected, WifiStatus::Connected);
}

// Wrong credentials are dropped, the web app sees Disconnected (its "wrong password"), and the retries of the saved network don't say Connecting again
void test_drops_new_credentials_that_fail() {
	inputs.hasSavedCredentials = true;
	stepAt(0);
	stepAt(gizmo::WIFI_CONNECT_TIMEOUT_MS);
	requestAt(20000);
	assertState(WifiConnectionPhase::Connecting, WifiStatus::Connecting);

	// The attempt times out
	const WifiConnectionActions failed = stepAt(20000 + gizmo::WIFI_CONNECT_TIMEOUT_MS);
	TEST_ASSERT_TRUE(failed.hasFailed);
	TEST_ASSERT_TRUE(failed.dropNewCredentials);
	applyCredentialActions(failed);
	assertState(WifiConnectionPhase::Idle, WifiStatus::Disconnected);

	// The next retry goes back to the saved network, and stays Disconnected for the web app
	const WifiConnectionActions retry = stepAt(20000 + gizmo::WIFI_CONNECT_TIMEOUT_MS + gizmo::WIFI_RETRY_INTERVAL_MS);
	TEST_ASSERT_TRUE(retry.startAttempt);
	TEST_ASSERT_FALSE(connection.isAttemptWithNewCredentials);
	assertState(WifiConnectionPhase::Connecting, WifiStatus::Disconnected);
}

// Changing network while connected: the old link is not taken for the new one
void test_waits_for_the_old_link_to_drop() {
	connectAtBoot(2000);
	requestAt(10000);
	assertState(WifiConnectionPhase::WaitingForOldLink, WifiStatus::Connecting);

	// The old link is still up: not a success
	const WifiConnectionActions lingering = stepAt(10100);
	TEST_ASSERT_FALSE(lingering.hasConnected);
	TEST_ASSERT_FALSE(lingering.saveNewCredentials);
	TEST_ASSERT_TRUE(lingering.stopMdns);
	assertState(WifiConnectionPhase::WaitingForOldLink, WifiStatus::Connecting);

	// It drops, then the new network connects
	inputs.isLinkUp = false;
	stepAt(10500);
	assertState(WifiConnectionPhase::Connecting, WifiStatus::Connecting);
	inputs.isLinkUp = true;
	const WifiConnectionActions connected = stepAt(13000);
	TEST_ASSERT_TRUE(connected.hasConnected);
	TEST_ASSERT_TRUE(connected.saveNewCredentials);
	TEST_ASSERT_EQUAL_UINT32(13000, connection.connectedSince);
}

// If the old link never drops, the attempt times out like any other
void test_times_out_when_the_old_link_never_drops() {
	connectAtBoot(2000);
	requestAt(10000);
	const WifiConnectionActions failed = stepAt(10000 + gizmo::WIFI_CONNECT_TIMEOUT_MS);
	TEST_ASSERT_TRUE(failed.hasFailed);
	TEST_ASSERT_TRUE(failed.dropNewCredentials);
	assertState(WifiConnectionPhase::Idle, WifiStatus::Disconnected);
}

// A new request restarts the attempt, even in the middle of another one
void test_restarts_the_attempt_on_a_new_request() {
	requestAt(0);
	requestAt(8000);
	assertState(WifiConnectionPhase::Connecting, WifiStatus::Connecting);
	TEST_ASSERT_FALSE(stepAt(8000 + gizmo::WIFI_CONNECT_TIMEOUT_MS - 1).hasFailed);
	TEST_ASSERT_TRUE(stepAt(8000 + gizmo::WIFI_CONNECT_TIMEOUT_MS).hasFailed);
}

/******************************** Hotspot ********************************/

// The hotspot closes once the Wi-Fi has been back for a while
void test_closes_the_hotspot_after_the_delay() {
	inputs.isAccessPointOn = true;
	connectAtBoot(2000);
	TEST_ASSERT_FALSE(stepAt(2000 + gizmo::ACCESS_POINT_SHUTDOWN_DELAY_MS - 1).stopAccessPoint);
	TEST_ASSERT_TRUE(stepAt(2000 + gizmo::ACCESS_POINT_SHUTDOWN_DELAY_MS).stopAccessPoint);

	// Still on (it could not be closed): ask again, until it's off
	TEST_ASSERT_TRUE(stepAt(2000 + gizmo::ACCESS_POINT_SHUTDOWN_DELAY_MS + 1).stopAccessPoint);
	inputs.isAccessPointOn = false;
	TEST_ASSERT_FALSE(stepAt(2000 + gizmo::ACCESS_POINT_SHUTDOWN_DELAY_MS + 2).stopAccessPoint);
}

// The hotspot used to close before the answer of the setup page left the device, so the phone never saw that the connection worked
void test_closes_the_hotspot_a_moment_after_the_setup_page_got_its_answer() {
	stepAt(0);
	inputs.isAccessPointOn = true;
	requestAt(5000);
	inputs.isLinkUp = true;
	stepAt(9000);

	// The page gets its answer
	inputs.isSetupAnswered = true;
	TEST_ASSERT_FALSE(stepAt(10000).stopAccessPoint);

	// It asks again: the hotspot doesn't stay on any longer
	inputs.isSetupAnswered = true;
	TEST_ASSERT_FALSE(stepAt(12000).stopAccessPoint);
	TEST_ASSERT_FALSE(stepAt(10000 + gizmo::SETUP_ANSWER_DELAY_MS - 1).stopAccessPoint);
	TEST_ASSERT_TRUE(stepAt(10000 + gizmo::SETUP_ANSWER_DELAY_MS).stopAccessPoint);
}

// The Wi-Fi page of a device on its network gets the same answer: it used to close the next hotspot as soon as it opened, maybe weeks later
void test_an_answer_without_a_hotspot_does_not_close_the_next_one() {
	connectAtBoot(2000);
	inputs.isSetupAnswered = true;
	stepAt(5000);

	// The router goes away long enough for the hotspot to open, then it comes back
	inputs.isLinkUp = false;
	stepAt(100000);
	TEST_ASSERT_TRUE(stepAt(100000 + gizmo::WIFI_CONNECT_TIMEOUT_MS).startAccessPoint);
	inputs.isAccessPointOn = true;
	inputs.isLinkUp = true;
	TEST_ASSERT_FALSE(stepAt(120000).stopAccessPoint);
	TEST_ASSERT_FALSE(stepAt(120000 + gizmo::SETUP_ANSWER_DELAY_MS).stopAccessPoint);
}

// When the new network drops right after the answer, the hotspot is needed again, so it stays on
void test_keeps_the_hotspot_when_the_link_drops_after_the_answer() {
	inputs.isAccessPointOn = true;
	connectAtBoot(2000);
	inputs.isSetupAnswered = true;
	stepAt(3000);
	inputs.isLinkUp = false;
	stepAt(4000);
	inputs.isLinkUp = true;
	stepAt(7000);
	TEST_ASSERT_FALSE(stepAt(3000 + gizmo::SETUP_ANSWER_DELAY_MS).stopAccessPoint);
}

/******************************** Network scans ********************************/

// A retry in the middle of a scan would cut it off, so it waits for the scan to end
void test_retry_waits_for_a_scan() {
	inputs.hasSavedCredentials = true;
	stepAt(0);
	stepAt(gizmo::WIFI_CONNECT_TIMEOUT_MS);
	inputs.isScanPending = true;
	const uint32_t retryAt = gizmo::WIFI_CONNECT_TIMEOUT_MS + gizmo::WIFI_RETRY_INTERVAL_MS;
	const WifiConnectionActions waiting = stepAt(retryAt);
	TEST_ASSERT_FALSE(waiting.startAttempt);
	TEST_ASSERT_TRUE(waiting.startAccessPoint);

	// The scan ends
	inputs.isScanPending = false;
	TEST_ASSERT_TRUE(stepAt(retryAt + 1000).startAttempt);
}

// New credentials don't wait: the user chose a network
void test_new_credentials_do_not_wait_for_a_scan() {
	inputs.isScanPending = true;
	TEST_ASSERT_TRUE(requestAt(1000).startAttempt);
}

/******************************** Requests waiting for their answer ********************************/

// New credentials wait for their answer to leave: a retry that is due must not try them early (the attempt then started twice, and the hotspot could change channel before the phone had its answer)
void test_no_retry_while_new_credentials_wait() {
	inputs.hasSavedCredentials = true;
	inputs.isAccessPointOn = true;
	inputs.isScanWanted = true;
	stepAt(1000);

	// The request arrives: nothing starts while its answer leaves, and the hotspot stays on
	inputs.hasNewCredentials = true;
	inputs.isAttemptWaiting = true;
	const WifiConnectionActions waiting = stepAt(1100);
	TEST_ASSERT_FALSE(waiting.startAttempt);
	TEST_ASSERT_TRUE(waiting.startAccessPoint);

	// Then the attempt starts, once
	inputs.isAttemptWaiting = false;
	TEST_ASSERT_TRUE(requestAt(1100 + gizmo::CONNECT_ANSWER_DELAY_MS).startAttempt);
	assertState(WifiConnectionPhase::Connecting, WifiStatus::Connecting);
	TEST_ASSERT_FALSE(stepAt(1101 + gizmo::CONNECT_ANSWER_DELAY_MS).startAttempt);
}

/******************************** Scan during the retries ********************************/

// The radio can't scan while it connects, so the setup page got an error whenever a retry of the saved network was under way (for example after moving house)
void test_pauses_the_retries_while_someone_scans() {
	// The saved network isn't there: the first attempt fails and the hotspot opens
	inputs.hasSavedCredentials = true;
	stepAt(0);
	TEST_ASSERT_TRUE(stepAt(gizmo::WIFI_CONNECT_TIMEOUT_MS).startAccessPoint);
	inputs.isAccessPointOn = true;

	// The next retry starts, then someone asks for the networks: the retry stops
	const uint32_t retryAt = gizmo::WIFI_CONNECT_TIMEOUT_MS + gizmo::WIFI_RETRY_INTERVAL_MS;
	TEST_ASSERT_TRUE(stepAt(retryAt).startAttempt);
	inputs.isScanWanted = true;
	const WifiConnectionActions paused = stepAt(retryAt + 1000);
	TEST_ASSERT_TRUE(paused.stopAttempt);
	TEST_ASSERT_FALSE(paused.hasFailed);
	assertState(WifiConnectionPhase::Idle, WifiStatus::Disconnected);

	// No retry while the pause lasts, and the attempt is stopped only once
	for (uint32_t now = retryAt + 2000; now <= retryAt + 50000; now += 1000) {
		const WifiConnectionActions actions = stepAt(now);
		TEST_ASSERT_FALSE(actions.startAttempt);
		TEST_ASSERT_FALSE(actions.stopAttempt);
		TEST_ASSERT_TRUE(actions.startAccessPoint);
	}

	// The saved network is tried again as soon as the pause is over
	inputs.isScanWanted = false;
	TEST_ASSERT_TRUE(stepAt(retryAt + 51000).startAttempt);
}

// A network picked on the setup page is tried right away, and its attempt never stops for a scan
void test_never_pauses_new_credentials() {
	inputs.hasSavedCredentials = true;
	inputs.isAccessPointOn = true;
	inputs.isScanWanted = true;
	TEST_ASSERT_TRUE(requestAt(1000).startAttempt);
	TEST_ASSERT_FALSE(stepAt(2000).stopAttempt);
	assertState(WifiConnectionPhase::Connecting, WifiStatus::Connecting);

	// The attempt works
	inputs.isLinkUp = true;
	TEST_ASSERT_TRUE(stepAt(3000).saveNewCredentials);
	assertState(WifiConnectionPhase::Connected, WifiStatus::Connected);
}

// With the hotspot off nobody is on the setup page (the Wi-Fi dropped after a scan from the web app), so the retries go on
void test_keeps_retrying_without_the_hotspot() {
	inputs.hasSavedCredentials = true;
	inputs.isScanWanted = true;
	TEST_ASSERT_TRUE(stepAt(0).startAttempt);
	TEST_ASSERT_FALSE(stepAt(1000).stopAttempt);
	assertState(WifiConnectionPhase::Connecting, WifiStatus::Disconnected);
}

/******************************** Delayed requests ********************************/

// Closing the hotspot in the same moment the setup page asked for the result could cut off the answer
void test_waits_before_a_delayed_request_is_due() {
	gizmo::DelayedRequest request;
	TEST_ASSERT_FALSE(gizmo::isRequestDue(request, 5000, 3000));
	gizmo::requestLater(request, 5000);
	TEST_ASSERT_FALSE(gizmo::isRequestDue(request, 5000, 3000));
	TEST_ASSERT_FALSE(gizmo::isRequestDue(request, 7999, 3000));
	TEST_ASSERT_TRUE(gizmo::isRequestDue(request, 8000, 3000));
}

// A page that keeps asking doesn't put the request off forever
void test_asking_again_keeps_the_first_time() {
	gizmo::DelayedRequest request;
	gizmo::requestLater(request, 5000);
	gizmo::requestLater(request, 7000);
	TEST_ASSERT_TRUE(gizmo::isRequestDue(request, 8000, 3000));
}

// The wait stays right when millis() wraps around
void test_delayed_request_across_the_millis_rollover() {
	gizmo::DelayedRequest request;
	gizmo::requestLater(request, 0xFFFFFF00UL);
	TEST_ASSERT_FALSE(gizmo::isRequestDue(request, 0x00000100UL, 3000));
	TEST_ASSERT_TRUE(gizmo::isRequestDue(request, 0x00000AB8UL, 3000));
}

/******************************** millis() rollover ********************************/

// The timeouts stay right when millis() wraps around (after about 49.7 days)
void test_times_out_across_the_millis_rollover() {
	inputs.hasSavedCredentials = true;
	const uint32_t startedAt = 0xFFFFF000UL;
	connection.retryWaitStartedAt = startedAt;
	stepAt(startedAt);
	assertState(WifiConnectionPhase::Connecting, WifiStatus::Disconnected);
	TEST_ASSERT_FALSE(stepAt(0xFFFFFFF0UL).hasFailed);
	TEST_ASSERT_FALSE(stepAt(static_cast<uint32_t>(startedAt + gizmo::WIFI_CONNECT_TIMEOUT_MS - 1)).hasFailed);
	TEST_ASSERT_TRUE(stepAt(static_cast<uint32_t>(startedAt + gizmo::WIFI_CONNECT_TIMEOUT_MS)).hasFailed);
}

// Run all the Wi-Fi connection tests
int main() {
	UNITY_BEGIN();
	RUN_TEST(test_tries_the_saved_network_at_boot);
	RUN_TEST(test_opens_the_hotspot_without_a_saved_network);
	RUN_TEST(test_connects_to_the_saved_network);
	RUN_TEST(test_retries_after_a_timeout);
	RUN_TEST(test_reconnects_right_away_when_the_link_drops);
	RUN_TEST(test_takes_a_link_that_comes_back_on_its_own);
	RUN_TEST(test_saves_new_credentials_that_work);
	RUN_TEST(test_drops_new_credentials_that_fail);
	RUN_TEST(test_waits_for_the_old_link_to_drop);
	RUN_TEST(test_times_out_when_the_old_link_never_drops);
	RUN_TEST(test_restarts_the_attempt_on_a_new_request);
	RUN_TEST(test_closes_the_hotspot_after_the_delay);
	RUN_TEST(test_closes_the_hotspot_a_moment_after_the_setup_page_got_its_answer);
	RUN_TEST(test_an_answer_without_a_hotspot_does_not_close_the_next_one);
	RUN_TEST(test_keeps_the_hotspot_when_the_link_drops_after_the_answer);
	RUN_TEST(test_retry_waits_for_a_scan);
	RUN_TEST(test_new_credentials_do_not_wait_for_a_scan);
	RUN_TEST(test_no_retry_while_new_credentials_wait);
	RUN_TEST(test_pauses_the_retries_while_someone_scans);
	RUN_TEST(test_never_pauses_new_credentials);
	RUN_TEST(test_keeps_retrying_without_the_hotspot);
	RUN_TEST(test_waits_before_a_delayed_request_is_due);
	RUN_TEST(test_asking_again_keeps_the_first_time);
	RUN_TEST(test_delayed_request_across_the_millis_rollover);
	RUN_TEST(test_times_out_across_the_millis_rollover);
	return UNITY_END();
}
