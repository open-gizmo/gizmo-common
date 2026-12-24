import { delay, isRequestError, translate } from './useGizmoUtils.js';

// Wi-Fi connection status codes returned by the device
const connectionStatus = Object.freeze({
    WIFI_TRY: 2,
    WIFI_OK: 1,
    WIFI_KO: 0
});

// Longest wait for an answer (the device answers in well under a second, so a longer silence means it's gone)
const REQUEST_TIMEOUT_MS = 10000;

// How long to wait for the result of a connection (the device tries for 12.5 s, and the phone can take a while to find it again), and for each answer
const CONNECTION_TIMEOUT_MS = 60000;
const CONNECTION_POLL_TIMEOUT_MS = 4000;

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
    return $fetch(resolvedUrl, { timeout: REQUEST_TIMEOUT_MS, ...options, onResponse });
};

// Fetch the list of visible Wi-Fi networks
export const getNetworks = async () => {
    const response = await fetchEsp('/api/networks');
    return readData(response);
};

// Fetch the details of the device: name, firmware, uptime, memory, saved network, address and signal
export const getDevice = async () => {
    const response = await fetchEsp('/api/device', { retry: 0 });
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

// Read the result of the connection attempt once: the network and the address of the device, or null while there is no result yet
const readConnectionResult = async ssid => {
    const response = await fetchEsp('/api/check-connection', { retry: 0, timeout: CONNECTION_POLL_TIMEOUT_MS });
    const data = readData(response);

    // Check the status of the attempt
    switch (Number(data.connectionStatus)) {
        // Trying to connect
        case connectionStatus.WIFI_TRY:
            return null;

        // Connected, but not to the network asked for: the attempt failed, and the device went back to the saved network meanwhile
        case connectionStatus.WIFI_OK:
            if (data.ssid && data.ssid !== ssid) {
                throw new Error(translate('gizmo.api.wifiWrongCredentials'));
            }
            return {
                ssid: data.ssid || '',
                ip: data.ip || '',
                hostname: data.hostname || ''
            };

        // Connection failed
        case connectionStatus.WIFI_KO:
            throw new Error(translate('gizmo.api.wifiWrongCredentials'));

        // Unknown status code
        default:
            throw new Error(translate('gizmo.api.wifiUnknownStatus'));
    }
};

// Poll the device until the Wi-Fi connection attempt completes
const checkWiFiConnectionPolling = async ssid => {
    const deadline = Date.now() + CONNECTION_TIMEOUT_MS;
    let isDeviceLost = false;

    // Ask every second for the result of the attempt
    while (Date.now() < deadline) {
        try {
            const result = await readConnectionResult(ssid);
            if (result) return result;
            isDeviceLost = false;
        } catch (error) {
            // Keep asking when nothing answers: the hotspot of the device moves to the channel of the router when it connects, so the phone drops off it for a few seconds
            if (!isRequestError(error) || error.response) throw error;
            isDeviceLost = true;
        }

        // Wait 1 second before the next polling attempt
        await delay(1000);
    }

    // Without a result in time, say whether the device was still there (a phone that left the hotspot can't know that it worked)
    throw new Error(translate(isDeviceLost ? 'gizmo.api.wifiDeviceLost' : 'gizmo.api.wifiTimeout'));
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
            return await checkWiFiConnectionPolling(ssid);
        }

        // If the device returned an immediate failure, throw an error
        throw new Error(translate('gizmo.api.wifiFailed'));
    } catch (error) {
        if (error instanceof Error) throw error;
        throw new Error(translate('gizmo.api.wifiConnectError'));
    }
};