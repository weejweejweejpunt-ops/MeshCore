# SenseCAP Solar P1: Bluetooth CoC observer on the DMC packet-log firmware

Experimental port of the Bluetooth LE CoC observer firmware by throny
([throny/MeshCore, branch observer-coc](https://github.com/throny/MeshCore/tree/observer-coc),
tag `v1.19.0-coc.2`, MIT; it started as
[throny/meshcore-ble-observer](https://github.com/throny/meshcore-ble-observer),
now archived) onto `dmc-dev-packetlog` at DMC v1.19.0.1-dev (`ceb778c`; MeshCore 1.19.0
plus the DMC packet filter, `dc.gate` and region rules). The repeater sends its packet log over
Bluetooth to a nearby Linux host, which forwards it to MQTT with
[meshcoretomqtt](https://github.com/throny/meshcoretomqtt) (`coc` transport, see its
`docs/coc.md`). The DMC filter keeps working because it only decides what the
repeater forwards; the observer log is written before that decision.

**Status:** it builds, the native tests pass (555 in `native`) and
`tools/observer/run_coc_tests.sh` passes. This 1.19.0.1 port has **not** been tested
on hardware. The previous 1.18.0.1 port of this branch runs on a SenseCAP Solar P1.

## Environment

`SenseCap_Solar_repeater_observer` in `variants/sensecap_solar/platformio.ini`.
It sets `SENSECAP_OBSERVER_TRANSPORT`, `SENSECAP_OBSERVER_COC_CHANNELS=2` and, like
DMC's `SenseCap_Solar_repeater`, `SENSECAP_SOLAR_WHITE_LED=1`. The observer needs
`SENSECAP_OBSERVER_COC_CHANNELS`; the older GATT transport no longer exists.

The migration from the long `observer_peer_*` preference names was dropped, as in
throny's `v1.19.0-coc.2`. A device enrolled with firmware that still used those names
must have booted the 1.18.0.1 port once, or be enrolled again.

## Filter statistics (second environment)

`SenseCap_Solar_repeater_observer_stats` is the same firmware plus
`OBSERVER_FILTER_STATS`. It lets the Bluetooth host read the message that DMC's ESP32
MQTT observer publishes on `meshcore/<IATA>/<pubkey>/filter`:

- command `get filter.stats <offset>`; offset 0 takes a new snapshot;
- reply `FS1 <snapshot> <offset> <total> <piece>`, pieces of at most 512 bytes that
  never end inside a UTF-8 character; the whole message is at most 8192 bytes;
- the message is DMC's (`MQTTFilterStatsJson.h`, copied unchanged) without
  `timestamp`, `origin` and `origin_id`, which the host adds;
- like DMC's observer it contains the filter settings: channel names, sender and text
  rules, blocked path prefixes and watched channel names (never channel keys).

Build it with `DMC_CHANNEL=coc-stats-cfg-nb`. The host must check that `ver` contains
`-stats-` before it sends the command: any other firmware closes the CoC link on a
command it does not know. It also needs a meshcoretomqtt change (`bridge/filter_stats.py`);
stock meshcoretomqtt simply does not ask.

## Node settings and free heap (same environment)

`OBSERVER_NODE_CONFIG` adds what the `config` topic and the status message need:

- command `get config.stats <offset>`, in the same `FS1` pieces; at most 4096 bytes.
  The keys follow DMC's `buildConfigMessage` (`MQTTNodeConfigJson.h`), without the
  mqtt, alert, snmp, timezone and bridge sections and without `owner_key`. No
  passwords or keys. The location is included only when the node shares it in adverts;
- `stats-core` gains `"internal_heap"` (free heap in bytes, `dbgHeapFree()`), also on
  the USB console;
- the host must check that `ver` contains `-cfg-` before it sends `get config.stats`.

## Neighbour list (same environment)

`OBSERVER_NEIGHBOR_SCAN` adds what the `neighbors` topic needs, collected the way
`dmc-observer-dev` does it:

- command `get neighbors.stats <offset>`, in the same `FS1` pieces; at most 8192 bytes,
  newest neighbours first, `truncated` when they do not all fit. The keys follow DMC's
  `buildNeighborsMessage` (`MQTTNeighborsJson.h`);
- once a day the repeater sends a zero-hop `discover.neighbors`, waits 60 s and then
  asks each neighbour for its region names, one at a time (20 s per neighbour at most);
- `scan.neighbors`, typed on the USB console or sent over the LoRa CLI like
  `discover.neighbors`, starts a round by hand: every neighbour in the table is asked for
  its regions, without a discover first. It is refused while a round runs or when the
  table is empty, and the next daily round then comes a day after this one;
- it only does this while a host keeps asking for the list (last request within two
  hours). The first request after a reboot starts the first scan and gets
  `ERR: no neighbor report yet` until that scan is done;
- the list is built from the live neighbour table, so a neighbour heard between two
  scans appears at once, with status `not_queried` until the next scan;
- a neighbour that has answered once stays `responded` with its last regions when a later
  round gets no answer, because Cornmeister shows no regions for a neighbour whose status
  is not `responded`. `timeout` and `send_failed` therefore only appear for a neighbour
  that has not answered since the node started (with empty `scopes`). The answers are kept
  in RAM only, so a reboot forgets them, and a neighbour that is replaced in the table
  loses them. How old an answer is cannot be told from the report;
- the host must check that `ver` contains `-nb-` before it sends the command.

## Build

1. Install the PlatformIO packages: `pio pkg install -e SenseCap_Solar_repeater_observer`.
2. Patch the pinned Adafruit framework once. **Do not skip this:** without it the
   firmware compiles, but the Bluetooth channels are never configured.

   ```sh
   patch -p1 -d ~/.platformio/packages/framework-arduinoadafruitnrf52 \
     < variants/sensecap_solar/observer-bluefruit-pre-enable.patch
   ```

   The framework file `libraries/Bluefruit52Lib/src/bluefruit.cpp` should have
   SHA-256 `e0948ab89ce44748e26d5fd950caa9bafb00da78e16fcc6e77f84a38cfd798f6`
   before patching.
3. Build through DMC's `build.sh`, so the version carries the DMC tag
   (`<version>-<channel>-dutchmeshcore.nl-<hash>`):

   ```sh
   FIRMWARE_VERSION=v1.19.0.1 DMC_CHANNEL=coc bash build.sh build-firmware SenseCap_Solar_repeater_observer
   ```

   The UF2 lands in `out/`. A plain `pio run -e SenseCap_Solar_repeater_observer`
   also works, but reports `v1.19.0.1-coc-dev` (no DMC tag).
4. A good build reports `v1.19.0.1-coc-dutchmeshcore.nl-<hash>` on `ver` and defines
   `bluefruit_configure_peripheral`.

Tests: `pio test -e native` and
`tools/observer/run_coc_tests.sh` (the standalone CoC tests, a Cortex-M4 compile check
and a check of the framework patch; needs the packages from step 1).

## What differs from throny's observer-coc

The observer sources (`src/observer/`, the tests) are throny's `v1.19.0-coc.2`
unchanged. The integration into the repeater (`examples/simple_repeater/main.cpp`,
`MyMesh.h`, `MyMesh.cpp`, `src/Dispatcher.cpp`, `SerialBLEInterface.cpp`) is rebased
onto the DMC repeater.
Other differences: the repeater version string follows DMC's format (see Build); the
shared `File`/`FsMock` test stubs are skipped when the observer test brings its own
(`OBSERVER_TEST_OWN_FILESYSTEM`); throny's release scripts are not included; and his
`NRF52_POWER_MANAGEMENT` flag for this board is not set (DMC does not set it).

## Things to know

- The observer replaces the repeater's host for Bluetooth. Never run
  `observer enroll` just to troubleshoot: it replaces the enrolled host and needs
  the USB console.
- `filter ...` and `dc.gate` commands are admin or USB only. The host may only
  send the time sync and the fixed read-only commands in throny's allowlist (plus
  `get filter.stats`, `get config.stats` and `get neighbors.stats` in the statistics
  environment).
- Rolling back: flash the previous UF2 (the 1.18.0.1 port uses the same preference
  names, so the enrollment should be kept; untested). Firmware older than that port
  reads the old names and will most likely show `enrolled=0`.
- DMC syncs with upstream often; expect to redo the `MyMesh` and `main.cpp` hunks on a
  new DMC release.
