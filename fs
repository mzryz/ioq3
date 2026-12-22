#!/bin/ksh
# Try video formats with SGI's own setmon, for example: ./fs 1024x768_75
# Each one that is accepted shows a test picture for 10 seconds.
# SAVE YOUR WORK FIRST: if the X server doesn't like it, the session ends.
cd `dirname $0` || exit 1
umask 022
DISPLAY=${SCREEN:-:0}
export DISPLAY
OUT=fs.log
SETMON=${SETMON:-/usr/gfx/setmon}
rm -f build/vidtest
${CC:-/usr/bin/c99 -n32 -mips4 -signed} -o build/vidtest misc/irix/vidtest.c -lXsgivc -lXext -lX11 > $OUT 2>&1
if [ ! -x build/vidtest ]; then echo "Couldn't build it, see $OUT"; exit 1; fi

NOW=`build/vidtest 2>>$OUT`
echo "before: $NOW" >> $OUT
NAME=`echo "$NOW" | sed -n 's/.*format \([^ ]*\) .*/\1/p'`
if [ -z "$NAME" ]; then echo "Can't tell the current format, so not switching"; exit 1; fi

echo "This can end your desktop session.  Save your work and close your programs."
echo "Type yes to go on:"
read answer
if [ "$answer" != yes ]; then echo "Nothing changed"; exit 0; fi

# carry on and put it back even if this terminal goes away
trap "" 1 2 3 15
VOF=${VOF:-/usr/gfx/ucode/ODSY/vof}
for f in ${*:-1024x768_60 1024x768_75}; do
	if [ ! -r $VOF/$f.vfo ]; then echo "$f: no such format" >> $OUT; continue; fi
	W=`echo $f | sed 's/x.*//'`
	H=`echo $f | sed 's/^[0-9]*x\([0-9]*\).*/\1/'`
	echo "--- trying $f" >> $OUT
	$SETMON -v -n $f < /dev/null >> $OUT 2>&1
	echo "setmon said $?" >> $OUT
	IS=`build/vidtest 2>&1`
	echo "now: $IS" >> $OUT
	case "$IS" in
	*"format $f "*)
		sleep ${SETTLE:-4}
		build/vidtest picture ${SHOW:-10} $W $H >> $OUT 2>&1;;
	esac
done
# for comparing the ones that work with the ones that don't
mkdir -p vof && cp $VOF/800x600_60.vfo $VOF/1024x768_*.vfo $VOF/1280x1024_60*.vfo $VOF/1600x1200_60.vfo vof/ >> $OUT 2>&1
echo "putting back $NAME" >> $OUT
$SETMON -n $NAME < /dev/null >> $OUT 2>&1
echo "setmon said $?" >> $OUT
echo "after: `build/vidtest 2>&1`" >> $OUT
cat $OUT
echo "DONE"
