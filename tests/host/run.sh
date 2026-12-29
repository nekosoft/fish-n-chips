#!/bin/sh
# Host-side tests (no ESP32 needed):
#   classifier  - every signature's expected classification
#   behaviour   - following / BLE spam / evil twin / deauth detectors, simulated time
#   remoteid    - drone Remote ID decoder
#   wifi frames - 802.11 management-frame parser (deauth, beacon)
#   list order  - ALERT / SNIFF row order and SNIFF's sort and filter modes
# Usage: tests/host/run.sh
set -eu
cd "$(dirname "$0")/../.."
python3 tools/sigs/compile.py >/dev/null
tmp="${TMPDIR:-/tmp}"
CFLAGS="-std=c11 -Wall -Wextra -Werror -Itests/host -Icomponents/classifier"

cc $CFLAGS tests/host/test_classifier.c components/classifier/classifier.c components/classifier/sigs.gen.c \
    -o "$tmp/fnc_test_classifier"
cc $CFLAGS -DBEHAVIOUR_HOST_TEST -Icomponents/behaviour tests/host/test_behaviour.c \
    components/behaviour/behaviour.c components/classifier/sigs.gen.c -o "$tmp/fnc_test_behaviour"

cc $CFLAGS -Icomponents/remoteid tests/host/test_remoteid.c components/remoteid/remoteid.c \
    -o "$tmp/fnc_test_remoteid"
cc $CFLAGS -Icomponents/wifi_frames tests/host/test_wifi_frames.c components/wifi_frames/wifi_frames.c \
    -o "$tmp/fnc_test_wifi_frames"
cc $CFLAGS -Icomponents/ui tests/host/test_list_order.c components/ui/list_order.c -o "$tmp/fnc_test_list_order"

echo "== classifier"; "$tmp/fnc_test_classifier" | tail -1
echo "== behaviour";  "$tmp/fnc_test_behaviour"
echo "== remoteid";   "$tmp/fnc_test_remoteid" | tail -3
echo "== wifi frames"; "$tmp/fnc_test_wifi_frames"
echo "== list order"; "$tmp/fnc_test_list_order"
