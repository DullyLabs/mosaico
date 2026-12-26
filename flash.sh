#!/bin/bash
# Puts both built apps on an ESP-Mosaico plugged in by USB-C and started with BOOT held down. The home remote starts first.
#   ./flash.sh first   also writes $HOME_ASSISTANT_TOKEN, and forgets the Wi-Fi network
#   ./flash.sh         keeps what the apps remember
set -euo pipefail
cd "$(dirname "$0")"
home=home-assistant-remote/build
args=(0x2000 $home/bootloader/bootloader.bin 0x8000 $home/partition_table/partition-table.bin 0x10000 $home/home_rc.bin
      0x200000 dji-osmo-pocket-3-remote/build/pocket3_rc.bin 0x500000 $home/ota_data_initial.bin)
if [ "${1:-}" = first ]; then
    dir=$(mktemp -d); trap 'rm -r "$dir"' EXIT
    (umask 077; printf 'key,type,encoding,value\nha,namespace,,\ntoken,data,string,%s\n' "${HOME_ASSISTANT_TOKEN:?Set it to a long-lived access token}" > "$dir/nvs.csv")
    uv run -q --no-project --with esp-idf-nvs-partition-gen==0.4.0 python -m esp_idf_nvs_partition_gen generate "$dir/nvs.csv" "$dir/nvs.bin" 0x6000 > /dev/null
    args+=(0x9000 "$dir/nvs.bin")
fi
${DRY_RUN:+echo} uvx esptool@5.7.0 --chip esp32s31 write-flash "${args[@]}"
