# Changelog

What changed in each release. New notes go under **Unreleased** while the work is done; a release moves them under its version, and the release workflow publishes that section as the GitHub release notes (it refuses to release a version without them).

## Unreleased

- **Security fix, update every gadget:** a request body sent with chunked encoding was written past the end of its buffer. Anyone on the same network, or on the open setup hotspot, could crash the device that way, or worse. Bodies are now kept within their buffer and the 2 KB limit, whatever length the request announces. Gadgets have nothing to change besides the version.
- The setup page sees that the connection worked: the hotspot now closes 5 seconds after telling it, instead of right away, when the answer often got lost. Changing network from the local network waits half a second for the same reason.
- Setting up a device whose saved network is gone (a new house, a new router) works at the first try: the constant retries of the saved network kept the scan from working, exactly when it was needed. They now pause for a minute while someone looks for a network on the hotspot.
- Wi-Fi credentials sent while another attempt was ending could be lost, or saved without being tried.
- Opening the Wi-Fi page of a connected device no longer makes its next setup hotspot close as soon as it opens.
- Through the setup hotspot, only the Wi-Fi setup answers, also when the request is sent to the address the device has on the local network.
- Network scan: a mesh or a repeater shows as one network, not one per access point; "Scan again" shows the networks of the new scan, not of the one before; a scan that fails keeps the networks already found; and a scan that never ends no longer blocks the next ones.
- `GET /api/networks` also answers `isScanning`, and `GET /api/networks?scan=0` reads the networks without starting a scan. The web layer's `getNetworks()` waits for the results by itself. A gadget with its own setup page has nothing to change, but can poll the same way.
- Web layer: the setup no longer stops with an error when the phone loses the hotspot for a moment (it changes channel to follow the new network): it keeps asking for a minute, then explains how to tell if it worked. A failed switch to another network is reported as failed, also when the device could not answer meanwhile.
- Web layer: a device that doesn't answer gets a readable message ("The device isn't answering...") instead of the browser's technical one, and requests give up after 10 seconds. A gadget with a slower route passes its own `timeout` to `fetchEsp()` (calls with a `responseType` have no limit, as before).
- Web layer: a device that doesn't come back after a restart shows "Couldn't read the device" with a button to try again, not its old details.
- Web layer: the Italian pages are part of the firmware, so reloading or bookmarking one no longer gets a "not found" answer from the device, and the setup page stays in Italian when it is reloaded. An app has nothing to add: the layer puts every page of `nitro.prerender.routes` in the build in both languages (about 1 KB each).
- Web layer: the Wi-Fi page says "Not connected" only when the device says so, not while it is still reading the device or can't read it, and the pages tell screen readers their language.
- Two devices with the same name on one network both work: the second one answers on `<hostname>-2.local`, and its page shows that name (it refused every request under it). `gizmo::getActiveHostname()` returns the name in use.
- The uptime on the device page no longer starts again from zero after 49 days.
- Forgetting the network also erases the copy of the password that the Wi-Fi driver keeps in flash.
- `formatNumber()` no longer shows a wrong number for very large values with many decimals.
- New `gizmo::handleMissingBody`: pass it as the request handler of a route that reads a JSON body, in place of an empty function, and a request without a body gets a 400 `invalid_json` instead of a plain text 501. The Wi-Fi setup already uses it.
- Mock device: `scanNetworks()` now takes `{ state, isWaiting }` and returns `{ isScanning, networks }`, like the firmware. Only a gadget whose tests call it has something to change.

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
