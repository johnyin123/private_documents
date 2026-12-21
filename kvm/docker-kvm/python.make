CYTHON      := cython -X language_level=3
CC          := $(CROSS_COMPILE)gcc
ARCH        := $(firstword $(subst -, ,$(shell $(CC) -dumpmachine)))
STRIP       := $(CROSS_COMPILE)strip
RM          := rm -f
CFLAGS      := -pipe -fPIC -shared `$(CROSS_COMPILE)python3-config --cflags`
LDFLAGS     := -shared `$(CROSS_COMPILE)python3-config --ldflags`

SRCS = config.py meta.py template.py vm_attach.py vmmanager.py database.py main.py utils.py vm_create.py webutils.py flask_app.py
LIBS = $(patsubst %.py, %.so.$(ARCH), $(SRCS))

ifeq ($(ARCH),arm64)
	ARCH := aarch64
endif

ifeq ($(V),1)
	Q =
	msg =
else
	Q = @
	msg = @printf ' %-8s %s%s\n' \
		      "$(1)"             \
		      "$(if $(2), $(2))" \
		      "$(if $(3), $(3))";
endif

%.c: %.py
	$(call msg,gen,$@)
	$(Q)$(CYTHON) -o $@ $<

%.so.$(ARCH): %.c
	$(call msg,gcc,$@)
	$(Q)$(CC) $(CFLAGS) $(LDFLAGS) $< -o $@
	$(call msg,strip,$@)
	$(Q)$(STRIP) $@
	$(Q)chmod 644 $@ 
	@printf "\033[1;33m  BUILD $@ SUCCESS\n\033[m"

.PHONY: all clean

all: $(LIBS)

clean:
	$(call msg,CLEAN)
	-$(Q)$(RM) $(patsubst %.py, %.so.$(ARCH), $(SRCS)) $(patsubst %.py, %.c, $(SRCS))
