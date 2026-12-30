# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

if [[ ${1:-} == --help || ${1:-} == -h ]]; then
    echo 'Usage: wrf-extract [OFFLINE_INSTALLER [DESTINATION]]'
    echo 'Extract GOG World Rally Fever 1.01 (84271) to local/World Rally Fever.'
    exit 0
fi
if (( $# > 2 )); then
    echo 'Usage: wrf-extract [OFFLINE_INSTALLER [DESTINATION]]' >&2
    exit 2
fi
installer=${1:-../setup_world_rally_fever_1.01_gog_v2_(84271).exe}
dest=${2:-local/World Rally Fever}
if [[ ! -f "$installer" ]]; then
    echo "Missing GOG offline installer: $installer" >&2
    exit 1
fi
if [[ -e "$dest" || -L "$dest" ]]; then
    echo "Refusing to overwrite $dest. Specify a new destination." >&2
    exit 1
fi
parent=$(dirname -- "$dest")
mkdir -p -- "$parent"
tmp=$(mktemp -d -- "$parent/wrf-extract-XXXXXX")
# Only the game itself, without the installer and the bundled DOSBox
parts=()
for name in RALLY.EXE ROAD.EXE ROLLING.EXE ROOTS.DIR WRF.DAT WRF.GOG \
    BIGI CREDITS GO HISCORE LOGO SETUP START; do
    parts+=(--include "$name")
done
if ! innoextract --gog --silent "${parts[@]}" --output-dir "$tmp" -- "$installer" ||
    ! (cd -- "$tmp" && sha256sum --check "$reference"); then
    echo "Extraction failed. The incomplete files are in $tmp" >&2
    exit 1
fi
mv -T -- "$tmp" "$dest"
