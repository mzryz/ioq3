#!/bin/ksh
# Rebuild, then load q3dm1 several ways on the Octane's own screen.  Every run takes a
# screenshot and quits by itself.  Works over SSH too.
cd `dirname $0` || exit 1
umask 022
HERE=`pwd`
OUT=$HERE/results
BIN=${BIN:-$HERE/build/IRIX/ioquake3}
Q3=${Q3:-$HOME/.q3a}
LIMIT=${LIMIT:-150}
DISPLAY=${SCREEN:-:0}
export DISPLAY
rm -rf $OUT/sky*
mkdir -p $OUT || exit 1

[ -n "$NOBUILD" ] || ./b || exit 1

# settings that change what gets drawn (no names or passwords)
egrep '^ *set[a-z]* +"?(cg_|r_|com_maxfps|com_hunk|vm_)' $Q3/baseq3/q3config.cfg $Q3/baseq3/autoexec.cfg > $OUT/settings.txt 2>/dev/null

run() {
	name=$1; mapcmd=$2; shift 2
	home=$OUT/$name
	mkdir -p $home
	echo "Running: $name"
	$BIN +set fs_basepath $Q3 +set fs_homepath $home \
		+set com_introplayed 1 +set developer 1 \
		+set r_mode 3 +set r_fullscreen 0 +set r_viewDebug 6 \
		+set activeAction "$ACTION" \
		"$@" +$mapcmd q3dm1 > $OUT/$name.log 2>&1 &
	pid=$!
	n=0
	while kill -0 $pid 2>/dev/null; do
		if [ $n -ge $LIMIT ]; then
			echo "  still going after $LIMIT seconds, stopping it"
			echo "TIMED OUT" >> $OUT/$name.log
			kill $pid; sleep 3; kill -9 $pid 2>/dev/null
			break
		fi
		sleep 1
		n=`expr $n + 1`
	done
	wait $pid 2>/dev/null
	if grep "open X display" $OUT/$name.log > /dev/null; then
		echo "Can't use the Octane's screen. Log in at the machine itself, run: xhost +localhost"
		exit 1
	fi
}

FULL="+set cg_draw2D 1 +set cg_drawStatus 1 +set cg_drawGun 1 +set cg_shadows 1 +set cg_marks 1 +set cg_simpleItems 0 +set r_viewDebug 0 +set r_skyDebug 1 +set cg_drawFPS 1 +set com_maxfps 200"

# Stand still at the start and take pictures as the clouds move
ACTION="wait 60"
for shot in 1 2 3 4 5 6 7 8; do
	ACTION="$ACTION; screenshot; wait 25"
done
ACTION="$ACTION; quit"
FULL="$FULL +set r_skyDebug 1 +set r_fastsky 0"
run sky-old        map $FULL +set r_skyCull 0
run sky-new        map $FULL +set r_skyCull 1
run sky-new-arrays map $FULL +set r_skyCull 1 +set r_skyPrimitives 1
chmod -R a+rX $OUT
echo "DONE"
