import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { createFetch } from 'ofetch';
import { mockNuxtImport } from '@nuxt/test-utils/runtime';
import { connectToWiFi, getNetworks } from '~/composables/useGizmoApi.js';

// Send the requests of the app to the real request library on a fake network, which can lose them (registered endpoints always answer)
const network = vi.hoisted(() => ({ fetch: null }));
mockNuxtImport('$fetch', () => (request, options) => network.fetch(request, options));

// Answers of the device to its next requests, in order, then the last one again
let answers;
let requests;

// Answer a request like the device ({ errorId, errorMessage, data }), or fail like a browser that can't reach it
const answerRequest = async (request, options) => {
    requests.push({ path: String(request).replace(/^https?:\/\/[^/]+/, ''), method: options?.method ?? 'GET' });
    const answer = answers.length > 1 ? answers.shift() : answers[0];
    if (answer === 'unreachable') throw new TypeError('Failed to fetch');
    return new Response(typeof answer.body === 'string' ? answer.body : JSON.stringify(answer.body), {
        status: answer.status ?? 200,
        headers: { 'Content-Type': typeof answer.body === 'string' ? 'text/html' : 'application/json' }
    });
};

// Build a good answer, and an error of the device
const succeed = data => ({ body: { errorId: null, errorMessage: null, data } });
const fail = (status, errorId) => ({ status, body: { errorId, errorMessage: errorId, data: null } });

// Run an action to its end without waiting for the real time, and return its result or its error
const runAction = async action => {
    const outcome = action().then(value => ({ value }), error => ({ error }));
    await vi.advanceTimersByTimeAsync(90000);
    return await outcome;
};

// Start with a fake clock
beforeEach(() => {
    requests = [];
    vi.useFakeTimers();
    network.fetch = createFetch({ fetch: answerRequest });
});

// Put the real one back
afterEach(() => {
    vi.useRealTimers();
});

// The setup of the Wi-Fi from a phone on the hotspot, which it can lose for a moment
describe('connectToWiFi', () => {
    // Answers of a device that connects
    const connecting = succeed({ connectionStatus: 2 });
    const connected = succeed({ connectionStatus: 1, ssid: 'Home', ip: '192.168.1.42', hostname: 'gizmo.local' });

    // The usual way: the device tries for a moment, then it's connected
    it('returns where the device is once connected', async () => {
        answers = [connecting, connecting, connected];
        const { value } = await runAction(() => connectToWiFi('Home', 'secret'));
        expect(value).toEqual({ ssid: 'Home', ip: '192.168.1.42', hostname: 'gizmo.local' });
        expect(requests.map(({ method, path }) => `${method} ${path}`)).toEqual(['POST /api/connect', 'GET /api/check-connection', 'GET /api/check-connection']);
    });

    // The hotspot moves to the channel of the new network, so the phone loses it for a moment: the first lost request used to end the setup with an error while the device connected fine
    it('keeps asking while the phone finds the hotspot again', async () => {
        answers = [connecting, connecting, 'unreachable', 'unreachable', 'unreachable', connected];
        const { value } = await runAction(() => connectToWiFi('Home', 'secret'));
        expect(value?.ip).toBe('192.168.1.42');
    });

    // The phone can fall back to another network meanwhile, where a real website answers in the place of the device
    it('keeps asking while something else answers', async () => {
        answers = [connecting, { status: 404, body: '<html>Not found</html>' }, { body: '<html>Welcome</html>' }, connected];
        const { value } = await runAction(() => connectToWiFi('Home', 'secret'));
        expect(value?.ssid).toBe('Home');
    });

    // A device that never comes back is probably on the new network already: say so, instead of the technical error of the browser
    it('says where to look for a device that stopped answering', async () => {
        answers = [connecting, 'unreachable'];
        const { error } = await runAction(() => connectToWiFi('Home', 'secret'));
        expect(error.message).toContain('The app lost the device while it was connecting');
    });

    // A device that answers but never finishes is another problem
    it('gives up on an attempt that never ends', async () => {
        answers = [connecting];
        const { error } = await runAction(() => connectToWiFi('Home', 'secret'));
        expect(error.message).toBe('The device did not finish connecting to Wi-Fi in time.');
    });

    // Wrong credentials: the device says so
    it('reports wrong credentials', async () => {
        answers = [connecting, connecting, succeed({ connectionStatus: 0 })];
        const { error } = await runAction(() => connectToWiFi('Home', 'wrong'));
        expect(error.message).toBe('The Wi-Fi credentials are wrong or the network is unavailable.');
    });

    // From the local network, the device can't answer while it tries the new one: when the attempt fails it comes back on the old network, which is not a success
    it('reports wrong credentials when the device is back on its old network', async () => {
        answers = [connecting, 'unreachable', 'unreachable', succeed({ connectionStatus: 1, ssid: 'Old network', ip: '192.168.1.42', hostname: 'gizmo.local' })];
        const { error } = await runAction(() => connectToWiFi('Home', 'wrong'));
        expect(error.message).toBe('The Wi-Fi credentials are wrong or the network is unavailable.');
    });

    // An error the device sends itself ends the wait at once
    it('stops at an error of the device', async () => {
        answers = [connecting, fail(403, 'host_not_allowed')];
        const { error } = await runAction(() => connectToWiFi('Home', 'secret'));
        expect(error.data.errorId).toBe('host_not_allowed');
        expect(requests).toHaveLength(2);
    });
});

// The scan runs on the device after it answers, so the app waits for its results
describe('getNetworks', () => {
    // Networks of two scans
    const oldNetworks = [{ ssid: 'Old' }];
    const newNetworks = [{ ssid: 'New' }];

    // Start the scan once, then only wait for it
    it('waits for the results of the scan it starts', async () => {
        answers = [succeed({ isScanning: true, networks: oldNetworks }), succeed({ isScanning: true, networks: oldNetworks }), 'unreachable', succeed({ isScanning: false, networks: newNetworks })];
        const { value } = await runAction(getNetworks);
        expect(value.networks).toEqual(newNetworks);
        expect(requests.map(({ path }) => path)).toEqual(['/api/networks', '/api/networks?scan=0', '/api/networks?scan=0', '/api/networks?scan=0']);
    });

    // A firmware without isScanning answers with what it has
    it('returns the first answer of an older firmware', async () => {
        answers = [succeed({ networks: oldNetworks })];
        const { value } = await runAction(getNetworks);
        expect(value.networks).toEqual(oldNetworks);
        expect(requests).toHaveLength(1);
    });

    // The scan can fail after it started
    it('reports a scan that fails', async () => {
        answers = [succeed({ isScanning: true, networks: [] }), fail(500, 'wifi_scan_failed')];
        const { error } = await runAction(getNetworks);
        expect(error.data.errorId).toBe('wifi_scan_failed');
    });
});