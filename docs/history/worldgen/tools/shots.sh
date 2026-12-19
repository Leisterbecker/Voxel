#!/bin/bash
# run.sh name x y z yaw pitch
SP=${SHOTS:-/tmp/shots}
n=$1; shift
A="--settings ${SETTINGS:-scenes/headless.json} --size ${SIZE:-640,360} --hour 11 --weather clear --pos $1,$2,$3 --look $4,$5 --fly"
(cd /home/user/Voxel && xvfb-run -a ./build/voxelgame $A --screenshot $SP/new_$n.bmp > $SP/new_$n.log 2>&1) &
(cd /home/user/voxel-main && xvfb-run -a ./build/voxelgame $A --screenshot $SP/old_$n.bmp > $SP/old_$n.log 2>&1)
wait
convert $SP/old_$n.bmp $SP/new_$n.bmp +append $SP/cmp_$n.png
