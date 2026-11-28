#!/bin/sh
# Run after pio run installs the pinned ArduinoJson and HUB75 dependencies.
set -eu
cd "$(dirname "$0")/.."
workdir=$(mktemp -d /tmp/matrix-tests.XXXXXX)
trap 'rm -rf "$workdir"' EXIT
c++ -std=c++11 -Wall -Wextra -Werror -Iinclude -I.pio/libdeps/esp32dev/ArduinoJson/src tests/live_data_test.cpp -o "$workdir/live-data"
"$workdir/live-data"
c++ -std=c++11 -Wall -Wextra -Werror -Iinclude -I.pio/libdeps/esp32dev/ArduinoJson/src tests/stop_data_test.cpp -o "$workdir/stop-data"
"$workdir/stop-data"
c++ -std=c++11 -Wall -Wextra -Werror -DPIXEL_COLOR_DEPTH_BITS=6 -I '.pio/libdeps/esp32dev/ESP32 HUB75 LED MATRIX PANEL DMA Display/src' tests/panel_colour_test.cpp -o "$workdir/colour"
"$workdir/colour"
c++ -std=c++11 -Wall -Wextra -Werror -Iinclude -I.pio/libdeps/esp32dev/ArduinoJson/src tests/standby_test.cpp -o "$workdir/standby"
"$workdir/standby" "$@"
c++ -std=c++11 -Wall -Wextra -Werror -Iinclude tests/night_bus_dump.cpp -o "$workdir/night-bus"
node tests/night_bus_test.mjs "$workdir/night-bus"
c++ -std=c++11 -Wall -Wextra -Werror -Iinclude -I.pio/libdeps/esp32dev/ArduinoJson/src tests/retro_radio_test.cpp -o "$workdir/retro-radio"
node tests/retro_preview_test.mjs "$workdir/retro-radio"

node tests/firmware_page_test.cjs
node tests/box_remote_test.cjs

# The native peer uses the same packet formats as the ESP32. Node runs both senders.
set --
if [ -n "${MBEDTLS_PREFIX:-}" ]; then
    set -- "-I$MBEDTLS_PREFIX/include" "-L$MBEDTLS_PREFIX/lib"
fi
c++ -std=c++11 -Iinclude -I.pio/libdeps/esp32dev/ArduinoJson/src "$@" tests/remote_peer.cpp -lmbedcrypto -o "$workdir/matrix-peer"
node tests/remote_message_test.mjs "$workdir/matrix-peer"
node tests/message_pairing_browser.mjs "$workdir/matrix-peer"
node tests/courrier_test.mjs "$workdir/matrix-peer"
