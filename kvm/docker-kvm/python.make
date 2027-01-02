CYTHON      := cython -X language_level=3
CC          := $(CROSS_COMPILE)gcc
ARCH        := $(firstword $(subst -, ,$(shell $(CC) -dumpmachine)))
STRIP       := $(CROSS_COMPILE)strip
RM          := rm -fr
CFLAGS      := -pipe -fPIC -shared `$(CROSS_COMPILE)python3-config --cflags`
LDFLAGS     := -shared `$(CROSS_COMPILE)python3-config --ldflags`
BUILD_DIR   := python-build

SRCS = config.py meta.py template.py vm_attach.py vmmanager.py database.py \
       main.py utils.py vm_create.py virt_oper.py vm_clone.py vm_migrate.py \
       vm_detach.py vm_delete.py vm_domxml.py vm_display.py websocket_pre.py \
       vm_start.py vm_modify.py vm_list.py vm_ctrl_url.py webutils.py flask_app.py

LIBS = $(patsubst %.py, %.so, $(SRCS))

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

$(BUILD_DIR)/%.c: %.py
	@mkdir -p $(dir $@)
	$(call msg,gen,$@)
	$(Q)$(CYTHON) -o $@ $<

%.so: $(BUILD_DIR)/%.c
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
	-$(Q)$(RM) $(patsubst %.py, %.so, $(SRCS)) $(BUILD_DIR)
