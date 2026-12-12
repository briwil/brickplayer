#!/bin/bash
cd "$(dirname "$0")/brickplayer" || exit 1
chmod +x brickplayer 2>/dev/null
./brickplayer > log.txt 2>&1
