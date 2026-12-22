#!/bin/ksh
# Diagnose the black screen: record what the cgame asks the engine for, with
# an optimised and an unoptimised build, and get a stack trace of the crash
cd `dirname $0` || exit 1
umask 022
unset CFLAGS LDFLAGS
HERE=`pwd`
OUT=$HERE/diag
Q3=${Q3:-$HOME/.q3a}
GMAKE=${GMAKE:-/usr/sgug/bin/gmake}
COMPILER=${COMPILER:-/usr/bin/c99}
OS=${OS:-IRIX}
LIMIT=${LIMIT:-150}
DISPLAY=${SCREEN:-:0}
export DISPLAY
mkdir -p $OUT || exit 1

build() {
	log=$1; shift
	echo "Building ($log), a few minutes..."
	$GMAKE -k -j2 -f Makefile.irix CC=$COMPILER V=1 "$@" > $OUT/$log.log 2>&1 || {
		chmod -R a+rX $OUT build
		echo "BUILD FAILED"
		exit 1
	}
}

# watch PID SECONDS
watch() {
	n=0
	while kill -0 $1 2>/dev/null; do
		if [ $n -ge $2 ]; then
			echo "  still going after $2 seconds, stopping it"
			kill $1; sleep 3; kill -9 $1 2>/dev/null
			break
		fi
		sleep 1
		n=`expr $n + 1`
	done
	wait $1 2>/dev/null
}

# setargs NAME
setargs() {
	home=$OUT/$1
	mkdir -p $home
	ARGS="+set fs_basepath $Q3 +set fs_homepath $home +set com_introplayed 1 +set developer 1 +set r_mode 3 +set r_fullscreen 0 +set r_viewDebug 3 +set cl_cgameTrace $OUT/$1.trace +exec diag.cfg +map q3dm1"
	mkdir -p $home/baseq3
	echo 'set activeAction "wait 20; viewpos; screenshot; wait 5; viewpos; quit"' > $home/baseq3/diag.cfg
}

build build-opt
build build-debug DEBUG=1

for kind in opt debug; do
	bin=$HERE/build/$OS/ioquake3
	[ $kind = debug ] && bin=$HERE/build/$OS-debug/ioquake3
	echo "Running: $kind"
	setargs $kind
	$bin $ARGS > $OUT/$kind.log 2>&1 &
	watch $! $LIMIT
done

if [ -x /usr/sbin/dbx -o -x /usr/bin/dbx ]; then
	echo "Running: under the debugger"
	setargs dbx
	cat > $OUT/dbx.cmd <<END
ignore TERM
catch BUS
catch SEGV
run $ARGS
where
printregs
quit
END
	dbx -c $OUT/dbx.cmd $HERE/build/$OS-debug/ioquake3 < /dev/null > $OUT/dbx.log 2>&1 &
	watch $! $LIMIT
else
	echo "dbx isn't installed, skipping the stack trace"
fi
chmod -R a+rX $OUT build
echo "DONE"
