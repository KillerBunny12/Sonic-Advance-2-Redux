# Windows icon / version resource (Sonic Advance 2 Redux). Included from the Makefile right after OBJS.
ifeq ($(PLATFORM),sdl_win32)
WINDRES := $(firstword $(foreach w,$(PREFIX)windres windres,$(if $(shell command -v $(w) 2>/dev/null),$(w))))
ICON_OBJ := $(C_BUILDDIR)/platform/pret_sdl/redux_icon.o
ifneq ($(WINDRES),)
OBJS += $(ICON_OBJ)
endif
endif

# pattern rule so that it never becomes the default goal
%/redux_icon.o: src/platform/pret_sdl/redux.rc src/platform/pret_sdl/redux.ico
	@echo "$(WINDRES) redux.rc -> $@"
	@mkdir -p $(dir $@)
	@$(WINDRES) -I src/platform/pret_sdl -O coff -i src/platform/pret_sdl/redux.rc -o $@
