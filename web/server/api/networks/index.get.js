import { defineEventHandler, getQuery } from 'h3';
import { createSuccessResponse, getGizmoMockState, handleEspMockError, scanNetworks } from '../../utils/gizmo-mock.js';

export default defineEventHandler(async event => {
    try {
        // Start a scan, or with ?scan=0 only wait for the one under way, and return the networks found so far
        const isWaiting = getQuery(event).scan === '0';
        return createSuccessResponse(scanNetworks({ state: getGizmoMockState(), isWaiting }));
    } catch (error) {
        return handleEspMockError({ event, error, errorId: 'wifi_scan_failed', errorMessage: 'Unable to scan Wi-Fi networks.' });
    }
});