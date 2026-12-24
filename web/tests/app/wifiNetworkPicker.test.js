import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { getQuery } from 'h3';
import { mountSuspended, registerEndpoint } from '@nuxt/test-utils/runtime';
import WifiNetworkPicker from '~/components/wifi/WifiNetworkPicker.vue';
import { useGizmoStore } from '~/composables/useGizmoStore.js';

// Record the confirmations instead of showing them
const confirmations = vi.hoisted(() => []);
vi.mock('@brumaombra/ui-vintage/confirm-dialog', () => ({
    showConfirmDialog: options => {
        confirmations.push(options);
    }
}));

// Record the dialogs of the result instead of showing them
const messages = vi.hoisted(() => []);
vi.mock('@brumaombra/ui-vintage/message-dialog', () => ({
    showMessageDialog: options => {
        messages.push(options);
    }
}));

// Networks found by the device scan
const scannedNetworks = [
    { ssid: 'Office Fiber', signal: -63, quality: 74, channel: 6, secured: true },
    { ssid: 'Warehouse Guest', signal: -71, quality: 58, channel: 1, secured: false }
];

// The requests the device answered (the scans it started, and the polls of a scan under way), and what the next ones return
let scanCount;
let pollCount;
let scanAnswers;

// Answer the requests in order, then with the last answer
const registerScanEndpoint = () => {
    registerEndpoint('/api/networks', event => {
        const answer = scanAnswers[Math.min(scanCount + pollCount, scanAnswers.length - 1)];
        if (getQuery(event).scan === '0') {
            pollCount += 1;
        } else {
            scanCount += 1;
        }
        return { errorId: null, errorMessage: null, data: answer };
    });
};

// Mount the picker like the Wi-Fi page does
const mountPicker = () => mountSuspended(WifiNetworkPicker, { props: { confirmTitle: 'Switch network', confirmMessageKey: 'gizmo.wifi.connectConfirmMessage' } });

// Find a network row by its name
const findNetworkRow = (wrapper, ssid) => wrapper.findAll('button').find(button => button.text().includes(ssid));

// Network list of the Wi-Fi pages: the page finds the networks by itself
describe('WifiNetworkPicker', () => {
    // Start with no known network, and the scans answering the networks
    beforeEach(() => {
        confirmations.length = 0;
        messages.length = 0;
        scanCount = 0;
        pollCount = 0;
        scanAnswers = [{ isScanning: false, networks: scannedNetworks }];
        useGizmoStore().value.networksList = [];
        registerScanEndpoint();
    });

    // Close the dialogs between tests
    afterEach(() => {
        document.body.innerHTML = '';
    });

    // The page scans as soon as it opens (the app used to scan once at startup, and a failed scan blocked the config)
    it('scans when it opens', async () => {
        const wrapper = await mountPicker();
        await vi.waitFor(() => expect(wrapper.text()).toContain('Office Fiber'));
        expect(scanCount).toBe(1);
    });

    // The first scan after boot is still on when the device answers, so the page waits for its networks
    it('waits for the first scan of the device', async () => {
        // Answer the scan with no networks yet, like gizmo-common right after boot
        scanAnswers = [{ isScanning: true, networks: [] }, { isScanning: true, networks: [] }, { isScanning: false, networks: scannedNetworks }];
        const wrapper = await mountPicker();
        await vi.waitFor(() => expect(scanCount).toBe(1));
        expect(wrapper.text()).toContain('No networks found yet');

        // Expect the empty state as a row of the group, with its explanation under the group
        expect(wrapper.find('section h2').text()).toBe('Available networks');
        expect(wrapper.text()).toContain('The device is still scanning');

        // Expect the networks once the scan is done, without starting another one
        await vi.waitFor(() => expect(wrapper.text()).toContain('Office Fiber'), { timeout: 5000 });
        expect([scanCount, pollCount]).toEqual([1, 2]);
    });

    // "Scan again" used to show the networks of the scan before it, since the device answers before its new scan is done
    it('shows the networks of the new scan when the user scans again', async () => {
        // Start from the networks of an earlier scan
        useGizmoStore().value.networksList = scannedNetworks;
        const newNetwork = { ssid: 'New Router', signal: -40, quality: 100, channel: 1, secured: true };
        scanAnswers = [{ isScanning: true, networks: scannedNetworks }, { isScanning: false, networks: [newNetwork] }];
        const wrapper = await mountPicker();

        // Scan again
        await wrapper.findAll('button').find(button => button.text().includes('Scan again')).trigger('click');
        await vi.waitFor(() => expect(wrapper.text()).toContain('New Router'), { timeout: 5000 });
        expect(wrapper.text()).not.toContain('Office Fiber');
        expect([scanCount, pollCount]).toEqual([1, 1]);
    });

    // Known networks need no scan when the page opens
    it('does not scan again when the networks are known', async () => {
        useGizmoStore().value.networksList = scannedNetworks;
        const wrapper = await mountPicker();
        expect(wrapper.text()).toContain('Warehouse Guest');
        expect(scanCount).toBe(0);
    });

    // Open networks used to need a password before the Connect button worked, so they could never be joined
    it('connects to an open network without asking for a password', async () => {
        const wrapper = await mountPicker();
        await vi.waitFor(() => expect(wrapper.text()).toContain('Warehouse Guest'));
        await findNetworkRow(wrapper, 'Warehouse Guest').trigger('click');
        expect(confirmations).toHaveLength(1);
        expect(confirmations[0].message).toContain('Warehouse Guest');
    });

    // Secured networks ask for the password first
    it('asks for the password of a secured network', async () => {
        const wrapper = await mountPicker();
        await vi.waitFor(() => expect(wrapper.text()).toContain('Office Fiber'));
        await findNetworkRow(wrapper, 'Office Fiber').trigger('click');
        await vi.waitFor(() => expect(document.body.textContent).toContain('Join Office Fiber'));
        expect(confirmations).toHaveLength(0);
    });

    // The Wi-Fi state lives in the layer's store, not in the app's: a connection updates the saved network there
    it('keeps the new saved network in the store of the layer', async () => {
        // Answer the connection: the device is trying, then it is connected
        registerEndpoint('/api/connect', {
            method: 'POST',
            handler: () => ({ errorId: null, errorMessage: null, data: { connectionStatus: 2 } })
        });
        registerEndpoint('/api/check-connection', () => ({ errorId: null, errorMessage: null, data: { connectionStatus: 1, ssid: 'Warehouse Guest', ip: '192.168.1.42', hostname: 'gizmo.local' } }));
        useGizmoStore().value.device = { name: 'Gizmo', ssid: 'Home' };

        // Pick the open network and confirm
        const wrapper = await mountPicker();
        await vi.waitFor(() => expect(wrapper.text()).toContain('Warehouse Guest'));
        await findNetworkRow(wrapper, 'Warehouse Guest').trigger('click');
        await confirmations[0].onConfirm();

        // Expect the store and the result dialog to know the network
        expect(useGizmoStore().value.device).toEqual({ name: 'Gizmo', ssid: 'Warehouse Guest' });
        expect(messages).toHaveLength(1);
        expect(messages[0].message).toContain('gizmo.local');
    });

    // Connecting before the device was read used to leave a device with only a network, without its name and version
    it('reads the device after the connection when its details are missing', async () => {
        // Answer the connection and the details of the device
        registerEndpoint('/api/connect', {
            method: 'POST',
            handler: () => ({ errorId: null, errorMessage: null, data: { connectionStatus: 2 } })
        });
        registerEndpoint('/api/check-connection', () => ({ errorId: null, errorMessage: null, data: { connectionStatus: 1, ssid: 'Warehouse Guest', ip: '192.168.1.42', hostname: 'gizmo.local' } }));
        registerEndpoint('/api/device', () => ({ errorId: null, errorMessage: null, data: { name: 'Gizmo', ssid: 'Warehouse Guest' } }));
        useGizmoStore().value.device = null;

        // Pick the open network and confirm
        const wrapper = await mountPicker();
        await vi.waitFor(() => expect(wrapper.text()).toContain('Warehouse Guest'));
        await findNetworkRow(wrapper, 'Warehouse Guest').trigger('click');
        await confirmations[0].onConfirm();

        // Expect the whole device in the store
        await vi.waitFor(() => expect(useGizmoStore().value.device).toEqual({ name: 'Gizmo', ssid: 'Warehouse Guest' }));
    });
});