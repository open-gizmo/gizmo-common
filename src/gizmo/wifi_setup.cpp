#include "wifi_setup.h"

// Wi-Fi setup, only available on Arduino targets (native test builds skip it)
#ifdef ARDUINO

#include <ArduinoJson.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <WiFi.h>
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <mdns.h>
#include <vector>

#include "http.h"
#include "log.h"
#include "text.h"
#include "wifi_scan.h"

/*
The main loop never waits inside a Wi-Fi retry loop.
Instead it starts a connection attempt, polls its progress across later loop iterations,
and keeps the setup hotspot available while the device has no working network.
*/

namespace {
	constexpr uint16_t DNS_PORT = 53; // DNS port for the captive portal

	constexpr uint32_t MDNS_NAME_INTERVAL_MS = 1000; // How often to read the mDNS name, which can change after mDNS starts

	// NVS namespace and keys of the saved network (names are limited to 15 characters)
	constexpr char STORAGE_NAMESPACE[] = "gizmo-wifi";
	constexpr char SSID_KEY[] = "ssid";
	constexpr char PASSWORD_KEY[] = "password";

	/******************************** Shared state ********************************/

	// Project settings
	gizmo::WifiSetupOptions setupOptions = { "Gizmo", "gizmo", "/", nullptr };

	// Status shared with the web server task
	volatile gizmo::WifiStatus wifiStatus = gizmo::WifiStatus::Disconnected;
	volatile bool accessPointEnabled = false;
	std::atomic<bool> isSetupAnswered(false); // The setup page was told that the connection works, so the hotspot can close

	// A network name and password
	struct WifiCredentials {
		char ssid[gizmo::WIFI_SSID_SIZE] = "";
		char password[gizmo::WIFI_PASSWORD_SIZE] = "";
	};

	// Connection state (used by the main loop only): the connection itself is a state machine in wifi_connection.*, with its timeouts
	struct WifiRuntimeState {
		bool mdnsActive = false;
		uint32_t mdnsNameReadAt = 0; // When the mDNS name was last read
		gizmo::WifiConnection connection;
		WifiCredentials attemptCredentials; // What the current attempt uses (newer ones can arrive from the web app meanwhile)
	};

	// Create the connection state instance
	WifiRuntimeState wifiState;

	// Saved credentials (RAM copy of NVS) and new ones from the web server, kept apart until they work
	WifiCredentials savedCredentials;
	WifiCredentials pendingCredentials;
	bool hasPendingCredentials = false;

	// Requests of the web server for the main loop
	gizmo::DelayedRequest connectionRequest;
	bool isScanHeld = false; // The retries of the saved network are paused, so the radio can scan
	uint32_t scanRequestedAt = 0;

	// Guards the credentials, the requests and the mDNS name
	portMUX_TYPE credentialsMux = portMUX_INITIALIZER_UNLOCKED;

	// mDNS name the device answers on now, empty while mDNS is off (read by the web server task)
	char activeHostname[MDNS_NAME_BUF_LEN] = "";

	// DNS server that answers every name with the hotspot address (created on first use, so projects that don't use the Wi-Fi setup don't pay for it)
	DNSServer *dnsServer = nullptr;

	/******************************** Credentials ********************************/

	// Load the saved network from NVS into the RAM copy
	void loadSavedCredentials() {
		Preferences preferences;
		WifiCredentials credentials;

		// Read the saved network, if any
		if (preferences.begin(STORAGE_NAMESPACE, true)) {
			preferences.getString(SSID_KEY, credentials.ssid, sizeof(credentials.ssid));
			preferences.getString(PASSWORD_KEY, credentials.password, sizeof(credentials.password));
			preferences.end();
		}

		// Update the RAM copy
		portENTER_CRITICAL(&credentialsMux);
		savedCredentials = credentials;
		portEXIT_CRITICAL(&credentialsMux);
	}

	// Save the credentials that just worked to NVS and to the RAM copy
	void saveWorkingCredentials(const WifiCredentials &credentials) {
		Preferences preferences;

		// Write the network to NVS
		const bool isOpen = preferences.begin(STORAGE_NAMESPACE, false);
		const bool isSaved = isOpen && preferences.putString(SSID_KEY, credentials.ssid) > 0 && preferences.putString(PASSWORD_KEY, credentials.password) == strlen(credentials.password);
		if (isOpen) {
			preferences.end();
		}
		if (!isSaved) {
			gizmo::printLogln("Failed to save the new Wi-Fi credentials");
		}

		// Update the RAM copy (even if the flash write failed, so the device keeps using the working network)
		portENTER_CRITICAL(&credentialsMux);
		savedCredentials = credentials;
		portEXIT_CRITICAL(&credentialsMux);
	}

	// Copy the credentials to try next: the pending ones if any, otherwise the saved ones
	void readCredentialsToTry(WifiCredentials &credentials) {
		portENTER_CRITICAL(&credentialsMux);
		credentials = hasPendingCredentials ? pendingCredentials : savedCredentials;
		portEXIT_CRITICAL(&credentialsMux);
	}

	// Forget the pending credentials once their attempt is over, unless newer ones arrived meanwhile (those are still to be tried): false if the network was forgotten during the attempt, so it must not be saved
	bool finishPendingCredentials() {
		portENTER_CRITICAL(&credentialsMux);
		const bool isStillWanted = hasPendingCredentials;
		if (!connectionRequest.isPending) {
			pendingCredentials = WifiCredentials();
			hasPendingCredentials = false;
		}
		portEXIT_CRITICAL(&credentialsMux);
		return isStillWanted;
	}

	// Check and clear a connection request from the web server, once its answer had the time to leave (the time is read under the lock, so it can't be older than the request)
	bool takeConnectionRequest() {
		portENTER_CRITICAL(&credentialsMux);
		const bool isDue = gizmo::isRequestDue(connectionRequest, millis(), gizmo::CONNECT_ANSWER_DELAY_MS);
		if (isDue) {
			connectionRequest.isPending = false;
		}
		portEXIT_CRITICAL(&credentialsMux);
		return isDue;
	}

	// Check whether a connection request is still waiting for its answer to leave
	bool isConnectionRequestWaiting() {
		portENTER_CRITICAL(&credentialsMux);
		const bool isWaiting = connectionRequest.isPending;
		portEXIT_CRITICAL(&credentialsMux);
		return isWaiting;
	}

	// Check whether a network is saved
	bool hasSavedCredentials() {
		portENTER_CRITICAL(&credentialsMux);
		const bool hasSsid = savedCredentials.ssid[0] != '\0';
		portEXIT_CRITICAL(&credentialsMux);
		return hasSsid;
	}

	// Queue a connection attempt with new credentials (called from the web server task)
	void queueConnectionAttempt(const char *ssid, const char *password) {
		// Hand the new credentials over to the main loop
		portENTER_CRITICAL(&credentialsMux);
		gizmo::copyString(pendingCredentials.ssid, ssid, sizeof(pendingCredentials.ssid));
		gizmo::copyString(pendingCredentials.password, password, sizeof(pendingCredentials.password));
		hasPendingCredentials = true;
		gizmo::requestLater(connectionRequest, millis());
		isScanHeld = false; // A network is picked: if it doesn't work, the device goes back to the saved one without waiting for the end of the pause

		// Report the attempt as in progress right away (under the lock, so the main loop can't report an older status meanwhile)
		wifiStatus = gizmo::WifiStatus::Connecting;
		portEXIT_CRITICAL(&credentialsMux);
	}

	// Check whether new credentials from the web app are waiting to be tried or saved
	bool hasNewCredentials() {
		portENTER_CRITICAL(&credentialsMux);
		const bool hasCredentials = hasPendingCredentials;
		portEXIT_CRITICAL(&credentialsMux);
		return hasCredentials;
	}

	// Publish the status for the web app: Connecting while a request waits for the main loop, otherwise the state of the connection
	void publishWifiStatus() {
		portENTER_CRITICAL(&credentialsMux);
		wifiStatus = connectionRequest.isPending ? gizmo::WifiStatus::Connecting : gizmo::getWifiConnectionStatus(wifiState.connection);
		portEXIT_CRITICAL(&credentialsMux);
	}

	// Pause the retries of the saved network for a while, from the last request of the networks (called from the web server task)
	void holdRetriesForScan() {
		portENTER_CRITICAL(&credentialsMux);
		scanRequestedAt = millis();
		isScanHeld = true;
		portEXIT_CRITICAL(&credentialsMux);
	}

	// Check whether the retries are paused for a scan, and end the pause when its time is over
	bool isScanWanted() {
		portENTER_CRITICAL(&credentialsMux);
		if (isScanHeld && millis() - scanRequestedAt >= gizmo::SCAN_HOLD_MS) {
			isScanHeld = false;
		}
		const bool isHeld = isScanHeld;
		portEXIT_CRITICAL(&credentialsMux);
		return isHeld;
	}

	/******************************** mDNS and hotspot ********************************/

	// Remember the mDNS name the device answers on
	void setActiveHostname(const char *hostname) {
		portENTER_CRITICAL(&credentialsMux);
		gizmo::copyString(activeHostname, hostname, sizeof(activeHostname));
		portEXIT_CRITICAL(&credentialsMux);
	}

	// Read the mDNS name from time to time: when another device on the network has it already, mDNS adds a number to it (gizmo-camera-2)
	void refreshActiveHostname() {
		if (millis() - wifiState.mdnsNameReadAt < MDNS_NAME_INTERVAL_MS) {
			return;
		}
		wifiState.mdnsNameReadAt = millis();

		// Ask mDNS for the name (from the main loop only, which also starts and stops it)
		char hostname[MDNS_NAME_BUF_LEN] = "";
		if (mdns_hostname_get(hostname) == ESP_OK) {
			setActiveHostname(hostname);
		}
	}

	// Stop mDNS service if active
	void stopMdns() {
		if (!wifiState.mdnsActive) {
			return;
		}
		setActiveHostname("");
		MDNS.end();
		wifiState.mdnsActive = false;
		gizmo::printLogln("mDNS stopped");
	}

	// Start mDNS service
	void startMdns() {
		// Don't start mDNS if not connected to Wi-Fi
		if (WiFi.status() != WL_CONNECTED) {
			stopMdns();
			return;
		}

		// If mDNS is already active, only check its name
		if (wifiState.mdnsActive) {
			refreshActiveHostname();
			return;
		}

		// Start mDNS with the configured hostname
		if (!MDNS.begin(setupOptions.hostname)) {
			gizmo::printLogfln("Failed to start mDNS on http://%s.local", setupOptions.hostname);
			return;
		}

		// Advertise the HTTP service on mDNS
		MDNS.addService("http", "tcp", 80);
		wifiState.mdnsActive = true;
		gizmo::printLogfln("mDNS ready on http://%s.local", setupOptions.hostname);
	}

	// Turn the setup hotspot on, with a DNS server for the captive portal
	bool startAccessPoint() {
		stopMdns();

		// If the hotspot is already on, nothing to do
		if (accessPointEnabled) {
			return true;
		}

		// Start the open hotspot
		accessPointEnabled = WiFi.softAP(setupOptions.accessPointName);
		if (!accessPointEnabled) {
			gizmo::printLogfln("Failed to start access point with SSID: %s", setupOptions.accessPointName);
			return false;
		}

		// Answer every DNS name with the hotspot address, so phones open the setup page
		if (dnsServer == nullptr) {
			dnsServer = new DNSServer();
		}
		dnsServer->start(DNS_PORT, "*", WiFi.softAPIP());
		gizmo::printLogfln("Access point ready on http://%s", WiFi.softAPIP().toString().c_str());
		return true;
	}

	// Turn the setup hotspot off
	void stopAccessPoint() {
		if (dnsServer != nullptr) {
			dnsServer->stop();
		}
		accessPointEnabled = !WiFi.softAPdisconnect(true); // Switch the hotspot off: clearing its settings alone leaves it on, open and named ESP_XXXXXX
		if (!accessPointEnabled) {
			gizmo::printLogln("Wi-Fi is back, access point turned off");
		}
	}

	/******************************** Connection attempts ********************************/

	// Start a connection attempt with the pending credentials, or the saved ones (disconnecting is asynchronous, so the old link can linger: the state machine waits for it to drop)
	void beginConnectionAttempt() {
		WifiCredentials &credentials = wifiState.attemptCredentials;
		readCredentialsToTry(credentials);

		// If the SSID is empty, there is nothing to try (the attempt times out and the hotspot stays on)
		if (credentials.ssid[0] == '\0') {
			return;
		}
		WiFi.disconnect();
		WiFi.begin(credentials.ssid, credentials.password);
		gizmo::printLogfln("Connecting to Wi-Fi SSID: %s", credentials.ssid);
	}

	// Save the new credentials that just worked (the ones of the attempt: the pending ones may be newer, and not tried yet)
	void saveNewCredentials() {
		if (finishPendingCredentials()) {
			saveWorkingCredentials(wifiState.attemptCredentials);
		}
	}

	// Drop the new credentials that didn't work
	void dropNewCredentials() {
		finishPendingCredentials();
		gizmo::printLogln("The new Wi-Fi credentials didn't work");
	}

	/******************************** Network scan ********************************/

	// The scan and the networks it found, guarded by networksMutex (asked by the web server task, started by the main loop, ended by the Wi-Fi event task)
	gizmo::WifiScan wifiScan;
	std::vector<gizmo::ScannedNetwork> cachedNetworks;
	SemaphoreHandle_t networksMutex = nullptr;
	StaticSemaphore_t networksMutexBuffer;

	// Read the scan results from the Wi-Fi stack, and free them there
	std::vector<gizmo::ScannedNetwork> collectScannedNetworks() {
		const int networkCount = WiFi.scanComplete();
		std::vector<gizmo::ScannedNetwork> scannedNetworks;
		for (int index = 0; index < networkCount; index++) {
			gizmo::ScannedNetwork network;
			gizmo::copyString(network.ssid, WiFi.SSID(index).c_str(), sizeof(network.ssid));
			network.rssi = WiFi.RSSI(index);
			network.channel = WiFi.channel(index);
			network.secured = WiFi.encryptionType(index) != WIFI_AUTH_OPEN;
			gizmo::addScannedNetwork(scannedNetworks, network);
		}

		// Free the results, and return the networks
		WiFi.scanDelete();
		return scannedNetworks;
	}

	// Get the network scan ready: the lock, and the event that ends a scan
	void setupNetworkScan() {
		networksMutex = xSemaphoreCreateMutexStatic(&networksMutexBuffer);

		// Read the results when a scan completes (outside the lock), and keep the previous ones if it failed
		WiFi.onEvent([](arduino_event_id_t event, arduino_event_info_t info) {
			std::vector<gizmo::ScannedNetwork> scannedNetworks = collectScannedNetworks();
			const bool isSuccessful = info.wifi_scan_done.status == 0;
			xSemaphoreTake(networksMutex, portMAX_DELAY);
			if (gizmo::finishWifiScan(wifiScan, isSuccessful) && isSuccessful) {
				cachedNetworks.swap(scannedNetworks);
			}
			xSemaphoreGive(networksMutex);
		},
			ARDUINO_EVENT_WIFI_SCAN_DONE);
	}

	// Check whether a scan is waiting or running
	bool isNetworkScanPending() {
		xSemaphoreTake(networksMutex, portMAX_DELAY);
		const bool isPending = gizmo::isWifiScanPending(wifiScan);
		xSemaphoreGive(networksMutex);
		return isPending;
	}

	// Start the scan the web app asked for, once no connection attempt is in the way (it runs in the background)
	void manageNetworkScan() {
		xSemaphoreTake(networksMutex, portMAX_DELAY);
		const bool isScanDue = gizmo::stepWifiScan(wifiScan, millis(), gizmo::isWifiAttemptInProgress(wifiState.connection));
		xSemaphoreGive(networksMutex);
		if (!isScanDue) {
			return;
		}

		// Start scanning all the channels
		WiFi.scanDelete();
		if (WiFi.scanNetworks(true) != WIFI_SCAN_FAILED) {
			return;
		}

		// The scan didn't start (the Wi-Fi can still be busy ending a connection attempt): try again in a moment
		gizmo::printLogln("The Wi-Fi scan didn't start");
		xSemaphoreTake(networksMutex, portMAX_DELAY);
		gizmo::postponeWifiScan(wifiScan);
		xSemaphoreGive(networksMutex);
	}

	// Build the JSON payload of the networks found, and whether a scan is still on (while holding the lock)
	JsonDocument buildNetworksData() {
		JsonDocument doc;
		doc["isScanning"] = gizmo::isWifiScanPending(wifiScan);
		JsonArray array = doc["networks"].to<JsonArray>();

		// Add each network to the JSON array
		for (const gizmo::ScannedNetwork &network : cachedNetworks) {
			JsonObject item = array.add<JsonObject>();
			item["ssid"] = JsonString(network.ssid, JsonString::Copied);
			item["signal"] = network.rssi;
			item["quality"] = gizmo::getSignalQuality(network.rssi);
			item["channel"] = network.channel;
			item["secured"] = network.secured;
		}

		// Return the JSON document
		return doc;
	}

	/******************************** Web API ********************************/

	// Validate one credential field, sending an error response if it's invalid
	bool validateCredentialField(AsyncWebServerRequest *request, const char *fieldName, JsonVariantConst value, size_t maxLength, bool allowEmpty) {
		// Field must be present
		if (value.isNull()) {
			gizmo::printLogfln("Missing required %s value", fieldName);
			gizmo::sendErrorResponse(request, 400, "missing_required_fields", fieldName);
			return false;
		}

		// Field must be a string
		if (!value.is<const char *>()) {
			gizmo::printLogfln("Invalid %s type", fieldName);
			gizmo::sendErrorResponse(request, 400, "invalid_connection_field", fieldName);
			return false;
		}

		// Field must not be empty unless allowed
		const char *text = value.as<const char *>();
		if (!allowEmpty && text[0] == '\0') {
			gizmo::printLogfln("Missing required %s value", fieldName);
			gizmo::sendErrorResponse(request, 400, "missing_required_fields", fieldName);
			return false;
		}

		// Field must fit
		if (strlen(text) > maxLength) {
			gizmo::printLogfln("%s is too long: %u", fieldName, static_cast<unsigned>(strlen(text)));
			gizmo::sendErrorResponse(request, 400, "invalid_connection_field", fieldName);
			return false;
		}

		// Valid field
		return true;
	}

	// Register GET /api/networks: start a scan and return the networks found so far, or with ?scan=0 only see how the scan is going
	void setupNetworksRoute(AsyncWebServer &server) {
		server.on("/api/networks", HTTP_GET, [](AsyncWebServerRequest *request) {
			if (!gizmo::ensureCorsAllowed(request)) {
				return;
			}

			// Someone is picking a network: pause the retries of the saved one, since the radio can't scan while it connects
			holdRetriesForScan();

			// Ask for a scan (the main loop starts it), unless the web app only waits for the one it asked
			const AsyncWebParameter *scanParameter = request->getParam("scan");
			const bool isWaiting = scanParameter != nullptr && scanParameter->value() == "0";
			xSemaphoreTake(networksMutex, portMAX_DELAY);
			if (!isWaiting) {
				gizmo::requestWifiScan(wifiScan);
			}

			// Read the networks and the scan together
			const bool hasScanFailed = wifiScan.phase == gizmo::WifiScanPhase::Failed;
			JsonDocument doc = buildNetworksData();
			xSemaphoreGive(networksMutex);

			// Tell the web app that the scan it waits for failed
			if (hasScanFailed) {
				gizmo::sendErrorResponse(request, 500, "wifi_scan_failed", "Unable to scan Wi-Fi networks.");
				return;
			}
			gizmo::sendSuccessResponse(request, 200, &doc);
		});
	}

	// Register POST /api/connect: try new credentials (saved only once they work)
	void setupConnectRoute(AsyncWebServer &server) {
		server.on("/api/connect", HTTP_POST, gizmo::handleMissingBody, nullptr, [](AsyncWebServerRequest *request, uint8_t *data, size_t len, size_t index, size_t total) {
			// Read the JSON body
			JsonDocument doc;
			if (!gizmo::readJsonBody(request, data, len, index, total, doc)) {
				return;
			}

			// Validate the credential fields (the password can be empty for open networks)
			if (!validateCredentialField(request, "ssid", doc["ssid"], gizmo::WIFI_SSID_SIZE - 1, false) || !validateCredentialField(request, "password", doc["password"], gizmo::WIFI_PASSWORD_SIZE - 1, true)) {
				return;
			}

			// Try the new credentials
			queueConnectionAttempt(doc["ssid"].as<const char *>(), doc["password"].as<const char *>());

			// Send the response with the updated connection status
			JsonDocument responseDoc;
			responseDoc["connectionStatus"] = static_cast<int>(wifiStatus);
			gizmo::sendSuccessResponse(request, 200, &responseDoc);
		});

		// OPTIONS request for preflighted requests
		server.on("/api/connect", HTTP_OPTIONS, [](AsyncWebServerRequest *request) {
			gizmo::sendCorsPreflightResponse(request, "POST, OPTIONS");
		});
	}

	// Register GET /api/check-connection: report the status, and close the hotspot once connected
	void setupCheckConnectionRoute(AsyncWebServer &server) {
		server.on("/api/check-connection", HTTP_GET, [](AsyncWebServerRequest *request) {
			if (!gizmo::ensureCorsAllowed(request)) {
				return;
			}

			// Add the connection status
			const gizmo::WifiStatus status = wifiStatus;
			JsonDocument doc;
			doc["connectionStatus"] = static_cast<int>(status);

			// If connected, add the network, address and hostname
			if (status == gizmo::WifiStatus::Connected && WiFi.status() == WL_CONNECTED) {
				doc["ssid"] = WiFi.SSID();
				doc["ip"] = WiFi.localIP().toString();
				doc["hostname"] = gizmo::getActiveHostname() + ".local";
			}

			// Once connected, the setup page has its answer, so the hotspot can close a moment later
			if (status == gizmo::WifiStatus::Connected) {
				isSetupAnswered = true;
			}

			// Send the JSON response
			gizmo::sendSuccessResponse(request, 200, &doc);
		});
	}
}

namespace {
	/******************************** Request guard ********************************/

	// API paths a client of the setup hotspot may use: the Wi-Fi setup, and the device details (anyone nearby can join the open hotspot, so nothing else answers there)
	const char *const HOTSPOT_API_PATHS[] = { "/api/networks", "/api/connect", "/api/check-connection", "/api/device" };

	// Whether a request came in through the setup hotspot: from an address of its network, whichever address of the device it was sent to (a client of the hotspot can also reach the one on the local network)
	bool isHotspotRequest(AsyncWebServerRequest *request) {
		if (!accessPointEnabled || request->client() == nullptr) {
			return false;
		}
		const IPAddress hotspotAddress = WiFi.softAPIP();
		const uint32_t subnetMask = WiFi.softAPSubnetMask();
		const uint32_t clientAddress = request->client()->remoteIP();
		return request->client()->localIP() == hotspotAddress || (clientAddress & subnetMask) == (static_cast<uint32_t>(hotspotAddress) & subnetMask);
	}

	// Whether a host is an mDNS name, with or without .local
	bool isSameName(const String &host, String name) {
		name.toLowerCase();
		return name.length() != 0 && (host == name || host == name + ".local");
	}

	// Whether the Host header names this device: its IP address, or its mDNS name (with or without .local), with any port
	bool isDeviceHost(String host) {
		host.toLowerCase();
		const int portStart = host.indexOf(':');
		if (portStart >= 0) {
			host = host.substring(0, portStart);
		}
		if (host.length() == 0) {
			return false;
		}
		if (host == WiFi.localIP().toString()) {
			return true;
		}
		return isSameName(host, gizmo::getHostname()) || isSameName(host, gizmo::getActiveHostname());
	}

	// The check every API request passes besides its origin (see gizmo::setRequestGuard)
	const char *guardRequest(AsyncWebServerRequest *request) {
		// Through the hotspot: the setup only (the phone may have loaded the page under any name, so the Host isn't checked there)
		if (isHotspotRequest(request)) {
			for (const char *path : HOTSPOT_API_PATHS) {
				if (request->url() == path) {
					return nullptr;
				}
			}
			return "setup_hotspot_only";
		}

		// Through the local network: only under the device's own name or address, so a website that points its own name at the device (DNS rebinding) is refused
		return isDeviceHost(request->host()) ? nullptr : "host_not_allowed";
	}
}

namespace gizmo {
	// Start the Wi-Fi setup and register its web API (/api/networks, /api/connect, /api/check-connection)
	void setupWifi(AsyncWebServer &server, const WifiSetupOptions &options) {
		setupOptions = options;

		// Give the Wi-Fi the mDNS name too, so the router lists the device by it (the core applies it when the interface starts, so before WiFi.mode)
		if (setupOptions.hostname != nullptr && setupOptions.hostname[0] != '\0') {
			WiFi.setHostname(setupOptions.hostname);
		}

		// Station only: the hotspot starts when needed, with its name (WIFI_AP_STA would turn it on right away, open and named ESP_XXXXXX)
		WiFi.mode(WIFI_STA);
		loadSavedCredentials();

		// With no saved network, clear the last one from the Wi-Fi driver too: it keeps its own copy of the password in flash, so a forgotten network was still there
		if (!hasSavedCredentials() && WiFi.STA.begin()) {
			WiFi.disconnect(false, true);
		}

		// Refuse API requests under other names, and anything but the setup through the hotspot
		gizmo::setRequestGuard(guardRequest);

		// Get the network scan ready, then register the web API
		setupNetworkScan();
		setupNetworksRoute(server);
		setupConnectRoute(server);
		setupCheckConnectionRoute(server);
	}

	// Connect, retry, and run the setup hotspot (call on every loop iteration)
	void manageWifi() {
		// Answer DNS requests
		if (accessPointEnabled && dnsServer != nullptr) {
			dnsServer->processNextRequest();
		}

		// Move the connection on (wifi_connection.cpp decides, this runs what it asks for, in order)
		gizmo::WifiConnectionInputs inputs;
		inputs.now = millis();
		inputs.isLinkUp = WiFi.status() == WL_CONNECTED;
		inputs.isAttemptRequested = takeConnectionRequest();
		inputs.isAttemptWaiting = isConnectionRequestWaiting();
		inputs.hasNewCredentials = hasNewCredentials();
		inputs.hasSavedCredentials = hasSavedCredentials();
		inputs.isAccessPointOn = accessPointEnabled;
		inputs.isSetupAnswered = isSetupAnswered.exchange(false);
		inputs.isScanPending = isNetworkScanPending();
		inputs.isScanWanted = isScanWanted();
		const gizmo::WifiConnectionActions actions = gizmo::stepWifiConnection(wifiState.connection, inputs);

		// Stop mDNS while the network is down or changing
		if (actions.stopMdns) {
			stopMdns();
		}

		// Someone wants to scan: stop the retry of the saved network, which keeps the radio busy
		if (actions.stopAttempt) {
			WiFi.disconnect();
			gizmo::printLogln("Pausing the Wi-Fi retries for the network scan");
		}

		// An attempt timed out: drop new credentials that didn't work (the next attempt goes back to the saved network)
		if (actions.hasFailed) {
			if (actions.dropNewCredentials) {
				dropNewCredentials();
			}
			WiFi.disconnect();
			gizmo::printLogfln("Failed to connect to Wi-Fi, retrying in %lu ms", static_cast<unsigned long>(gizmo::WIFI_RETRY_INTERVAL_MS));
		}

		// An attempt worked: save the new credentials it used
		if (actions.hasConnected) {
			gizmo::printLogln("Wi-Fi connected!");
			if (actions.saveNewCredentials) {
				saveNewCredentials();
			}
		}

		// Start an attempt, or keep the hotspot available while there is no network
		if (actions.startAttempt) {
			beginConnectionAttempt();
		}
		if (actions.startAccessPoint) {
			startAccessPoint();
		}

		// Turn the setup hotspot off once it's not needed anymore, and answer on the mDNS name
		if (actions.stopAccessPoint) {
			stopAccessPoint();
		}
		if (actions.startMdns) {
			startMdns();
		}

		// Start the network scan the web app asked for, and tell it where the connection is
		manageNetworkScan();
		publishWifiStatus();
	}

	// Get the mDNS name of the device, without .local (empty before setupWifi)
	const char *getHostname() {
		return setupOptions.hostname != nullptr ? setupOptions.hostname : "";
	}

	// Get the mDNS name the device answers on now, without .local
	String getActiveHostname() {
		char hostname[MDNS_NAME_BUF_LEN];
		portENTER_CRITICAL(&credentialsMux);
		copyString(hostname, activeHostname, sizeof(hostname));
		portEXIT_CRITICAL(&credentialsMux);
		return hostname[0] != '\0' ? hostname : getHostname();
	}

	// Get the current connection status
	WifiStatus getWifiStatus() {
		return wifiStatus;
	}

	// Check whether the device is connected to Wi-Fi
	bool isWifiConnected() {
		return WiFi.status() == WL_CONNECTED;
	}

	// Check whether the setup hotspot is on
	bool isAccessPointActive() {
		return accessPointEnabled;
	}

	// Copy the saved network name, returning false if none is saved
	bool getSavedWifiSsid(char *ssid, size_t length) {
		portENTER_CRITICAL(&credentialsMux);
		gizmo::copyString(ssid, savedCredentials.ssid, length);
		portEXIT_CRITICAL(&credentialsMux);
		return length > 0 && ssid[0] != '\0';
	}

	// Forget the saved network (safe to call from the web server task)
	bool clearWifiCredentials() {
		Preferences preferences;

		// Remove the saved network from NVS
		const bool isOpen = preferences.begin(STORAGE_NAMESPACE, false);
		const bool isCleared = isOpen && preferences.clear();
		if (isOpen) {
			preferences.end();
		}

		// Clear the RAM copy, and the credentials being tried (so an attempt under way can't save them again)
		portENTER_CRITICAL(&credentialsMux);
		savedCredentials = WifiCredentials();
		pendingCredentials = WifiCredentials();
		hasPendingCredentials = false;
		connectionRequest.isPending = false;
		portEXIT_CRITICAL(&credentialsMux);
		return isCleared;
	}

	// Redirect hotspot clients to the setup page (call first in the server's not-found handler; true if it answered)
	bool handleCaptivePortalRequest(AsyncWebServerRequest *request, const EmbeddedAsset *assets, size_t assetCount) {
		// Only page requests from clients connected through the hotspot (LAN clients keep the normal pages)
		if (!isHotspotRequest(request)) {
			return false;
		}
		if (request->method() != HTTP_GET && request->method() != HTTP_HEAD) {
			return false;
		}

		// Never redirect the setup page itself (in any language, like /it/ap-setup), its files, or the API
		const String path = request->url();
		if (path.endsWith(setupOptions.setupPagePath) || path.startsWith("/api/")) {
			return false;
		}
		if (setupOptions.assetPathPrefix != nullptr && path.startsWith(setupOptions.assetPathPrefix)) {
			return false;
		}
		if (isEmbeddedFile(assets, assetCount, path.c_str())) {
			return false;
		}

		// Send everything else to the setup page
		request->redirect(setupOptions.setupPagePath);
		return true;
	}
}

#endif