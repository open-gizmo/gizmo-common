import { delay, isNetworkError, translate } from './useGizmoUtils.js';

const REQUEST_TIMEOUT_MS = 10000; // Longest wait for an answer (the device answers in well under a second, so a longer silence means it's gone)
const CONNECT_TIMEOUT_MS = 45000; // Longest wait for the result of a Wi-Fi connection
const CONNECT_CHECK_INTERVAL_MS = 1000; // Wait between two checks of the connection
const CONNECT_CHECK_TIMEOUT_MS = 5000; // Longest wait for one check (the phone can lose the device for a few seconds while it changes network)

// Wi-Fi connection status codes returned by the device
const connectionStatus = Object.freeze({
    WIFI_TRY: 2,
    WIFI_OK: 1,
    WIFI_KO: 0
});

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

// Read the result of the Wi-Fi connection from an answer of the device: the network once connected, or null while it's still trying
const readConnectionResult = ({ data, ssid }) => {
    switch (Number(data.connectionStatus)) {
        // Trying to connect
        case connectionStatus.WIFI_TRY:
            return null;

        // Connected
        case connectionStatus.WIFI_OK:
            // Connected to another network: the new one didn't work, and the device went back to the saved one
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
    const deadline = Date.now() + CONNECT_TIMEOUT_MS;
    let isAnswering = true;

    // Check the connection until there is a result, or the time is over
    while (Date.now() < deadline) {
        try {
            const response = await fetchEsp('/api/check-connection', { retry: 0, timeout: CONNECT_CHECK_TIMEOUT_MS });
            isAnswering = true;

            // Return the network once connected
            const result = readConnectionResult({ data: readData(response), ssid });
            if (result) return result;
        } catch (error) {
            // A check without an answer says nothing about the connection: the hotspot moves to the channel of the new network, so the phone can lose it for a moment
            if (!isNetworkError(error)) throw error;
            isAnswering = false;
        }

        // Wait before the next check
        await delay(CONNECT_CHECK_INTERVAL_MS);
    }

    // No result in time: say where to look for a device that stopped answering (it may well be on the new network)
    throw new Error(translate(isAnswering ? 'gizmo.api.wifiTimeout' : 'gizmo.api.wifiUnreachable', { ssid }));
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