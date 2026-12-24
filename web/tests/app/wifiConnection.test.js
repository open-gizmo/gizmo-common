import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from 'vitest';
import { mockNuxtImport } from '@nuxt/test-utils/runtime';
import { connectToWiFi } from '~/composables/useGizmoApi.js';

// Requests go to this function when a test sets it, and to the real one otherwise
const requests = vi.hoisted(() => ({ handler: null }));
mockNuxtImport('$fetch', original => (...parameters) => (requests.handler || original)(...parameters));

// Answers of the device to GET /api/check-connection
const CONNECTING = { connectionStatus: 2 };
const DISCONNECTED = { connectionStatus: 0 };
const buildConnected = ssid => ({ connectionStatus: 1, ssid, ip: '192.168.1.42', hostname: 'gizmo.local' });

// The error of a request nobody answers, as ofetch really builds it
let networkError;

// What the device answers to the checks, in order (the last one repeats): an answer, or an error to throw
let checks;
let checkCount;

// Answer like the device: it accepts the credentials, then says how the connection goes
const answerRequest = async path => {
    if (path === '/api/connect') return { errorId: null, errorMessage: null, data: CONNECTING };

    // Take the next check
    const check = checks[Math.min(checkCount, checks.length - 1)];
    checkCount += 1;
    if (check instanceof Error) throw check;
    return { errorId: null, errorMessage: null, data: check };
};

// Send the credentials and let the time run until there is a result (or an error, returned to check its message)
const connect = async ssid => {
    const result = connectToWiFi(ssid, 'password').catch(error => error);
    await vi.advanceTimersByTimeAsync(60000);
    return result;
};

// Wi-Fi setup: the page asks the device how the connection goes until there is a result
describe('connectToWiFi', () => {
    // Get a real network error (nothing listens on this port)
    beforeAll(async () => {
        networkError = await $fetch('http://127.0.0.1:1/api/check-connection', { retry: 0 }).catch(error => error);
    });

    // Run on a fake clock, with a device that answers what the test says
    beforeEach(() => {
        checkCount = 0;
        vi.useFakeTimers();
        requests.handler = answerRequest;
    });

    // Put the clock and the requests back
    afterEach(() => {
        vi.useRealTimers();
        requests.handler = null;
    });

    // The normal case: a few checks while the device connects, then the network
    it('returns the network once the device is connected', async () => {
        checks = [CONNECTING, CONNECTING, buildConnected('Home')];
        expect(await connect('Home')).toEqual({ ssid: 'Home', ip: '192.168.1.42', hostname: 'gizmo.local' });
        expect(checkCount).toBe(3);
    });

    // The hotspot moves to the channel of the new network, so the phone loses it for a moment: one check without an answer used to end the setup with "<no response> Failed to fetch", although the device connected
    it('keeps checking while the phone has lost the device', async () => {
        checks = [CONNECTING, networkError, networkError, networkError, buildConnected('Home')];
        expect(await connect('Home')).toMatchObject({ ssid: 'Home' });
    });

    // From the local network, a wrong password brings the device back on the old network: that must not read as a success
    it('fails when the device went back to its old network', async () => {
        checks = [networkError, networkError, buildConnected('Old network')];
        const result = await connect('Home');
        expect(result).toBeInstanceOf(Error);
        expect(result.message).toContain('credentials are wrong');
    });

    // The device says the connection failed
    it('fails when the device could not connect', async () => {
        checks = [CONNECTING, DISCONNECTED];
        expect((await connect('Home')).message).toContain('credentials are wrong');
        expect(checkCount).toBe(2);
    });

    // The device moved to a network the phone isn't on: say where to look for it, instead of a technical message
    it('says where to look for a device that stopped answering', async () => {
        checks = [CONNECTING, networkError];
        const { message } = await connect('Home');
        expect(message).toContain('stopped answering');
        expect(message).toContain('Connect to Home');
    });

    // A device that keeps trying is given up on in the end
    it('gives up on a device that never finishes', async () => {
        checks = [CONNECTING];
        expect((await connect('Home')).message).toBe('The device did not finish connecting to Wi-Fi in time.');
    });

    // An error the device answers is not a lost connection, so it ends the checks at once
    it('stops at an error of the device', async () => {
        checks = [Object.assign(new Error('Forbidden'), { name: 'FetchError', response: { status: 403 } })];
        expect((await connect('Home')).message).toBe('Forbidden');
        expect(checkCount).toBe(1);
    });
});