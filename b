#!/bin/ksh
# Build on the O2 with MIPSpro, for the R5000.  This also works on an Octane, which
# is faster at it: copy the finished build folder to the O2 afterwards.
cd `dirname $0` || exit 1
umask 022
unset CFLAGS LDFLAGS CPU
for GMAKE in $GMAKE /usr/sgug/bin/gmake /usr/nekoware/bin/gmake /usr/nekoware/bin/make /usr/freeware/bin/gmake /usr/freeware/bin/make none; do
	[ -x $GMAKE ] && break
done
if [ $GMAKE = none ]; then
	echo "GNU make isn't in any of the usual places.  Try: env GMAKE=/path/to/gmake ./b"
	exit 1
fi
if [ ! -x /usr/bin/c99 ]; then
	echo "This machine doesn't have the MIPSpro compiler (/usr/bin/c99)."
	echo "Run ./b in a copy of this folder on the Octane, then copy its build folder here."
	exit 1
fi
echo "Building for the R5000 with $GMAKE, this can take a while..."
$GMAKE -k -j${JOBS:-2} -f Makefile.irix CC=/usr/bin/c99 CPU=r5000 V=1 all modules > build.log 2>&1
if [ $? -eq 0 ]; then echo "BUILD OK"; else echo "BUILD FAILED, see build.log"; exit 1; fi
