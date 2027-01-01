set -eu
. /mnt/d/BF1942-Vita/tools/env.sh
E=$P/external; B=$P/out/deps; mkdir -p $B
F="-O3 -ffast-math -mtune=cortex-a9 -mfpu=neon -ftree-vectorize -I$OV/include"
if [ ! -d $E/math-neon ]; then git clone -q --depth 1 https://github.com/Rinnegatamante/math-neon $E/math-neon; echo "math-neon $(git -C $E/math-neon rev-parse HEAD)" >> $E/SOURCES.txt; fi
one() { # name std sources...
  n=$1; std=$2; shift 2; mkdir -p $B/$n; rm -f $B/$n/*.o $OV/lib/lib$n.a
  for s in "$@"; do arm-vita-eabi-gcc -c "$s" -o $B/$n/$(basename "$s").o $std $F $X; done
  arm-vita-eabi-gcc-ar rcs $OV/lib/lib$n.a $B/$n/*.o; echo "built lib$n.a"; }
X="-I$E/math-neon/source"; one mathneon -std=gnu11 $(find $E/math-neon -name 'math_*.c' -not -name '*debug*'); cp $(find $E/math-neon -name math_neon.h) $OV/include/
X="-I$E/SceShaccCgExt/include"; one SceShaccCgExt -std=gnu11 $E/SceShaccCgExt/src/shacccg_ext.c; 
arm-vita-eabi-g++ -c $E/SceShaccCgExt/src/shacccg_ext_oop.cpp -o $B/SceShaccCgExt/oop.o $F $X -fno-exceptions -fno-rtti -std=gnu++11 -fpermissive
arm-vita-eabi-gcc-ar rcs $OV/lib/libSceShaccCgExt.a $B/SceShaccCgExt/oop.o; cp $E/SceShaccCgExt/include/*.h $OV/include/
X=""; one vitashark -std=gnu11 $E/vitaShaRK/source/*.c; cp $E/vitaShaRK/source/vitashark.h $OV/include/
cd $E/vitaGL; make -j2 HAVE_GLSL_SUPPORT=1 NO_SPLASHSCREEN=1 NO_DEBUG=0 LOG_ERRORS=1 CC="arm-vita-eabi-gcc -I$OV/include" CXX="arm-vita-eabi-g++ -I$OV/include" libvitaGL.a
cp libvitaGL.a $OV/lib/; cp source/vitaGL.h $OV/include/; echo "built libvitaGL.a"; ls -la $OV/lib
