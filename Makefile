CC ?= gcc
CFLAGS ?= -O2 -fPIC -Wall -Wextra

BUILD_DIR ?= build
LIBDIR ?= $(shell if [ -d /usr/lib/aarch64-linux-gnu/gbm ] || [ -e /usr/lib/aarch64-linux-gnu/libgbm.so.1 ]; then echo /usr/lib/aarch64-linux-gnu; elif [ -d /usr/lib64 ]; then echo /usr/lib64; else echo /usr/lib; fi)
RUNTIME_MALEOON_DIR ?= $(LIBDIR)/maleoon910
RUNTIME_SHIM_DIR ?= $(LIBDIR)/maleoon910-gles
GBM_DIR ?= $(LIBDIR)/gbm

PLUGIN_DEFINES = -DMALEOON_DIR='"$(RUNTIME_MALEOON_DIR)"' \
                 -DMALEOON_SHIM_DIR='"$(RUNTIME_SHIM_DIR)"'
PLUGIN_LDFLAGS = -ldl -lpthread -Wl,-z,nodelete \
                 -Wl,-rpath,'$(RUNTIME_MALEOON_DIR):$(RUNTIME_SHIM_DIR):$$ORIGIN:$$ORIGIN/..'

TARGETS = \
	$(BUILD_DIR)/libmaleoon_wl_shim.so \
	$(BUILD_DIR)/libmaleoon_wl_bridge.so \
	$(BUILD_DIR)/libmaleoon_kwin_drm_shim.so \
	$(BUILD_DIR)/maleoon910-kwin-ams-launcher \
	$(BUILD_DIR)/libEGL_maleoon910.so.0 \
	$(BUILD_DIR)/hisi-dpu_gbm.so

all: $(TARGETS)

$(BUILD_DIR):
	@mkdir -p $(BUILD_DIR)

$(BUILD_DIR)/libmaleoon_wl_shim.so: src/maleoon_wl_shim.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -shared -Wl,-soname,libmaleoon_wl_shim.so -Wl,-z,nodelete $< -lpthread -o $@

$(BUILD_DIR)/libmaleoon_wl_bridge.so: src/maleoon_wl_bridge.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -shared -Wl,-soname,libmaleoon_wl_bridge.so $< -ldl -lpthread -o $@

$(BUILD_DIR)/libmaleoon_kwin_drm_shim.so: src/maleoon_kwin_drm_shim.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -shared -Wl,-soname,libmaleoon_kwin_drm_shim.so $< -ldl -o $@

$(BUILD_DIR)/maleoon910-kwin-ams-launcher: src/maleoon_kwin_rt_launcher.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(PLUGIN_DEFINES) $< -o $@

$(BUILD_DIR)/libEGL_maleoon910.so.0: src/maleoon_glvnd_egl.c src/maleoon_gbm_abi.h src/maleoon_proc.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(PLUGIN_DEFINES) -Isrc -shared -Wl,-soname,libEGL_maleoon910.so.0 $< $(PLUGIN_LDFLAGS) -o $@

$(BUILD_DIR)/hisi-dpu_gbm.so: src/maleoon_gbm_backend.c src/maleoon_gbm_abi.h src/maleoon_proc.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) $(PLUGIN_DEFINES) -Isrc -shared -Wl,-soname,hisi-dpu_gbm.so $< $(PLUGIN_LDFLAGS) -o $@

clean:
	rm -rf $(BUILD_DIR)

distclean: clean
	rm -rf blobs dist

.PHONY: all clean distclean
