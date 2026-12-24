import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { mockNuxtImport } from '@nuxt/test-utils/runtime';
import { FetchError } from 'ofetch';
import { connectToWiFi } from '~/composables/useGizmoApi.js';

// Answers of the check, in order: a data object, or an error to throw (the last one repeats)
const device = vi.hoisted(() => ({ checkAnswers: [], checkCount: 0 }));

// Answer the requests without a server, so a request can also get no answer at all
mockNuxtImport('$fetch', () => async url => {
    // The device starts trying the credentials
    if (url === '/api/connect') {
        return { errorId: null, errorMessage: null, data: { connectionStatus: 2 } };
    }

    // Give the next answer of the check
    const answer = device.checkAnswers[Math.min(device.checkCount, device.checkAnswers.length - 1)];
    device.checkCount += 1;
    if (answer instanceof Error) throw answer;
    return { errorId: null, errorMessage: null, data: answer };
});

// Connecting the device to a network: the phone is on the hotspot of the device, which hops to the channel of the router meanwhile
describe('connectToWiFi', () => {
    // Start from the first answer, with timers the tests move on
    beforeEach(() => {
        device.checkCount = 0;
        vi.useFakeTimers();
    });

    // Put the real timers back
    afterEach(() => {
        vi.useRealTimers();
    });

    // Connect, and let the polling run to its end
    const connectAndWait = async () => {
        const result = connectToWiFi('Office Fiber', 'secret').catch(error => error);
        await vi.runAllTimersAsync();
        return result;
    };

    // Connected data of the device
    const connectedData = { connectionStatus: 1, ssid: 'Office Fiber', ip: '192.168.1.42', hostname: 'gizmo.local' };

    // The first request lost while the hotspot hopped used to end the setup with an error, although the device connected
    it('keeps asking when the device does not answer for a while', async () => {
        device.checkAnswers = [{ connectionStatus: 2 }, new FetchError('<no response> Failed to fetch'), new FetchError('<no response> Load failed'), connectedData];
        const result = await connectAndWait();
        expect(result).toEqual({ ssid: 'Office Fiber', ip: '192.168.1.42', hostname: 'gizmo.local' });
        expect(device.checkCount).toBe(4);
    });

    // A phone that never finds the device again is told what to look for, instead of an endless wait or a wrong failure
    it('explains what to do when the device is gone for good', async () => {
        device.checkAnswers = [new FetchError('<no response> Failed to fetch')];
        const result = await connectAndWait();
        expect(result.message).toContain('The app lost the device while it was connecting');
    });

    // A device that keeps trying isn't waited for forever
    it('gives up on a device that never finishes', async () => {
        device.checkAnswers = [{ connectionStatus: 2 }];
        const result = await connectAndWait();
        expect(result.message).toBe('The device did not finish connecting to Wi-Fi in time.');
    });

    // The device goes back to its saved network after a failed attempt: that used to read as a success with the new network
    it('reports a failure when the device is back on its old network', async () => {
        device.checkAnswers = [{ connectionStatus: 2 }, { ...connectedData, ssid: 'BrumaLab WiFi' }];
        const result = await connectAndWait();
        expect(result.message).toBe('The Wi-Fi credentials are wrong or the network is unavailable.');
    });

    // An error the device answers with is the result, not a lost request
    it('stops at an error answer of the device', async () => {
        device.checkAnswers = [Object.assign(new FetchError('403 Forbidden'), { response: { status: 403, _data: { errorId: 'host_not_allowed' } } })];
        const result = await connectAndWait();
        expect(result.response.status).toBe(403);
        expect(device.checkCount).toBe(1);
    });
});