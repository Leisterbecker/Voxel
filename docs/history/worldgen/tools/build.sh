#!/bin/bash
# build.sh src.cpp out [builddir]
B=${3:-/home/user/Voxel/build}
FLAGS=$(python3 -c "
import json,sys
for e in json.load(open('$B/compile_commands.json')):
  if e['file'].endswith('game/MapTool.cpp'):
    c=e['command'].split(' -o ')[0].split(' ',1)[1]; print(c)
")
cd $B && g++ $FLAGS -O2 -c "$1" -o ${TOOLS:-/tmp/tools}/tmp.o && g++ ${TOOLS:-/tmp/tools}/tmp.o -o "$2" libengine.a _deps/glm-build/glm/libglm.a _deps/fastnoise2-build/src/libFastNoise.a _deps/volk-build/libvolk.a _deps/sdl3-build/libSDL3.a libminiaudio.a -ldl -lpthread
