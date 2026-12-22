#!/bin/ksh
# Build on the Octane with MIPSpro
cd `dirname $0` || exit 1
umask 022
unset CFLAGS LDFLAGS
echo "Building, this can take a few minutes..."
/usr/sgug/bin/gmake -k -j2 -f Makefile.irix CC=/usr/bin/c99 V=1 all modules > build.log 2>&1
if [ $? -eq 0 ]; then echo "BUILD OK"; else echo "BUILD FAILED, see build.log"; exit 1; fi
