import { delay, getErrorPayload, translate } from './useGizmoUtils.js';

// Wi-Fi connection status codes returned by the device
const connectionStatus = Object.freeze({
    WIFI_TRY: 2,
    WIFI_OK: 1,
    WIFI_KO: 0
});

const REQUEST_TIMEOUT = 10000; // Milliseconds before a request gives up (the device answers in well under a second, so a longer silence means it's gone)
const POLL_REQUEST_TIMEOUT = 5000; // Milliseconds before a poll counts as lost, and the next one asks again (a phone that leaves the hotspot for a moment gets no answer at all)
const POLL_INTERVAL = 1000; // Milliseconds between two polls of the device
const SCAN_TIMEOUT = 25000; // Milliseconds for a Wi-Fi scan (about 4 seconds, after up to 13 while the device tries its saved network)
const CONNECTION_TIMEOUT = 60000; // Milliseconds for a Wi-Fi connection attempt (13 seconds on the device, and time for the phone to find the hotspot again)

// Refuse a successful answer that isn't JSON: ofetch's parser never fails, it hands back the raw text, which then read as an empty answer (an error status is left to ofetch, so the error keeps its status for handleBackendErrors)
const refuseNonJsonAnswer = ({ response }) => {
    if (response.ok && typeof response._data === 'string') {
        throw new Error(translate('gizmo.api.invalidResponse'));
    }
};

// Read the data of an answer of the device, which must be an object: anything else is an answer the app can't use, so it fails with a message instead of carrying on with nothing
export const readData = response => {
    const data = response?.data;
    if (data === null || typeof data !== 'object' || Array.isArray(data)) {
        throw new Error(translate('gizmo.api.invalidResponse'));
    }
    return data;
};

// Fetch either the real ESP endpoint or the local Nitro mock endpoint (the base address comes from the runtime config: espBaseUrl)
export const fetchEsp = (path, options = {}) => {
    const runtimeConfig = useRuntimeConfig();
    const baseUrl = (runtimeConfig.public.espBaseUrl || '').trim();
    const normalizedBaseUrl = baseUrl ? baseUrl.replace(/\/$/, '') : '';
    const normalizedPath = path.startsWith('/') ? path : `/${path}`;
    const resolvedUrl = normalizedBaseUrl ? `${normalizedBaseUrl}${normalizedPath}` : normalizedPath;

    // Answers must be JSON, unless the caller asks for another type (the camera's snapshot is a blob, and takes its time); the caller's own onResponse hooks still run, after this check
    if (options.responseType) {
        return $fetch(resolvedUrl, options);
    }
    const onResponse = [refuseNonJsonAnswer, ...[options.onResponse ?? []].flat()];
    return $fetch(resolvedUrl, { timeout: REQUEST_TIMEOUT, ...options, onResponse });
};

// Read a route of the device until its answer is ready: only an error of the device itself ends the wait, anything else is asked again (the hotspot follows the channel of the new network, so the phone loses it for a moment, and the network it falls back to can answer in the place of the device)
const pollDevice = async ({ request, isReady, timeout, timeoutMessageKey, noAnswerMessageKey = 'gizmo.api.noAnswer' }) => {
    const deadline = Date.now() + timeout;
    let wasAnswered = true;

    // Ask the device every second until the time is up
    while (Date.now() < deadline) {
        await delay(POLL_INTERVAL);

        try {
            const data = await request();
            wasAnswered = true;
            if (isReady(data)) return data;
        } catch (error) {
            if (getErrorPayload(error)?.errorId) throw error;
            wasAnswered = false;
        }
    }

    // Say whether the device is still busy, or gone
    throw new Error(translate(wasAnswered ? timeoutMessageKey : noAnswerMessageKey));
};

// Read the networks found by the device: this starts a scan, unless it only waits for the results of the last one
const readNetworks = async ({ isWaiting = false } = {}) => {
    const response = await fetchEsp('/api/networks', {
        query: isWaiting ? { scan: 0 } : {},
        retry: 0,
        timeout: POLL_REQUEST_TIMEOUT
    });
    return readData(response);
};

// Scan the Wi-Fi networks, and wait for the results
export const getNetworks = async () => {
    // Start the scan: the answer has the networks of the scan before it
    const networksData = await readNetworks();
    if (!networksData.isScanning) return networksData;

    // Wait for the networks of this one
    return await pollDevice({
        request: () => readNetworks({ isWaiting: true }),
        isReady: data => !data.isScanning,
        timeout: SCAN_TIMEOUT,
        timeoutMessageKey: 'gizmo.api.backendErrors.wifi_scan_failed'
    });
};

// Fetch the details of the device: name, firmware, uptime, memory, saved network, address and signal
export const getDevice = async () => {
    const response = await fetchEsp('/api/device', { retry: 0, timeout: POLL_REQUEST_TIMEOUT });
    return readData(response);
};

// Ask the device to restart (it answers first, and restarts about a second later)
export const restartDevice = async () => {
    await fetchEsp('/api/restart', { method: 'POST' });
};

// Ask the device to forget the saved network (it answers first, then restarts into its setup hotspot)
export const forgetWifi = async () => {
    await fetchEsp('/api/forget-wifi', { method: 'POST' });
};

// Read the status of the Wi-Fi connection attempt
const readConnection = async () => {
    const response = await fetchEsp('/api/check-connection', { retry: 0, timeout: POLL_REQUEST_TIMEOUT });
    return readData(response);
};

// Wait until the Wi-Fi connection attempt to a network completes, and return where the device is
const waitForConnection = async ssid => {
    const data = await pollDevice({
        request: readConnection,
        isReady: ({ connectionStatus: status }) => Number(status) !== connectionStatus.WIFI_TRY,
        timeout: CONNECTION_TIMEOUT,
        timeoutMessageKey: 'gizmo.api.wifiTimeout',
        noAnswerMessageKey: 'gizmo.api.wifiDeviceLost'
    });

    // Check how the attempt ended (on another network: it failed while the device could not answer, and the device went back to the saved one)
    const status = Number(data.connectionStatus);
    if (status === connectionStatus.WIFI_KO || (data.ssid && data.ssid !== ssid)) {
        throw new Error(translate('gizmo.api.wifiWrongCredentials'));
    }
    if (status !== connectionStatus.WIFI_OK) {
        throw new Error(translate('gizmo.api.wifiUnknownStatus'));
    }

    // Return the network, address and hostname
    return {
        ssid: data.ssid || '',
        ip: data.ip || '',
        hostname: data.hostname || ''
    };
};

// Send Wi-Fi credentials and wait for the final connection result
export const connectToWiFi = async (ssid, password) => {
    try {
        // Call the device API to start the Wi-Fi connection process
        const response = await fetchEsp('/api/connect', {
            method: 'POST',
            body: {
                ssid,
                password
            }
        });

        // If the device is trying to connect, start polling for the result
        if (Number(response.data?.connectionStatus) === connectionStatus.WIFI_TRY) {
            return await waitForConnection(ssid);
        }

        // If the device returned an immediate failure, throw an error
        throw new Error(translate('gizmo.api.wifiFailed'));
    } catch (error) {
        if (error instanceof Error) throw error;
        throw new Error(translate('gizmo.api.wifiConnectError'));
    }
};