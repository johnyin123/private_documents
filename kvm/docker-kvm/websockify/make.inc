EXE     ?=wstunl.x86_64
CFLAGS  +=-D_GNU_SOURCE -D_XOPEN_SOURCE=700 -fvisibility=hidden -flto -march=native -funroll-loops
LIBFLAGS+=-lwebsockets -lcap
LIBFLAGS+=-Wl,-rpath,./
LDFLAGS +=-static-libgcc -static-libstdc++
INC_PATH+=-I./x86_64/include
LIB_PATH+=-L./x86_64/lib
# cd libwebsockets && mkdir build && cd build && \
#     cmake  -DCMAKE_TOOLCHAIN_FILE=../contrib/cross-aarch64.cmake \
#         -DLWS_WITH_STATIC=on \
#         -DLWS_WITH_SHARED=off \
#         -DLWS_WITHOUT_TESTAPPS=ON \
#         -DLWS_UNIX_SOCK=on \
#         -DLWS_STATIC_PIC=on \
#         -DLWS_WITH_SSL=off \
#         ..
