EXE?=wstunl
CFLAGS  +=-D_GNU_SOURCE -D_XOPEN_SOURCE=700 -fvisibility=hidden -flto -march=native -funroll-loops
LIBFLAGS+=-lwebsockets -lcap
LIBFLAGS+=-Wl,-rpath,./
LDFLAGS +=-static-libgcc -static-libstdc++
# INC_PATH+=-I./libwebsockets-5.1-stable/build/include/libwebsockets
# LIB_PATH+=-L./libwebsockets-5.1-stable/build/lib
# cd libwebsockets && mkdir build && cd build && \
#     cmake -DCMAKE_INSTALL_PREFIX:PATH=/usr \
#         -DLWS_UNIX_SOCK=on \
#         -DLWS_STATIC_PIC=on \
#         -DLWS_WITH_STATIC=on \
#         -DLWS_WITH_SHARED=off \
#         -DLWS_WITH_SSL=off \
#         ..
