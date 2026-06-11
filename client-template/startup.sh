#!/bin/sh

SCRIPTDIR=$(dirname "$0")
$SCRIPTDIR/build-dir/mb-client --allow-double-specify --player-config=$SCRIPTDIR/config/player_config.json --server-config=$SCRIPTDIR/config/server_config.json "$@"
