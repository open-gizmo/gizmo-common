import Alert02Icon from '@hugeicons/core-free-icons/Alert02Icon';
import Cancel01Icon from '@hugeicons/core-free-icons/Cancel01Icon';
import { showMessageDialog } from '@brumaombra/ui-vintage/message-dialog';

// Translate a key through the active i18n instance when available
export const translate = (key, params = {}) => {
    const nuxtApp = useNuxtApp();

    // If the function is available, return the translated string
    if (typeof nuxtApp?.$i18n?.t === 'function') {
        return nuxtApp.$i18n.t(key, params);
    }

    // Otherwise, return the key as a fallback
    return key;
};

// Check if a translation exists in the active i18n instance
const hasTranslation = key => {
    const nuxtApp = useNuxtApp();
    return typeof nuxtApp?.$i18n?.te === 'function' && nuxtApp.$i18n.te(key);
};

// Pause execution for a short delay
export const delay = timeout => {
    return new Promise(resolve => setTimeout(resolve, timeout));
};

// Split a number of seconds in days, hours and minutes
export const splitUptime = seconds => {
    const totalMinutes = Math.floor(Math.max(0, Number(seconds) || 0) / 60);
    return {
        days: Math.floor(totalMinutes / 1440),
        hours: Math.floor((totalMinutes % 1440) / 60),
        minutes: totalMinutes % 60
    };
};

// Translate the errorId of a device response: the layer's errors first, then the ones of the app (api.backendErrors.<errorId>)
const translateErrorId = errorId => {
    if (!errorId) return '';

    // Look for the error in the layer, then in the app
    const translationKey = [`gizmo.api.backendErrors.${errorId}`, `api.backendErrors.${errorId}`].find(hasTranslation);
    return translationKey ? translate(translationKey) : '';
};

// Check if a request failed without any answer from the device (it's off, out of range, or changing network)
export const isNetworkError = error => {
    return error?.name === 'FetchError' && !error.response;
};

// Get the message of an error raised by the app itself (the message of a failed request is technical and in English, such as "[POST] "/api/settings": <no response> Failed to fetch", so it's only logged)
const getRuntimeErrorMessage = error => {
    if (isNetworkError(error)) return translate('gizmo.api.deviceUnreachable');
    return error instanceof Error && error.name !== 'FetchError' ? error.message : '';
};

// Handle backend errors with a shared message strategy
export const handleBackendErrors = ({ error, defaultMessage = '', showDialog = false }) => {
    const backendErrorPayload = error?.response?._data || error?.data || error?.response?.data || null;
    const backendErrorMessage = backendErrorPayload?.errorMessage || '';
    const backendErrorTranslated = translateErrorId(backendErrorPayload?.errorId);
    const resolvedMessage = backendErrorTranslated || backendErrorMessage || getRuntimeErrorMessage(error) || defaultMessage || translate('gizmo.common.genericError');
    const resolvedLogMessage = backendErrorMessage || error?.message || defaultMessage || translate('gizmo.common.genericError');

    // Show a user-friendly error dialog if requested
    if (showDialog) {
        showMessageDialog({
            type: 'error',
            icon: Alert02Icon,
            title: translate('gizmo.common.errorTitle'),
            message: resolvedMessage,
            closeText: translate('gizmo.common.close'),
            closeButtonIcon: Cancel01Icon
        });
    }

    // Log the error (this is the last stop: the callers only show it, so throwing it again left an unhandled error after the dialog)
    console.error(resolvedLogMessage, error);
};