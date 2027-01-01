The two vitaGL source files this port changes, whole. Base: vitaGL at the commit named in ../SOURCES.txt.
  gxm.c  the shader compiler is loaded on first use
  vgl.c  vgl_reserve_data_pool rounds sizes up to 16 bytes (DXT3/5 uploads after an odd number of 8-byte pieces
         were never copied)
To build as the port does: take vitaGL at that commit, put these two files over source/, build with tools/build-deps.sh.
vitaGL's own licence applies to them (see its repository).
