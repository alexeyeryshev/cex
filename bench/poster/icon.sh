#!/bin/zsh
# Makes resources/icons/grail.png and resources/AppIcon.icns with icon.cpp. Usage: icon.sh [SAMPLES]
set -e
cd ${0:A:h}/../..
work=$(mktemp -d); set=$work/AppIcon.iconset; mkdir $set
xcrun clang++ -std=c++26 -O3 -ffast-math -mcpu=apple-m1 -Wall -framework CoreGraphics -framework ImageIO -framework CoreFoundation -o $work/icon bench/poster/icon.cpp
nice $work/icon resources/icons/ruby.png $work/grail.png ${1:-400}
for size in 16 32 128 256; do sips -z $size $size $work/grail.png --out $work/$size.png >/dev/null; done
cp $work/16.png $set/icon_16x16.png; cp $work/32.png $set/icon_16x16@2x.png
cp $work/128.png $set/icon_128x128.png; cp $work/256.png $set/icon_128x128@2x.png
iconutil -c icns -o resources/AppIcon.icns $set
cp $work/grail.png resources/icons/grail.png
python3 bench/poster/small_png.py resources/icons/grail.png
ls -l resources/AppIcon.icns resources/icons/grail.png
