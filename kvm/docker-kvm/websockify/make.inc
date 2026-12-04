EXE?=wstunl
CFLAGS  +=-D_GNU_SOURCE -D_XOPEN_SOURCE=700 -fvisibility=hidden -flto -march=native -funroll-loops
LIBFLAGS+=`pkg-config --libs libwebsockets`
LIBFLAGS+=-Wl,-rpath,./
LDFLAGS +=-static-libgcc -static-libstdc++
