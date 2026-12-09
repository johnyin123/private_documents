EXE     ?=console.x86_64
CFLAGS  +=-D_GNU_SOURCE -D_XOPEN_SOURCE=700 -fvisibility=hidden -flto -march=native -funroll-loops
LIBFLAGS+=`pkg-config --libs libvirt`
LIBFLAGS+=-Wl,-rpath,./
LDFLAGS +=-static-libgcc -static-libstdc++
