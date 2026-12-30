# SPDX-FileCopyrightText: Ingo Ruhnke <grumbel@gmail.com>
# SPDX-License-Identifier: GPL-3.0-or-later

if (( $# > 1 )) || [[ ${1:-} == --help || ${1:-} == -h ]]; then
    echo 'Usage: wrf-dosbox [GAME_DIRECTORY]'
    echo 'Run World Rally Fever in DOSBox-X. Defaults to local/World Rally Fever.'
    exit $(( $# > 1 ? 2 : 0 ))
fi
game=${1:-local/World Rally Fever}
if [[ ! -s "$game/RALLY.EXE" || ! -s "$game/WRF.DAT" ]]; then
    echo "Expected World Rally Fever from GOG in $game" >&2
    exit 1
fi
cd -- "$game"
mkdir -p cloud_saves
exec dosbox-x -defaultconf -fastlaunch -exit \
    -set 'render aspect=true' \
    -c 'mount c .' \
    -c 'mount c cloud_saves -t overlay' \
    -c 'imgmount d WRF.DAT -t iso' \
    -c 'c:' -c 'RALLY.EXE'
