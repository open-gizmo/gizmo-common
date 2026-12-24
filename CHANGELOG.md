# Changelog

What changed in each release. New notes go under **Unreleased** while the work is done; a release moves them under its version, and the release workflow publishes that section as the GitHub release notes (it refuses to release a version without them).

## Unreleased

- **Security fix, update every gadget:** the size of a request body is now checked at every step, not only against the length the request announces. A malformed request could corrupt the memory of the device and crash it. A body sent without its length (`Transfer-Encoding: chunked`) now gets `request_body_too_large`. Gadgets have nothing to change besides the version.
- Wi-Fi setup: the page keeps asking for the result when the device doesn't answer for a while (its hotspot changes channel while it connects, so the phone can drop off). The first lost request used to end the setup with an error, even when the device had connected. After a minute without the device, it explains how to tell if it worked.
- Wi-Fi setup: a wrong password for a new network doesn't read as a success anymore when the device has already gone back to its saved one.
- Wi-Fi setup: the hotspot stays on for 3 seconds after the result, so the phone gets the answer before it closes. Changing network from the local network waits half a second for the same reason.
- Wi-Fi setup: the scan works while the device is looking for a saved network that is gone, for example after moving house. The retries of the saved network pause for a minute while someone looks for a network on the hotspot, and the page scans up to three more times by itself while the list is empty.
- Wi-Fi setup: credentials sent while another attempt was ending could be lost, or saved without being tried.
- Wi-Fi list: a network with several access points (a mesh, a repeater) is listed once, with its strongest signal. A scan that fails, or can't start while the device connects, keeps the networks already found.
- Web layer: a request that gets no answer shows the message of the action that failed (or the generic one), not the technical one of the browser ("[POST] ... <no response> Failed to fetch").
- Web layer: requests give up after 10 seconds. A gadget with a slower route passes its own `timeout` to `fetchEsp()` (calls with a `responseType` have no limit, as before).
- Web layer: a device that doesn't come back after a restart shows "Couldn't read the device" with a button to try again, not its old details.
- New `gizmo::handleMissingBody`: pass it as the request handler of a route that reads a JSON body, in place of an empty function, and a request without a body gets a 400 `invalid_json` instead of a plain text 501. The Wi-Fi setup already uses it.

## v2.7.1 - 2026-11-25

- Web layer: "WiFi" is now spelled "Wi-Fi" in English and Italian: the tab, the page title, the password field, the connect dialog and the error. A gadget that checks the tab's label in its tests (`layerPages.test.js`) expects `Wi-Fi` after the update. The serial log says Wi-Fi too.

## v2.7.0 - 2026-11-20

- Web layer: an answer of the device that isn't JSON (an HTML page of the setup hotspot, a proxy, a cut-off body) fails with "The device sent an answer the app could not read." It used to read as an empty answer, so the app carried on as if the request had worked. Error answers keep their HTTP status, and calls with a `responseType` (the camera's snapshot) are unchanged.
- Web layer: new `readData(response)`, which returns the `data` of an answer and fails with the same message when it isn't an object. The networks, device and Wi-Fi check calls use it; gadgets can use it instead of `response.data || {}`.

## v2.6.0 - 2026-11-17

- The Wi-Fi connection and the factory reset hold are now explicit state machines (`wifi_connection.h`, `factory_reset_hold.h`), built natively and covered by tests: boot, retries, wrong credentials, changing network while connected, router reboots, the hotspot shutdown and `millis()` rollover. The device behaves as before, apart from the two fixes below.
- `getWifiStatus()` and `/api/check-connection` say `Disconnected` once the Wi-Fi drops. They kept saying `Connected` until a retry failed.
- A setup page that polls `/api/check-connection` right after `/api/connect` can't read the previous status anymore: the request now counts as `Connecting` from the moment it arrives.
- `WifiStatus` moved to `gizmo/wifi_connection.h`, and `FACTORY_RESET_HOLD_MS` to `gizmo/factory_reset_hold.h` (now a `uint32_t`). `wifi_setup.h` and `device.h` include them, so gadgets have nothing to change.

## v2.5.2 - 2026-11-14

- Device page: the hostname is the mDNS name the device answers on (for example `gizmo-ticker.local`), like the setup page shows. It was the Wi-Fi's default name (`esp32s3-XXXXXX.local`), which doesn't open the device.
- The Wi-Fi also takes the mDNS name, so the router lists the device by it instead of `esp32s3-XXXXXX`.
- New `gizmo::getHostname()`, the configured mDNS name without `.local`.

## v2.5.1 - 2026-11-13

- Device card: the first group is now **Info**, so it doesn't repeat the title of the Device page that holds the card.

## v2.5.0 - 2026-11-13

- Web layer: an optional dark theme logo, `logoDark` in the app config, shown in the sidebar, the setup page and the error page. Without it, the same logo shows in both themes.
- README: the device page and the order of the pages of every OpenGizmo app (the gadget's pages, then Device, then WiFi).

## Earlier versions

See the [GitHub releases](https://github.com/open-gizmo/gizmo-common/releases) up to v2.4.1.
